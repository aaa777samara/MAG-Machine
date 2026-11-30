// src/api/grpc_service.h
// gRPC-сервер для внутренних модулей TP3D.
// Контролируемые аспекты качества: интеграция, безопасность, документация.
//
// Принципы:
//   - thin service: lifecycle, auth, keepalive, reflection;
//   - бизнес-логика делегируется в репозитории и Validator
//     (те же, что используются REST и UI);
//   - gRPC-контракт — единый источник правды (src/api/proto/tp3d.proto);
//   - сгенерированные файлы (tp3d.pb.*, tp3d.grpc.pb.*) не коммитятся;
//   - grpc++ скрыт за pimpl (не тянем <grpcpp/grpcpp.h> в публичный API);
//   - копирование запрещено (RAII).

#pragma once

#include <atomic>
#include <memory>
#include <string>

#include "../db/db_manager.h"
#include "../db/repositories/detail_repo.h"
#include "../db/repositories/tech_process_repo.h"

namespace tp3d::api {

// =====================================================================
// Конфигурация gRPC-сервера
// =====================================================================

/// Параметры gRPC-сервера.
///
/// Значения по умолчанию рассчитаны на локальный запуск (0.0.0.0:50051).
/// В production задаются через переменные окружения (см. deployment_guide.md):
///   - TP3D_GRPC_BIND
///   - TP3D_GRPC_TOKEN
///   - TP3D_GRPC_MAX_RECV
///   - TP3D_GRPC_MAX_SEND
///   - TP3D_GRPC_REFLECTION
struct GrpcServerConfig {
    std::string bindAddress{"0.0.0.0:50051"};        ///< Адрес прослушивания.

    int maxReceiveMessageBytes{64 * 1024 * 1024};    ///< Максимум входящего, 64 МБ.
    int maxSendMessageBytes{64 * 1024 * 1024};       ///< Максимум исходящего, 64 МБ.

    int keepaliveTimeMs{30000};                      ///< Keepalive, мс.
    int keepaliveTimeoutMs{10000};                   ///< Keepalive timeout, мс.

    bool enableReflection{true};                     ///< Reflection для grpcurl.

    /// Bearer-токен для AuthInterceptor.
    /// Пусто — аутентификация отключена (только для локальной разработки).
    std::string authToken;
};

// =====================================================================
// GrpcService
// =====================================================================

/// gRPC-сервер TP3D.
///
/// Реализует четыре сервиса (см. src/api/proto/tp3d.proto):
///   - tp3d.api.v1.DetailService        — детали, версии, носители.
///   - tp3d.api.v1.TechProcessService   — ТП, операции, УП.
///   - tp3d.api.v1.ValidationService    — валидация файлов и G-кода.
///   - tp3d.api.v1.HealthService        — проверка состояния.
///
/// Отвечает за:
///   - lifecycle (BuildAndStart / Shutdown);
///   - аутентификацию (`authorization: Bearer <token>` в metadata);
///   - keepalive и лимиты размера сообщений;
///   - reflection (для отладки через grpcurl);
///   - регистрацию четырёх имплементаций сервисов.
///
/// Бизнес-логика полностью делегируется репозиториям и `Validator`.
/// Сервис не работает с OpenCASCADE и файловой системой.
class GrpcService {
public:
    /// @param db               Менеджер БД (для HealthService).
    /// @param detailRepo       Репозиторий деталей и версий.
    /// @param techProcessRepo  Репозиторий ТП и УП.
    /// @param config           Параметры сервера.
    GrpcService(db::DbManager&       db,
                db::DetailRepo&      detailRepo,
                db::TechProcessRepo& techProcessRepo,
                GrpcServerConfig     config = {});
    ~GrpcService();

    // Копирование и перемещение запрещены (RAII, pimpl).
    GrpcService(const GrpcService&)            = delete;
    GrpcService& operator=(const GrpcService&) = delete;
    GrpcService(GrpcService&&)                 = delete;
    GrpcService& operator=(GrpcService&&)      = delete;

    // -----------------------------------------------------------------
    // Жизненный цикл
    // -----------------------------------------------------------------

    /// Запустить сервер.
    ///
    /// Поведение:
    ///   - создаёт grpc::ServerBuilder;
    ///   - применяет лимиты сообщений и keepalive;
    ///   - регистрирует четыре сервиса;
    ///   - устанавливает AuthInterceptor, если задан `authToken`;
    ///   - включает reflection (если включён в config);
    ///   - вызывает BuildAndStart().
    ///
    /// @return true, если сервер успешно запущен.
    bool start();

    /// Остановить сервер (идемпотентно).
    void stop() noexcept;

    /// Запущен ли сервер.
    bool isRunning() const noexcept { return running_.load(); }

    /// Адрес прослушивания (host:port) в формате "host:port".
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
    GrpcServerConfig     config_;

    // -----------------------------------------------------------------
    // Состояние
    // -----------------------------------------------------------------

    std::atomic<bool> running_{false};
};

} // namespace tp3d::api