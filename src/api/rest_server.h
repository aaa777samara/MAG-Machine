// src/api/rest_server.h
// REST-сервер для внешних интеграций (CAD / PDM / ERP).
// Контролируемые аспекты качества: интеграция, безопасность, документация.
//
// Принципы:
//   - thin server: только lifecycle, auth, CORS, таймауты, логгер;
//   - маршруты регистрируются через routes::registerAllRoutes (см. routes/);
//   - все бизнес-операции — через репозитории и Validator (без дублирования);
//   - cpp-httplib скрыт за pimpl (не тянем <httplib.h> в публичный API);
//   - копирование запрещено (RAII).

#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>

#include "../db/db_manager.h"
#include "../db/repositories/detail_repo.h"
#include "../db/repositories/tech_process_repo.h"

namespace tp3d::api {

// =====================================================================
// Конфигурация REST-сервера
// =====================================================================

/// Параметры REST-сервера.
///
/// Значения по умолчанию рассчитаны на локальный запуск (127.0.0.1:8080).
/// В production задаются через переменные окружения (см. deployment_guide.md):
///   - TP3D_REST_HOST
///   - TP3D_REST_PORT
///   - TP3D_REST_API_KEY
///   - TP3D_REST_THREADS
///   - TP3D_REST_MAX_PAYLOAD
struct RestServerConfig {
    std::string   host{"127.0.0.1"};                     ///< Интерфейс прослушивания.
    std::uint16_t port{8080};                            ///< Порт (0 — свободный).
    int           threadPoolSize{4};                     ///< Пул обработчиков.
    int           readTimeoutSec{30};                    ///< Таймаут чтения, с.
    int           writeTimeoutSec{30};                   ///< Таймаут записи, с.
    std::size_t   maxPayloadBytes{64ull * 1024ull * 1024ull}; ///< Максимум тела, 64 МБ.

    std::string   apiKey;                                ///< Bearer-токен (пусто — auth off).
    bool          requireAuth{true};                     ///< Требовать авторизацию.

    bool          enableCors{false};                     ///< Включить CORS.
    std::string   corsOrigin{"*"};                       ///< Access-Control-Allow-Origin.

    std::string   apiVersion{"v1"};                      ///< Версия API (путь /api/v1).
};

// =====================================================================
// RestServer
// =====================================================================

/// REST-сервер TP3D.
///
/// Отвечает за:
///   - запуск / остановку HTTP-сервера;
///   - аутентификацию по Bearer-токену (`Authorization: Bearer <apiKey>`);
///   - CORS-заголовки (опционально);
///   - таймауты и ограничение размера тела;
///   - логирование запросов;
///   - регистрацию маршрутов через `routes::registerAllRoutes`.
///
/// Бизнес-логика полностью делегируется в репозитории и `Validator`.
/// Сервер не работает с файловой системой и OpenCASCADE.
class RestServer {
public:
    /// @param db               Менеджер БД (для `/health` и передачи в репозитории).
    /// @param detailRepo       Репозиторий деталей и версий.
    /// @param techProcessRepo  Репозиторий ТП и УП.
    /// @param config           Параметры сервера.
    RestServer(db::DbManager&       db,
               db::DetailRepo&      detailRepo,
               db::TechProcessRepo& techProcessRepo,
               RestServerConfig     config = {});
    ~RestServer();

    // Копирование и перемещение запрещены (RAII, pimpl).
    RestServer(const RestServer&)            = delete;
    RestServer& operator=(const RestServer&) = delete;
    RestServer(RestServer&&)                 = delete;
    RestServer& operator=(RestServer&&)      = delete;

    // -----------------------------------------------------------------
    // Жизненный цикл
    // -----------------------------------------------------------------

    /// Запустить сервер.
    ///
    /// Поведение:
    ///   - инициализирует httplib::Server;
    ///   - настраивает таймауты, лимит тела, auth, CORS, логгер;
    ///   - регистрирует маршруты (`routes::registerAllRoutes`);
    ///   - запускает сервер в отдельном потоке.
    ///
    /// @return true, если сервер успешно запущен.
    bool start();

    /// Остановить сервер (идемпотентно).
    void stop() noexcept;

    /// Запущен ли сервер.
    bool isRunning() const noexcept { return running_.load(); }

    /// Фактический порт (после start; если port=0 — выбранный ОС).
    std::uint16_t port() const noexcept { return actualPort_; }

    /// Адрес прослушивания (host:port).
    std::string bindAddress() const;

private:
    // -----------------------------------------------------------------
    // Скрытая реализация
    // -----------------------------------------------------------------

    class Impl;
    std::unique_ptr<Impl> d_;

    // -----------------------------------------------------------------
    // Ссылки на сервисы ядра
    // -----------------------------------------------------------------

    db::DbManager&       db_;
    db::DetailRepo&      detailRepo_;
    db::TechProcessRepo& techProcessRepo_;
    RestServerConfig     config_;

    // -----------------------------------------------------------------
    // Состояние
    // -----------------------------------------------------------------

    std::atomic<bool> running_{false};
    std::uint16_t     actualPort_{0};
};

} // namespace tp3d::api