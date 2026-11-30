// src/api/routes/health_routes.cpp
// Реализация публичных маршрутов: /health и /version.
// Контролируемые аспекты качества: интеграция, безопасность, документация.
//
// Оба эндпоинта исключены из проверки Bearer-токена:
// см. RestServer::start(), isPublicEndpoint().

#include "health_routes.h"

#include <nlohmann/json.hpp>

namespace tp3d::api::routes {

using nlohmann::json;

// =====================================================================
// Внутренние утилиты
// =====================================================================

namespace {

// Единая точка сериализации JSON-ответа.
void replyJson(httplib::Response& res, const json& j, int status = 200) {
    res.status = status;
    res.set_content(j.dump(2), "application/json; charset=utf-8");
}

} // namespace

// =====================================================================
// registerHealthRoutes
// =====================================================================

void registerHealthRoutes(httplib::Server& srv,
                          db::DbManager& db,
                          const std::string& apiVersion) {

    // -----------------------------------------------------------------
    // GET /api/v1/health
    // -----------------------------------------------------------------
    //
    // Возвращает:
    //   200 — сервер и БД работают;
    //   503 — БД недоступна (сервер жив, но не готов обслуживать
    //         бизнес-операции).
    //
    // Тело ответа:
    //   { "status": "ok", "database": "ok",
    //     "postgresVersion": "14.x" }
    // либо
    //   { "status": "degraded", "database": "unavailable",
    //     "databaseError": "..." }.
    //
    // Используется Docker healthcheck и Kubernetes liveness/readiness.
    // -----------------------------------------------------------------
    srv.Get("/api/v1/health",
        [&db](const httplib::Request&, httplib::Response& res) {

            json j;
            j["status"] = "ok";

            const db::DbResult ping = db.ping();

            if (ping.success) {
                j["database"] = "ok";

                if (const auto v = db.serverVersion()) {
                    j["postgresVersion"] = *v;
                }
            } else {
                j["status"]         = "degraded";
                j["database"]       = "unavailable";
                j["databaseError"]  = ping.errorMessage;
                if (!ping.sqlState.empty()) {
                    j["sqlState"] = ping.sqlState;
                }
            }

            const int status = ping.success ? 200 : 503;
            replyJson(res, j, status);
        });

    // -----------------------------------------------------------------
    // GET /api/v1/version
    // -----------------------------------------------------------------
    //
    // Возвращает версию API, имя и версию приложения.
    // Тело:
    //   { "apiVersion": "v1", "appName": "TP3D",
    //     "appVersion": "0.1.0" }.
    // -----------------------------------------------------------------
    srv.Get("/api/v1/version",
        [apiVersion](const httplib::Request&, httplib::Response& res) {

            json j;
            j["apiVersion"] = apiVersion;
            j["appName"]    = "TP3D";
            j["appVersion"] = "0.1.0";

            replyJson(res, j, 200);
        });
}

} // namespace tp3d::api::routes