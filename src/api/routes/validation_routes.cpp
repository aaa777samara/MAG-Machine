// src/api/routes/validation_routes.cpp
// Реализация маршрутов валидации: /validate/file и /validate/gcode.
// Контролируемые аспекты качества: интеграция, безопасность, документация.
//
// Аутентификация выполняется в pre_routing_handler RestServer
// (см. rest_server.cpp). Здесь — только бизнес-логика:
// парсинг тела, вызов Validator, формирование JSON-ответов.
//
// Validator — stateless, создаётся на стеке внутри хендлера.
// Модуль не работает с БД и репозиториями.

#include "validation_routes.h"

#include <nlohmann/json.hpp>

#include <string>

#include "../../core/validation/validator.h"

namespace tp3d::api::routes {

using nlohmann::json;

using validation::Issue;
using validation::Severity;
using validation::ValidationReport;
using validation::Validator;

// =====================================================================
// Внутренние утилиты
// =====================================================================

namespace {

// ---------------------------------------------------------------------
// Ответы
// ---------------------------------------------------------------------

void replyJson(httplib::Response& res, const json& j, int status = 200) {
    res.status = status;
    res.set_content(j.dump(2), "application/json; charset=utf-8");
}

void replyError(httplib::Response& res,
                int status,
                const std::string& message,
                const std::string& details = {}) {
    json j;
    j["ok"]    = false;
    j["error"] = { { "code", status }, { "message", message } };
    if (!details.empty()) {
        j["error"]["details"] = details;
    }
    replyJson(res, j, status);
}

// ---------------------------------------------------------------------
// Парсинг
// ---------------------------------------------------------------------

bool parseBody(const httplib::Request& req, json& out, std::string& error) {
    if (req.body.empty()) {
        error = "Тело запроса пусто.";
        return false;
    }
    try {
        out = json::parse(req.body);
        return true;
    } catch (const json::parse_error& e) {
        error = std::string("Некорректный JSON: ") + e.what();
        return false;
    }
}

// ---------------------------------------------------------------------
// Сериализация отчёта валидации
// ---------------------------------------------------------------------

// Строковое представление Severity — совпадает с api_specification.yaml.
const char* severityToString(Severity s) {
    switch (s) {
    case Severity::Error:   return "error";
    case Severity::Warning: return "warning";
    case Severity::Info:    return "info";
    }
    return "warning";
}

json toJson(const Issue& i) {
    json j = {
        { "severity", severityToString(i.severity) },
        { "code",     i.code                        },
        { "message",  i.message                     }
    };
    if (!i.field.empty()) {
        j["field"] = i.field;
    }
    return j;
}

json toJson(const ValidationReport& r) {
    json issues = json::array();
    for (const auto& i : r.issues) {
        issues.push_back(toJson(i));
    }

    json j;
    j["valid"]  = r.valid;
    j["issues"] = issues;
    return j;
}

// Единый ответ на результат валидации.
//
// Семантика:
//   - ошибок нет              → 200, ok=true,  report.valid=true;
//   - только warning / info   → 200, ok=true,  report.valid=true
//                                (предупреждения — не повод для отказа);
//   - есть хотя бы одна ошибка→ 422, ok=false, report.valid=false.
void replyReport(httplib::Response& res, const ValidationReport& report) {
    json out;
    out["ok"]     = !report.hasErrors();
    out["report"] = toJson(report);

    const int status = report.hasErrors() ? 422 : 200;
    replyJson(res, out, status);
}

} // namespace

// =====================================================================
// registerValidationRoutes
// =====================================================================

void registerValidationRoutes(httplib::Server& srv) {

    // -----------------------------------------------------------------
    // POST /api/v1/validate/file
    // -----------------------------------------------------------------
    //
    // Тело:   { "path": "C:\\Data\\drawing.dxf" }.
    // Ответ:  200 / 422 — см. replyReport.
    //         400 — некорректный JSON или пустой path.
    //
    // Валидация выполняется Validator::validateFile: проверка пути,
    // существования, размера, расширения, сигнатуры (magic bytes),
    // симлинков, нулевого байта и '..'.
    // -----------------------------------------------------------------
    srv.Post("/api/v1/validate/file",
        [](const httplib::Request& req, httplib::Response& res) {

            json body;
            std::string err;
            if (!parseBody(req, body, err)) {
                replyError(res, 400, err);
                return;
            }

            if (!body.contains("path") || !body["path"].is_string()) {
                replyError(res, 400, "Поле 'path' обязательно и должно быть строкой.");
                return;
            }

            const std::string path = body["path"].get<std::string>();
            if (path.empty()) {
                replyError(res, 400, "Путь к файлу не задан.");
                return;
            }

            Validator validator;
            const ValidationReport report = validator.validateFile(path);
            replyReport(res, report);
        });

    // -----------------------------------------------------------------
    // POST /api/v1/validate/gcode
    // -----------------------------------------------------------------
    //
    // Тело:   { "program": "%\nO0001\n...\nM30\n%" }.
    // Ответ:  200 / 422 — см. replyReport.
    //         400 — некорректный JSON или отсутствует 'program'.
    //
    // Пустая строка 'program' — валидный вход (вернётся 422 с
    // GCODE_EMPTY), поэтому проверяем только наличие и тип поля.
    // -----------------------------------------------------------------
    srv.Post("/api/v1/validate/gcode",
        [](const httplib::Request& req, httplib::Response& res) {

            json body;
            std::string err;
            if (!parseBody(req, body, err)) {
                replyError(res, 400, err);
                return;
            }

            if (!body.contains("program") || !body["program"].is_string()) {
                replyError(res, 400,
                    "Поле 'program' обязательно и должно быть строкой.");
                return;
            }

            const std::string program = body["program"].get<std::string>();

            Validator validator;
            const ValidationReport report = validator.validateGcode(program);
            replyReport(res, report);
        });
}

} // namespace tp3d::api::routes