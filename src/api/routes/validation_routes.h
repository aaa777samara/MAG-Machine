// src/api/routes/validation_routes.h
// Маршруты валидации файлов и G-кода.
// Контролируемые аспекты качества: интеграция, безопасность, документация.
//
// Принципы:
//   - все маршруты требуют Bearer-токен (проверка — в pre_routing_handler
//     RestServer, см. rest_server.cpp);
//   - модуль работает только с Validator (stateless, без БД и репозиториев);
//   - состояние отсутствует: только регистрация хендлеров;
//   - парсинг тел запросов — через nlohmann::json (в .cpp).

#pragma once

#include <httplib.h>

namespace tp3d::api::routes {

/// Зарегистрировать маршруты валидации.
///
/// Регистрирует:
///   - POST /api/v1/validate/file   — валидация файла по пути.
///       Тело:   { "path": "C:\\Data\\drawing.dxf" }.
///       Ответ:  200 { "ok": true,  "report": { "valid": true,  "issues": [] } }.
///               422 { "ok": false, "report": { "valid": false, "issues": [...] } }.
///
///   - POST /api/v1/validate/gcode  — валидация текста G-кода.
///       Тело:   { "program": "%\nO0001\n...\nM30\n%" }.
///       Ответ:  200 / 422 — аналогично /validate/file.
///
/// Валидация выполняется через `validation::Validator` — тот же модуль,
/// что используется UI и gRPC. Ошибки входных данных (пустой path,
/// некорректный JSON) возвращаются с кодом 400.
///
/// @param srv HTTP-сервер httplib (не владеет).
void registerValidationRoutes(httplib::Server& srv);

} // namespace tp3d::api::routes