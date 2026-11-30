// src/api/rest_server.cpp
// Реализация REST-сервера на cpp-httplib.
// Контролируемые аспекты качества: интеграция, безопасность, документация.
//
// Сервер — тонкий: только lifecycle, таймауты, auth, CORS, логгер.
// Все маршруты регистрируются через routes::registerAllRoutes (см. routes/).
// Бизнес-логика — в репозиториях и Validator.

#include "rest_server.h"

#include <httplib.h>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <sstream>
#include <thread>
#include <utility>

#include "routes/routes.h"

namespace tp3d::api {

// =====================================================================
// Внутренние утилиты
// =====================================================================

namespace {

// Формирование JSON-ответа об ошибке (используется pre_routing_handler).
std::string makeErrorJson(int code, const std::string& message) {
    std::ostringstream oss;
    oss << "{\"ok\":false,\"error\":{\"code\":" << code
        << ",\"message\":\"" << message << "\"}}";
    return oss.str();
}

// Извлечение Bearer-токена из заголовка Authorization.
std::string extractBearer(const httplib::Request& req) {
    const auto it = req.headers.find("Authorization");
    if (it == req.headers.end()) return {};

    const std::string& v = it->second;
    constexpr const char* prefix = "Bearer ";
    const std::size_t prefixLen = std::strlen(prefix);

    if (v.size() <= prefixLen) return {};
    if (v.compare(0, prefixLen, prefix) != 0) return {};

    return v.substr(prefixLen);
}

// Проверка: публичный ли эндпоинт (не требует токена).
bool isPublicEndpoint(const std::string& path) {
    return path == "/api/v1/health" || path == "/api/v1/version";
}

// Логирование запроса в stderr.
void logRequest(const httplib::Request& req,
                const httplib::Response& res) {
    std::fprintf(stderr,
                 "[REST] %s %s -> %d from %s\n",
                 req.method.c_str(),
                 req.path.c_str(),
                 res.status,
                 req.remote_addr.c_str());
}

} // namespace

// =====================================================================
// RestServer::Impl
// =====================================================================

class RestServer::Impl {
public:
    std::unique_ptr<httplib::Server> server;
    std::thread                      serverThread;

    // Синхронизация запуска: start() ждёт, пока listen() сообщит,
    // что порт открыт (или что запуск не удался).
    std::mutex              startMutex;
    std::condition_variable startCv;
    bool                    started{false};
    bool                    startFailed{false};
};

// =====================================================================
// Конструктор / деструктор
// =====================================================================

RestServer::RestServer(db::DbManager&       db,
                       db::DetailRepo&      detailRepo,
                       db::TechProcessRepo& techProcessRepo,
                       RestServerConfig     config)
    : d_(std::make_unique<Impl>()),
      db_(db),
      detailRepo_(detailRepo),
      techProcessRepo_(techProcessRepo),
      config_(std::move(config)) {

    // Если токен не задан, но requireAuth=true — это ошибка конфигурации.
    // Во избежание случайного открытия API снижаем требование и логируем.
    if (config_.requireAuth && config_.apiKey.empty()) {
        std::fprintf(stderr,
                     "[REST] apiKey не задан; requireAuth отключён.\n");
        config_.requireAuth = false;
    }
}

RestServer::~RestServer() {
    stop();
}

// =====================================================================
// Жизненный цикл
// =====================================================================

bool RestServer::start() {
    if (running_.load()) return true;

    // ---- 1. Создание сервера ----
    d_->server = std::make_unique<httplib::Server>();

    // ---- 2. Настройка пула потоков ----
    if (config_.threadPoolSize > 0) {
        d_->server->new_task_queue = [n = config_.threadPoolSize] {
            return new httplib::ThreadPool(static_cast<std::size_t>(n));
        };
    }

    // ---- 3. Таймауты и лимит размера тела ----
    d_->server->set_read_timeout(config_.readTimeoutSec, 0);
    d_->server->set_write_timeout(config_.writeTimeoutSec, 0);
    d_->server->set_payload_max_length(
        static_cast<std::size_t>(config_.maxPayloadBytes));

    // ---- 4. Аутентификация (pre_routing) ----
    d_->server->set_pre_routing_handler(
        [this](const httplib::Request& req,
               httplib::Response& res) -> httplib::Server::HandlerResponse {

            if (!config_.requireAuth) {
                return httplib::Server::HandlerResponse::Unhandled;
            }
            if (isPublicEndpoint(req.path)) {
                return httplib::Server::HandlerResponse::Unhandled;
            }

            const std::string token = extractBearer(req);
            if (token.empty() || token != config_.apiKey) {
                res.status = 401;
                res.set_content(
                    makeErrorJson(401,
                        "Недействительный или отсутствующий токен."),
                    "application/json; charset=utf-8");
                return httplib::Server::HandlerResponse::Handled;
            }

            return httplib::Server::HandlerResponse::Unhandled;
        });

    // ---- 5. Логгер ----
    d_->server->set_logger(
        [](const httplib::Request& req, const httplib::Response& res) {
            logRequest(req, res);
        });

    // ---- 6. CORS (опционально) ----
    if (config_.enableCors) {
        d_->server->set_post_routing_handler(
            [this](const httplib::Request&, httplib::Response& res) {
                res.set_header("Access-Control-Allow-Origin",
                               config_.corsOrigin);
                res.set_header("Access-Control-Allow-Headers",
                               "Authorization, Content-Type");
                res.set_header("Access-Control-Allow-Methods",
                               "GET, POST, PUT, DELETE, OPTIONS");
                res.set_header("Access-Control-Max-Age", "600");
            });

        d_->server->Options(".*",
            [](const httplib::Request&, httplib::Response& res) {
                res.status = 204;
            });
    }

    // ---- 7. Регистрация маршрутов ----
    routes::registerAllRoutes(*d_->server,
                              db_,
                              detailRepo_,
                              techProcessRepo_,
                              config_.apiVersion);

    // ---- 8. Запуск в отдельном потоке ----
    {
        std::lock_guard<std::mutex> lock(d_->startMutex);
        d_->started     = false;
        d_->startFailed = false;
    }

    d_->serverThread = std::thread([this] {
        // bind_to_port возвращает true, если порт удалось занять.
        // Если config_.port == 0 — ОС выберет свободный порт,
        // но bind_to_port для этого не подходит; используем bind_to_any_port.
        bool ok = false;

        if (config_.port == 0) {
            const int anyPort = d_->server->bind_to_any_port(config_.host.c_str());
            if (anyPort > 0) {
                actualPort_ = static_cast<std::uint16_t>(anyPort);
                ok = true;
            }
        } else {
            ok = d_->server->bind_to_port(config_.host.c_str(),
                                          static_cast<int>(config_.port));
            if (ok) actualPort_ = config_.port;
        }

        {
            std::lock_guard<std::mutex> lock(d_->startMutex);
            d_->started     = ok;
            d_->startFailed = !ok;
        }
        d_->startCv.notify_all();

        if (!ok) {
            std::fprintf(stderr,
                         "[REST] Не удалось занять %s:%u\n",
                         config_.host.c_str(),
                         static_cast<unsigned>(config_.port));
            return;
        }

        // Блокирующий вызов: работает до stop() или до конца работы.
        d_->server->listen_after_bind();

        running_.store(false);
    });

    // ---- 9. Ожидание готовности ----
    {
        std::unique_lock<std::mutex> lock(d_->startMutex);
        d_->startCv.wait_for(lock,
                             std::chrono::seconds(5),
                             [this] { return d_->started || d_->startFailed; });

        if (!d_->started) {
            // Не удалось запустить: если поток ещё жив — останавливаем.
            if (d_->serverThread.joinable()) {
                d_->server->stop();
                d_->serverThread.join();
            }
            return false;
        }
    }

    running_.store(true);
    std::fprintf(stderr,
                 "[REST] Запущен: %s:%u (api=%s, auth=%s, cors=%s)\n",
                 config_.host.c_str(),
                 static_cast<unsigned>(actualPort_),
                 config_.apiVersion.c_str(),
                 config_.requireAuth ? "on" : "off",
                 config_.enableCors  ? "on" : "off");
    return true;
}

void RestServer::stop() noexcept {
    if (!d_ || !d_->server) return;

    // ---- 1. Остановить сервер ----
    try {
        d_->server->stop();
    } catch (...) {
        // stop() не должен бросать.
    }

    // ---- 2. Дождаться завершения потока ----
    if (d_->serverThread.joinable()) {
        d_->serverThread.join();
    }

    // ---- 3. Освободить ресурсы ----
    d_->server.reset();

    running_.store(false);
    actualPort_ = 0;

    std::fprintf(stderr, "[REST] Остановлен.\n");
}

std::string RestServer::bindAddress() const {
    std::ostringstream oss;
    oss << config_.host << ":"
        << (actualPort_ != 0 ? actualPort_ : config_.port);
    return oss.str();
}

} // namespace tp3d::api