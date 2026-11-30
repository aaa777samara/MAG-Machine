// src/api/routes/routes.h
// Единая точка регистрации всех REST-маршрутов TP3D.
// Контролируемые аспекты качества: интеграция, документация, тестирование.
//
// Принципы:
//   - RestServer::start() вызывает только registerAllRoutes — фасад API;
//   - каждый модуль маршрутов — в отдельном файле (health / detail /
//     tech_process / validation);
//   - заголовок не тянет <httplib.h> тяжести — только forward-declaration
//     через отдельный include;
//   - сигнатуры стабильны: добавление нового модуля — одна строка
//     в registerAllRoutes.

#pragma once

#include <string>

#include <httplib.h>

#include "../db/db_manager.h"
#include "../db/repositories/detail_repo.h"
#include "../db/repositories/tech_process_repo.h"

namespace tp3d::api::routes {

// =====================================================================
// Подмодули маршрутов
// =====================================================================

// ---------------------------------------------------------------------
// Health / Version (публичные, без аутентификации)
// ---------------------------------------------------------------------
//
//   GET /api/v1/health   — состояние сервера и БД (200 / 503).
//   GET /api/v1/version  — версия API и приложения.
//
// Реализация: health_routes.cpp.
void registerHealthRoutes(httplib::Server& srv,
                          db::DbManager& db,
                          const std::string& apiVersion);

// ---------------------------------------------------------------------
// Детали, версии, носители
// ---------------------------------------------------------------------
//
//   GET    /api/v1/details
//   POST   /api/v1/details
//   GET    /api/v1/details/{id}
//   PUT    /api/v1/details/{id}
//   DELETE /api/v1/details/{id}
//   GET    /api/v1/details/{id}/versions
//   POST   /api/v1/details/{id}/versions
//   POST   /api/v1/media
//   GET    /api/v1/media/{id}
//
// Реализация: detail_routes.cpp.
void registerDetailRoutes(httplib::Server& srv,
                          db::DetailRepo& repo);

// ---------------------------------------------------------------------
// Технологические процессы и УП
// ---------------------------------------------------------------------
//
//   GET    /api/v1/versions/{id}/tech-processes
//   POST   /api/v1/tech-processes
//   GET    /api/v1/tech-processes/{id}
//   DELETE /api/v1/tech-processes/{id}
//   GET    /api/v1/versions/{id}/cnc-programs
//   POST   /api/v1/cnc-programs
//   GET    /api/v1/cnc-programs/{id}
//   GET    /api/v1/cnc-programs/{id}/text      (text/plain)
//   DELETE /api/v1/cnc-programs/{id}
//
// Реализация: tech_process_routes.cpp.
void registerTechProcessRoutes(httplib::Server& srv,
                               db::TechProcessRepo& repo);

// ---------------------------------------------------------------------
// Валидация
// ---------------------------------------------------------------------
//
//   POST /api/v1/validate/file   { "path": "..." }
//   POST /api/v1/validate/gcode  { "program": "..." }
//
// Реализация: validation_routes.cpp.
void registerValidationRoutes(httplib::Server& srv);

// =====================================================================
// Единая точка сборки
// =====================================================================

/// Зарегистрировать все маршруты REST API.
///
/// Вызывается из `RestServer::start()` после настройки:
///   - таймаутов (set_read_timeout / set_write_timeout);
///   - ограничения размера тела (set_payload_max_length);
///   - pre-routing handler (аутентификация);
///   - post-routing handler (CORS, если включён);
///   - логгера (set_logger).
///
/// @param srv          Сервер httplib (не владеет).
/// @param db           Менеджер БД (для /health).
/// @param detailRepo   Репозиторий деталей и версий.
/// @param tpRepo       Репозиторий ТП и УП.
/// @param apiVersion   Версия API (например, "v1"); используется в health.
inline void registerAllRoutes(httplib::Server& srv,
                              db::DbManager& db,
                              db::DetailRepo& detailRepo,
                              db::TechProcessRepo& tpRepo,
                              const std::string& apiVersion) {
    registerHealthRoutes(srv, db, apiVersion);
    registerDetailRoutes(srv, detailRepo);
    registerTechProcessRoutes(srv, tpRepo);
    registerValidationRoutes(srv);
}

} // namespace tp3d::api::routes