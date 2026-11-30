// src/api/routes/health_routes.h
// Публичные маршруты: /health и /version.
// Контролируемые аспекты качества: интеграция, безопасность, документация.
//
// Принципы:
//   - эндпоинты публичные (не требуют Bearer-токена);
//   - исключение из аутентификации задаётся в pre_routing_handler
//     RestServer (см. rest_server.cpp, isPublicEndpoint);
//   - модуль работает только с DbManager (ping / serverVersion),
//     не трогает репозитории и ядро;
//   - копирование/состояние отсутствуют — только регистрация хендлеров.

#pragma once

#include <string>

#include <httplib.h>

#include "../../db/db_manager.h"

namespace tp3d::api::routes {

/// Зарегистрировать публичные маршруты health / version.
///
/// Регистрирует:
///   - GET /api/v1/health
///       Возвращает 200, если сервер и БД работают; 503, если БД недоступна.
///       Тело: { "status": "ok", "database": "ok",
///               "postgresVersion": "14.x" }
///       При ошибке БД: { "status": "degraded", "database": "unavailable",
///                        "databaseError": "..." }.
///
///   - GET /api/v1/version
///       Возвращает версию API, имя и версию приложения.
///       Тело: { "apiVersion": "v1", "appName": "TP3D",
///               "appVersion": "0.1.0" }.
///
/// Оба эндпоинта исключены из проверки Bearer-токена: их можно вызывать
/// до аутентификации (health-check, мониторинг, load balancer).
///
/// @param srv         HTTP-сервер httplib (не владеет).
/// @param db          Менеджер БД для `ping()` и `serverVersion()`.
/// @param apiVersion  Версия API (например, "v1"); попадает в /version.
void registerHealthRoutes(httplib::Server& srv,
                          db::DbManager& db,
                          const std::string& apiVersion);

} // namespace tp3d::api::routes