// src/api/routes/detail_routes.cpp
// Реализация CRUD-маршрутов для деталей, версий и носителей.
// Контролируемые аспекты качества: интеграция, безопасность, документация.
//
// Аутентификация выполняется в pre_routing_handler RestServer
// (см. rest_server.cpp, isPublicEndpoint). Здесь — только бизнес-логика:
// парсинг тела, вызовы DetailRepo, формирование JSON-ответов.

#include "detail_routes.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace tp3d::api::routes {

using nlohmann::json;

using db::Detail;
using db::DetailVersion;
using db::MediaFile;
using db::NewDetailParams;
using db::NewMediaFileParams;
using db::NewVersionParams;
using db::RepoResult;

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

// Разбор JSON-тела запроса. При ошибке — заполняет `error`.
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

// Безопасный разбор :id из пути.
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

// Разбор query-параметра limit (1..1000), по умолчанию 100.
int parseLimit(const httplib::Request& req) {
    if (!req.has_param("limit")) return 100;
    try {
        int v = std::stoi(req.get_param_value("limit"));
        if (v < 1)    v = 1;
        if (v > 1000) v = 1000;
        return v;
    } catch (...) {
        return 100;
    }
}

// Разбор query-параметра offset (>= 0), по умолчанию 0.
int parseOffset(const httplib::Request& req) {
    if (!req.has_param("offset")) return 0;
    try {
        int v = std::stoi(req.get_param_value("offset"));
        if (v < 0) v = 0;
        return v;
    } catch (...) {
        return 0;
    }
}

// ---------------------------------------------------------------------
// Сериализация моделей
// ---------------------------------------------------------------------

json toJson(const Detail& d) {
    return {
        { "id",              d.id              },
        { "designation",     d.designation     },
        { "name",            d.name            },
        { "materialGrade",   d.materialGrade   },
        { "workpieceType",   d.workpieceType   },
        { "detailClassCode", d.detailClassCode },
        { "notes",           d.notes           },
        { "createdAt",       d.createdAt       },
        { "updatedAt",       d.updatedAt       }
    };
}

json toJson(const DetailVersion& v) {
    json j = {
        { "id",            v.id            },
        { "detailId",      v.detailId      },
        { "versionNumber", v.versionNumber },
        { "mediaFileId",   v.mediaFileId   },
        { "buildMethod",   v.buildMethod   },
        { "isValid",       v.isValid       },
        { "healed",        v.healed        },
        { "createdAt",     v.createdAt     }
    };
    if (v.volumeMm3) j["volumeMm3"] = *v.volumeMm3;
    if (v.areaMm2)   j["areaMm2"]   = *v.areaMm2;
    if (!v.warningsJson.empty()) j["warnings"] = v.warningsJson;
    return j;
}

json toJson(const MediaFile& m) {
    return {
        { "id",            m.id            },
        { "fileName",      m.fileName      },
        { "filePath",      m.filePath      },
        { "fileSize",      m.fileSize      },
        { "sha256",        m.sha256        },
        { "mediaTypeCode", m.mediaTypeCode },
        { "uploadedAt",    m.uploadedAt    }
    };
}

} // namespace

// =====================================================================
// registerDetailRoutes
// =====================================================================

void registerDetailRoutes(httplib::Server& srv, db::DetailRepo& repo) {

    // -----------------------------------------------------------------
    // GET /api/v1/details
    // -----------------------------------------------------------------
    //
    // Query:
    //   limit   (1..1000, по умолчанию 100)
    //   offset  (>= 0, по умолчанию 0)
    //   q       — поиск по name / designation (ILIKE)
    //
    // Ответ:
    //   { "ok": true, "items": [...], "count": N }
    // -----------------------------------------------------------------
    srv.Get("/api/v1/details",
        [&repo](const httplib::Request& req, httplib::Response& res) {

            const int limit  = parseLimit(req);
            const int offset = parseOffset(req);

            std::vector<Detail> items;
            if (req.has_param("q")) {
                const std::string q = req.get_param_value("q");
                items = repo.searchByName(q, limit);
            } else {
                items = repo.list(limit, offset);
            }

            json arr = json::array();
            for (const auto& d : items) arr.push_back(toJson(d));

            json out;
            out["ok"]    = true;
            out["items"] = arr;
            out["count"] = items.size();
            replyJson(res, out, 200);
        });

    // -----------------------------------------------------------------
    // POST /api/v1/details
    // -----------------------------------------------------------------
    //
    // Тело:
    //   { "designation": "...", "name": "...",
    //     "materialGrade": "...", "workpieceType": "...",
    //     "detailClassCode": "shaft", "notes": "...",
    //     "createdBy": 0 }
    //
    // Ответ 201: { "ok": true, "item": { ... } }.
    // Ошибки: 400 (валидация), 409 (уникальность).
    // -----------------------------------------------------------------
    srv.Post("/api/v1/details",
        [&repo](const httplib::Request& req, httplib::Response& res) {

            json body;
            std::string err;
            if (!parseBody(req, body, err)) {
                replyError(res, 400, err);
                return;
            }

            NewDetailParams p;
            p.designation     = body.value("designation",     std::string{});
            p.name            = body.value("name",            std::string{});
            p.materialGrade   = body.value("materialGrade",   std::string{});
            p.workpieceType   = body.value("workpieceType",   std::string{});
            p.detailClassCode = body.value("detailClassCode", std::string{"unknown"});
            p.notes           = body.value("notes",           std::string{});
            p.createdBy       = body.value("createdBy",       std::int64_t{0});

            if (p.designation.empty() || p.name.empty()) {
                replyError(res, 400,
                    "Поля 'designation' и 'name' обязательны.");
                return;
            }

            const RepoResult r = repo.create(p);
            if (!r.success) {
                // Уникальность → 409; прочие ошибки валидации → 400.
                const bool conflict =
                    r.errorMessage.find("уникальност") != std::string::npos ||
                    r.errorMessage.find("уже существует") != std::string::npos;
                replyError(res, conflict ? 409 : 400, r.errorMessage);
                return;
            }

            const auto created = repo.findById(r.id);
            if (!created) {
                // Не удалось прочитать — отдаём хотя бы id.
                json out;
                out["ok"] = true;
                out["id"] = r.id;
                replyJson(res, out, 201);
                return;
            }

            json out;
            out["ok"]   = true;
            out["item"] = toJson(*created);
            replyJson(res, out, 201);
        });

    // -----------------------------------------------------------------
    // GET /api/v1/details/{id}
    // -----------------------------------------------------------------
    srv.Get(R"(/api/v1/details/(\d+))",
        [&repo](const httplib::Request& req, httplib::Response& res) {

            const auto id = parseId(req.matches[1]);
            if (!id) {
                replyError(res, 400, "Некорректный идентификатор детали.");
                return;
            }

            const auto d = repo.findById(*id);
            if (!d) {
                replyError(res, 404, "Деталь не найдена.");
                return;
            }

            json out;
            out["ok"]   = true;
            out["item"] = toJson(*d);
            replyJson(res, out, 200);
        });

    // -----------------------------------------------------------------
    // PUT /api/v1/details/{id}
    // -----------------------------------------------------------------
    //
    // Тело: { "name": "...", "materialGrade": "...",
    //         "workpieceType": "...", "detailClassCode": "...",
    //         "notes": "..." }.
    // -----------------------------------------------------------------
    srv.Put(R"(/api/v1/details/(\d+))",
        [&repo](const httplib::Request& req, httplib::Response& res) {

            const auto id = parseId(req.matches[1]);
            if (!id) {
                replyError(res, 400, "Некорректный идентификатор детали.");
                return;
            }

            json body;
            std::string err;
            if (!parseBody(req, body, err)) {
                replyError(res, 400, err);
                return;
            }

            const bool ok = repo.update(
                *id,
                body.value("name",            std::string{}),
                body.value("materialGrade",   std::string{}),
                body.value("workpieceType",   std::string{}),
                body.value("detailClassCode", std::string{}),
                body.value("notes",           std::string{}));

            if (!ok) {
                replyError(res, 404,
                    "Деталь не найдена или данные не изменены.");
                return;
            }

            json out;
            out["ok"] = true;
            out["id"] = *id;
            replyJson(res, out, 200);
        });

    // -----------------------------------------------------------------
    // DELETE /api/v1/details/{id}
    // -----------------------------------------------------------------
    //
    // Каскадно удаляются версии, ТП и УП (ON DELETE CASCADE).
    // -----------------------------------------------------------------
    srv.Delete(R"(/api/v1/details/(\d+))",
        [&repo](const httplib::Request& req, httplib::Response& res) {

            const auto id = parseId(req.matches[1]);
            if (!id) {
                replyError(res, 400, "Некорректный идентификатор детали.");
                return;
            }

            if (!repo.remove(*id)) {
                replyError(res, 404, "Деталь не найдена.");
                return;
            }

            json out;
            out["ok"] = true;
            replyJson(res, out, 200);
        });

    // -----------------------------------------------------------------
    // GET /api/v1/details/{id}/versions
    // -----------------------------------------------------------------
    srv.Get(R"(/api/v1/details/(\d+)/versions)",
        [&repo](const httplib::Request& req, httplib::Response& res) {

            const auto id = parseId(req.matches[1]);
            if (!id) {
                replyError(res, 400, "Некорректный идентификатор детали.");
                return;
            }

            const auto versions = repo.listVersions(*id);
            json arr = json::array();
            for (const auto& v : versions) arr.push_back(toJson(v));

            json out;
            out["ok"]    = true;
            out["items"] = arr;
            replyJson(res, out, 200);
        });

    // -----------------------------------------------------------------
    // POST /api/v1/details/{id}/versions
    // -----------------------------------------------------------------
    //
    // Тело: { "mediaFileId": 7, "buildMethod": "extrude",
    //         "isValid": true, "healed": false,
    //         "volumeMm3": 125000.45, "areaMm2": 48000.12,
    //         "warnings": "[...]", "createdBy": 0 }.
    // -----------------------------------------------------------------
    srv.Post(R"(/api/v1/details/(\d+)/versions)",
        [&repo](const httplib::Request& req, httplib::Response& res) {

            const auto id = parseId(req.matches[1]);
            if (!id) {
                replyError(res, 400, "Некорректный идентификатор детали.");
                return;
            }

            json body;
            std::string err;
            if (!parseBody(req, body, err)) {
                replyError(res, 400, err);
                return;
            }

            NewVersionParams p;
            p.detailId    = *id;
            p.mediaFileId = body.value("mediaFileId", std::int64_t{0});
            p.buildMethod = body.value("buildMethod", std::string{"imported"});
            p.isValid     = body.value("isValid",     true);
            p.healed      = body.value("healed",      false);
            p.createdBy   = body.value("createdBy",   std::int64_t{0});

            if (body.contains("volumeMm3") && !body["volumeMm3"].is_null()) {
                p.volumeMm3 = body["volumeMm3"].get<double>();
            }
            if (body.contains("areaMm2") && !body["areaMm2"].is_null()) {
                p.areaMm2 = body["areaMm2"].get<double>();
            }
            p.warningsJson = body.value("warnings", std::string{});

            if (p.mediaFileId <= 0) {
                replyError(res, 400, "Поле 'mediaFileId' обязательно.");
                return;
            }

            const RepoResult r = repo.createVersion(p);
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
    // POST /api/v1/media
    // -----------------------------------------------------------------
    //
    // Тело: { "fileName": "...", "filePath": "...",
    //         "fileSize": 254872, "sha256": "<64 hex>",
    //         "mediaTypeCode": "dxf", "uploadedBy": 0 }.
    //
    // Идемпотентно: тот же filePath + тот же sha256 → существующий id.
    // -----------------------------------------------------------------
    srv.Post("/api/v1/media",
        [&repo](const httplib::Request& req, httplib::Response& res) {

            json body;
            std::string err;
            if (!parseBody(req, body, err)) {
                replyError(res, 400, err);
                return;
            }

            NewMediaFileParams p;
            p.fileName      = body.value("fileName",      std::string{});
            p.filePath      = body.value("filePath",      std::string{});
            p.fileSize      = body.value("fileSize",      std::int64_t{0});
            p.sha256        = body.value("sha256",        std::string{});
            p.mediaTypeCode = body.value("mediaTypeCode", std::string{});
            p.uploadedBy    = body.value("uploadedBy",    std::int64_t{0});

            const RepoResult r = repo.registerMediaFile(p);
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
    // GET /api/v1/media/{id}
    // -----------------------------------------------------------------
    srv.Get(R"(/api/v1/media/(\d+))",
        [&repo](const httplib::Request& req, httplib::Response& res) {

            const auto id = parseId(req.matches[1]);
            if (!id) {
                replyError(res, 400, "Некорректный идентификатор файла.");
                return;
            }

            const auto m = repo.findMediaById(*id);
            if (!m) {
                replyError(res, 404, "Файл-носитель не найден.");
                return;
            }

            json out;
            out["ok"]   = true;
            out["item"] = toJson(*m);
            replyJson(res, out, 200);
        });
}

} // namespace tp3d::api::routes