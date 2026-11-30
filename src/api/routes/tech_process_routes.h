// src/api/routes/tech_process_routes.h
// Маршруты для технологических процессов (ТП) и управляющих программ (УП).
// Контролируемые аспекты качества: интеграция, безопасность, документация.
//
// Принципы:
//   - все маршруты требуют Bearer-токен (проверка — в pre_routing_handler
//     RestServer, см. rest_server.cpp);
//   - модуль работает только с TechProcessRepo, не трогает ядро и БД напрямую;
//   - состояние отсутствует: только регистрация хендлеров;
//   - парсинг тел запросов — через nlohmann::json (в .cpp).

#pragma once

#include <httplib.h>

#include "../../db/repositories/tech_process_repo.h"

namespace tp3d::api::routes {

/// Зарегистрировать маршруты для ТП и УП.
///
/// Регистрирует:
///
///   Технологические процессы:
///   - GET    /api/v1/versions/{id}/tech-processes — список ТП для версии.
///   - POST   /api/v1/tech-processes               — создать ТП с операциями.
///   - GET    /api/v1/tech-processes/{id}          — получить ТП с операциями.
///   - DELETE /api/v1/tech-processes/{id}          — удалить ТП (каскадно).
///
///   Управляющие программы:
///   - GET    /api/v1/versions/{id}/cnc-programs   — список УП для версии.
///   - POST   /api/v1/cnc-programs                 — создать УП.
///   - GET    /api/v1/cnc-programs/{id}            — получить УП с текстом.
///   - GET    /api/v1/cnc-programs/{id}/text       — текст УП (text/plain).
///   - DELETE /api/v1/cnc-programs/{id}            — удалить УП.
///
/// Все маршруты используют `tech_process_repo` и не бросают исключений:
/// ошибки возвращаются JSON-ответом с кодом 400 / 401 / 404 / 409.
///
/// @param srv   HTTP-сервер httplib (не владеет).
/// @param repo  Репозиторий ТП, операций и УП.
void registerTechProcessRoutes(httplib::Server& srv,
                               db::TechProcessRepo& repo);

} // namespace tp3d::api::routes