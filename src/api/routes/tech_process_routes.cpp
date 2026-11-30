// src/api/routes/tech_process_routes.cpp
// Реализация маршрутов ТП и УП.
// Контролируемые аспекты качества: интеграция, безопасность, документация.
//
// Аутентификация выполняется в pre_routing_handler RestServer
// (см. rest_server.cpp). Здесь — только бизнес-логика:
// парсинг тела, вызовы TechProcessRepo, формирование JSON-ответов.

#include "tech_process_routes.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace tp3d::api::routes {

using nlohmann::json;

using db::CncProgramRecord;
using db::NewCncProgramParams;
using db::NewTechProcessParams;
using db::RepoResult;
using db::TechOperationRecord;
using db::TechProcessRecord;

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

std::optional<std::int64_t> parseId(const std::string& s) {
    if (s.empty()) return std::nullopt;
    try {
        const auto v = std::stoll(s);
        if (v <= 0) return std::nullopt;
        return v;
    } catch (...) {
        return std::nullopt;
    }
}

// ---------------------------------------------------------------------
// Сериализация моделей
// ---------------------------------------------------------------------

json toJson(const TechOperationRecord& op) {
    json j = {
        { "id",             op.id             },
        { "sequenceNumber", op.sequenceNumber },
        { "code",           op.code           },
        { "name",           op.name           },
        { "equipment",      op.equipment      },
        { "tooling",        op.tooling        }
    };
    // transitions / dimensions — JSON-массив (строка). Пытаемся
    // распарсить; если не удалось — отдаём как строку.
    auto parseJsonOrString = [](const std::string& s) -> json {
        if (s.empty()) return json::array();
        try { return json::parse(s); }
        catch (...) { return s; }
    };
    j["transitions"] = parseJsonOrString(op.transitionsJson);
    j["dimensions"]  = parseJsonOrString(op.dimensionsJson);
    return j;
}

json toJson(const TechProcessRecord& t, bool withOperations) {
    json j = {
        { "id",                  t.id                  },
        { "detailVersionId",     t.detailVersionId     },
        { "productionProgramId", t.productionProgramId },
        { "gostVersion",         t.gostVersion         },
        { "routeCard",           t.routeCard           },
        { "operationalCards",    t.operationalCards    },
        { "techProcessCard",     t.techProcessCard     },
        { "sketchCards",         t.sketchCards         },
        { "controlCard",         t.controlCard         },
        { "createdAt",           t.createdAt           },
        { "updatedAt",           t.updatedAt           }
    };
    if (withOperations) {
        json ops = json::array();
        for (const auto& op : t.operations) ops.push_back(toJson(op));
        j["operations"] = ops;
    }
    return j;
}

json toJson(const CncProgramRecord& c, bool withText) {
    json j = {
        { "id",              c.id              },
        { "detailVersionId", c.detailVersionId },
        { "controllerCode",  c.controllerCode  },
        { "programNumber",   c.programNumber   },
        { "programName",     c.programName     },
        { "generatedAt",     c.generatedAt     }
    };
    if (c.estimatedTimeMin) j["estimatedTimeMin"] = *c.estimatedTimeMin;
    if (c.checksumSha256)   j["checksumSha256"]   = *c.checksumSha256;

    if (!c.operationsJson.empty()) {
        try { j["operations"] = json::parse(c.operationsJson); }
        catch (...) { j["operations"] = c.operationsJson; }
    }
    if (withText) j["programText"] = c.programText;
    return j;
}

} // namespace

// =====================================================================
// registerTechProcessRoutes
// =====================================================================

void registerTechProcessRoutes(httplib::Server& srv,
                               db::TechProcessRepo& repo) {

    // -----------------------------------------------------------------
    // GET /api/v1/versions/{id}/tech-processes
    // -----------------------------------------------------------------
    //
    // Список ТП для версии детали. Операции не подгружаются —
    // их можно получить отдельным запросом GET /tech-processes/{id}.
    // -----------------------------------------------------------------
    srv.Get(R"(/api/v1/versions/(\d+)/tech-processes)",
        [&repo](const httplib::Request& req, httplib::Response& res) {

            const auto id = parseId(req.matches[1]);
            if (!id) {
                replyError(res, 400, "Некорректный идентификатор версии.");
                return;
            }

            const auto list = repo.listByVersion(*id);
            json arr = json::array();
            for (const auto& t : list) {
                arr.push_back(toJson(t, /*withOperations*/ false));
            }

            json out;
            out["ok"]    = true;
            out["items"] = arr;
            replyJson(res, out, 200);
        });

    // -----------------------------------------------------------------
    // POST /api/v1/tech-processes
    // -----------------------------------------------------------------
    //
    // Тело:
    //   {
    //     "detailVersionId": 101,
    //     "productionProgramId": 55,
    //     "gostVersion": "3.1404-86",
    //     "routeCard": "...", "operationalCards": "...",
    //     "techProcessCard": "...", "sketchCards": "...",
    //     "controlCard": "...",
    //     "operations": "[...]",
    //     "createdBy": 0
    //   }
    //
    // Примечание: операции ТП формируются в TechDocsSet и сохраняются
    // отдельно через TechProcessRepo::create — на вход ожидается
    // JSON-снимок (operations) в теле. Структурированные операции
    // (tech_process::Operation) заполняются на стороне ProcessGenerator
    // и передаются в репозиторий при внутреннем вызове.
    // -----------------------------------------------------------------
    srv.Post("/api/v1/tech-processes",
        [&repo](const httplib::Request& req, httplib::Response& res) {

            json body;
            std::string err;
            if (!parseBody(req, body, err)) {
                replyError(res, 400, err);
                return;
            }

            NewTechProcessParams p;
            p.detailVersionId     = body.value("detailVersionId",
                                               std::int64_t{0});
            p.productionProgramId = body.value("productionProgramId",
                                               std::int64_t{0});
            p.gostVersion         = body.value("gostVersion",
                                               std::string{"3.1404-86"});
            p.routeCard           = body.value("routeCard",        std::string{});
            p.operationalCards    = body.value("operationalCards", std::string{});
            p.techProcessCard     = body.value("techProcessCard",  std::string{});
            p.sketchCards         = body.value("sketchCards",      std::string{});
            p.controlCard         = body.value("controlCard",      std::string{});
            p.operationsJson      = body.value("operations",       std::string{});
            p.createdBy           = body.value("createdBy",        std::int64_t{0});

            if (p.detailVersionId <= 0 || p.productionProgramId <= 0) {
                replyError(res, 400,
                    "Поля 'detailVersionId' и 'productionProgramId' "
                    "обязательны.");
                return;
            }

            const RepoResult r = repo.create(p);
            if (!r.success) {
                replyError(res, 400, r.errorMessage);
                return;
            }

            json out;
            out["ok"] = true;
            out["id"] = r.id;
            replyJson(res, out, 201);
        });

    // -----------------------------------------------------------------
    // GET /api/v1/tech-processes/{id}
    // -----------------------------------------------------------------
    //
    // Возвращает ТП вместе с операциями (tech_operations).
    // -----------------------------------------------------------------
    srv.Get(R"(/api/v1/tech-processes/(\d+))",
        [&repo](const httplib::Request& req, httplib::Response& res) {

            const auto id = parseId(req.matches[1]);
            if (!id) {
                replyError(res, 400, "Некорректный идентификатор ТП.");
                return;
            }

            auto tp = repo.findById(*id);
            if (!tp) {
                replyError(res, 404, "ТП не найден.");
                return;
            }

            tp->operations = repo.listOperations(*id);

            json out;
            out["ok"]   = true;
            out["item"] = toJson(*tp, /*withOperations*/ true);
            replyJson(res, out, 200);
        });

    // -----------------------------------------------------------------
    // DELETE /api/v1/tech-processes/{id}
    // -----------------------------------------------------------------
    //
    // Каскадно удаляются tech_operations (ON DELETE CASCADE).
    // -----------------------------------------------------------------
    srv.Delete(R"(/api/v1/tech-processes/(\d+))",
        [&repo](const httplib::Request& req, httplib::Response& res) {

            const auto id = parseId(req.matches[1]);
            if (!id) {
                replyError(res, 400, "Некорректный идентификатор ТП.");
                return;
            }

            if (!repo.remove(*id)) {
                replyError(res, 404, "ТП не найден.");
                return;
            }

            json out;
            out["ok"] = true;
            replyJson(res, out, 200);
        });

    // -----------------------------------------------------------------
    // GET /api/v1/versions/{id}/cnc-programs
    // -----------------------------------------------------------------
    //
    // Список УП для версии детали. Текст программы в список не входит
    // (получить текст — через GET /cnc-programs/{id}/text).
    // -----------------------------------------------------------------
    srv.Get(R"(/api/v1/versions/(\d+)/cnc-programs)",
        [&repo](const httplib::Request& req, httplib::Response& res) {

            const auto id = parseId(req.matches[1]);
            if (!id) {
                replyError(res, 400, "Некорректный идентификатор версии.");
                return;
            }

            const auto list = repo.listCncByVersion(*id);
            json arr = json::array();
            for (const auto& c : list) {
                arr.push_back(toJson(c, /*withText*/ false));
            }

            json out;
            out["ok"]    = true;
            out["items"] = arr;
            replyJson(res, out, 200);
        });

    // -----------------------------------------------------------------
    // POST /api/v1/cnc-programs
    // -----------------------------------------------------------------
    //
    // Тело:
    //   {
    //     "detailVersionId": 101,
    //     "controllerCode": "fanuc",
    //     "programNumber": "0001",
    //     "programName": "Вал привода",
    //     "programText": "%\nO0001\n...\nM30\n%",
    //     "estimatedTimeMin": 12.45,
    //     "checksumSha256": "<64 hex>",
    //     "operations": "[...]",
    //     "generatedBy": 0
    //   }.
    // -----------------------------------------------------------------
    srv.Post("/api/v1/cnc-programs",
        [&repo](const httplib::Request& req, httplib::Response& res) {

            json body;
            std::string err;
            if (!parseBody(req, body, err)) {
                replyError(res, 400, err);
                return;
            }

            NewCncProgramParams p;
            p.detailVersionId = body.value("detailVersionId",
                                           std::int64_t{0});
            p.controllerCode  = body.value("controllerCode",
                                           std::string{"fanuc"});
            p.programNumber   = body.value("programNumber", std::string{});
            p.programName     = body.value("programName",   std::string{});
            p.programText     = body.value("programText",   std::string{});
            p.operationsJson  = body.value("operations",    std::string{});
            p.generatedBy     = body.value("generatedBy",   std::int64_t{0});

            if (body.contains("estimatedTimeMin") &&
                !body["estimatedTimeMin"].is_null()) {
                p.estimatedTimeMin = body["estimatedTimeMin"].get<double>();
            }
            if (body.contains("checksumSha256") &&
                !body["checksumSha256"].is_null()) {
                p.checksumSha256 = body["checksumSha256"].get<std::string>();
            }

            if (p.detailVersionId <= 0 || p.programText.empty()) {
                replyError(res, 400,
                    "Поля 'detailVersionId' и 'programText' обязательны.");
                return;
            }

            const RepoResult r = repo.createCncProgram(p);
            if (!r.success) {
                replyError(res, 400, r.errorMessage);
                return;
            }

            json out;
            out["ok"] = true;
            out["id"] = r.id;
            replyJson(res, out, 201);
        });

    // -----------------------------------------------------------------
    // GET /api/v1/cnc-programs/{id}
    // -----------------------------------------------------------------
    //
    // Возвращает УП с полным текстом программы.
    // -----------------------------------------------------------------
    srv.Get(R"(/api/v1/cnc-programs/(\d+))",
        [&repo](const httplib::Request& req, httplib::Response& res) {

            const auto id = parseId(req.matches[1]);
            if (!id) {
                replyError(res, 400, "Некорректный идентификатор УП.");
                return;
            }

            const auto c = repo.findCncById(*id);
            if (!c) {
                replyError(res, 404, "УП не найдена.");
                return;
            }

            json out;
            out["ok"]   = true;
            out["item"] = toJson(*c, /*withText*/ true);
            replyJson(res, out, 200);
        });

    // -----------------------------------------------------------------
    // GET /api/v1/cnc-programs/{id}/text
    // -----------------------------------------------------------------
    //
    // Отдаёт только текст УП в виде text/plain (для скачивания).
    // -----------------------------------------------------------------
    srv.Get(R"(/api/v1/cnc-programs/(\d+)/text)",
        [&repo](const httplib::Request& req, httplib::Response& res) {

            const auto id = parseId(req.matches[1]);
            if (!id) {
                replyError(res, 400, "Некорректный идентификатор УП.");
                return;
            }

            const auto txt = repo.cncProgramText(*id);
            if (!txt) {
                replyError(res, 404, "УП не найдена.");
                return;
            }

            // Content-Type: text/plain; опционально — Content-Disposition.
            res.status = 200;
            res.set_content(*txt, "text/plain; charset=utf-8");
            res.set_header("Content-Disposition",
                           "attachment; filename=\"program.nc\"");
        });

    // -----------------------------------------------------------------
    // DELETE /api/v1/cnc-programs/{id}
    // -----------------------------------------------------------------
    srv.Delete(R"(/api/v1/cnc-programs/(\d+))",
        [&repo](const httplib::Request& req, httplib::Response& res) {

            const auto id = parseId(req.matches[1]);
            if (!id) {
                replyError(res, 400, "Некорректный идентификатор УП.");
                return;
            }

            if (!repo.removeCncProgram(*id)) {
                replyError(res, 404, "УП не найдена.");
                return;
            }

            json out;
            out["ok"] = true;
            replyJson(res, out, 200);
        });
}

} // namespace tp3d::api::routes