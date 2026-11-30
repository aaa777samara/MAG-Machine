// src/api/routes/detail_routes.h
// CRUD-маршруты для деталей, версий и носителей.
// Контролируемые аспекты качества: интеграция, безопасность, документация.
//
// Принципы:
//   - все маршруты требуют Bearer-токен (проверка — в pre_routing_handler
//     RestServer, см. rest_server.cpp);
//   - модуль работает только с DetailRepo, не трогает ядро и БД напрямую;
//   - состояние отсутствует: только регистрация хендлеров;
//   - парсинг тел запросов — через nlohmann::json (в .cpp).

#pragma once

#include <httplib.h>

#include "../../db/repositories/detail_repo.h"

namespace tp3d::api::routes {

/// Зарегистрировать CRUD-маршруты для деталей, версий и носителей.
///
/// Регистрирует:
///   - GET    /api/v1/details                — список деталей с пагинацией.
///   - POST   /api/v1/details                — создать деталь.
///   - GET    /api/v1/details/{id}           — получить деталь по ID.
///   - PUT    /api/v1/details/{id}           — обновить поля детали.
///   - DELETE /api/v1/details/{id}           — удалить деталь (каскадно).
///   - GET    /api/v1/details/{id}/versions  — список версий детали.
///   - POST   /api/v1/details/{id}/versions  — создать версию.
///   - POST   /api/v1/media                  — зарегистрировать файл-носитель
///                                              (идемпотентно).
///   - GET    /api/v1/media/{id}             — получить информацию о файле.
///
/// Все маршруты используют `detail_repo` и не бросают исключений:
/// ошибки возвращаются JSON-ответом с кодом 400 / 401 / 404 / 409.
///
/// @param srv   HTTP-сервер httplib (не владеет).
/// @param repo  Репозиторий деталей, версий и носителей.
void registerDetailRoutes(httplib::Server& srv,
                          db::DetailRepo& repo);

} // namespace tp3d::api::routes