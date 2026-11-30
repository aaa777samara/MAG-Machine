// src/db/db_manager.cpp
// Реализация менеджера БД на базе libpqxx + PostgreSQL.
// Контролируемые аспекты качества: БД и хранение, безопасность, CI/CD.

#include "db_manager.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <optional>
#include <queue>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <utility>

#include <pqxx/pqxx>

namespace tp3d::db {

// =====================================================================
// Внутренние утилиты
// =====================================================================

namespace {

std::string getEnv(const char* name, const std::string& fallback = {}) {
    const char* v = std::getenv(name);
    return v ? std::string(v) : fallback;
}

int getEnvInt(const char* name, int fallback) {
    const std::string s = getEnv(name);
    if (s.empty()) return fallback;
    try { return std::stoi(s); }
    catch (...) { return fallback; }
}

bool getEnvBool(const char* name, bool fallback) {
    const std::string s = getEnv(name);
    if (s.empty()) return fallback;

    std::string l = s;
    std::transform(l.begin(), l.end(), l.begin(),
                   [](unsigned char c) { return std::tolower(c); });
    return (l == "1" || l == "true" || l == "yes" || l == "on");
}

// Маскирование пароля в строке подключения перед логированием.
std::string redactConnString(const std::string& s) {
    std::string out = s;
    auto pos = out.find("password=");
    if (pos == std::string::npos) return out;

    auto end = out.find(' ', pos);
    if (end == std::string::npos) end = out.size();
    out.replace(pos, end - pos, "password=***");
    return out;
}

// Разбор имени файла миграции: "001_init.sql" → {1, "init"}.
std::optional<std::pair<int, std::string>>
parseMigrationFileName(const std::string& name) {
    if (name.size() < 6) return std::nullopt;
    if (name.substr(name.size() - 4) != ".sql") return std::nullopt;

    const auto underscore = name.find('_');
    if (underscore == std::string::npos || underscore == 0) {
        return std::nullopt;
    }

    int version = 0;
    try { version = std::stoi(name.substr(0, underscore)); }
    catch (...) { return std::nullopt; }

    const std::string desc = name.substr(
        underscore + 1,
        name.size() - underscore - 5);   // без "_" и ".sql"

    return std::make_pair(version, desc);
}

// Формирование строки подключения из DbConfig.
std::string makeConnString(const DbConfig& c) {
    std::ostringstream oss;
    oss << "host="     << c.host
        << " port="    << c.port
        << " dbname="  << c.database
        << " user="    << c.user;
    if (!c.password.empty()) {
        oss << " password=" << c.password;
    }
    if (!c.sslMode.empty()) {
        oss << " sslmode=" << c.sslMode;
    }
    oss << " application_name=" << c.applicationName;
    oss << " connect_timeout="  << c.connectTimeoutSec;
    return oss.str();
}

} // namespace

// =====================================================================
// ConnectionPool
// =====================================================================

namespace {

class ConnectionPool {
public:
    ConnectionPool(std::string connString, std::size_t size)
        : connString_(std::move(connString)),
          size_(std::max<std::size_t>(1, size)) {}

    ~ConnectionPool() { shutdown(); }

    ConnectionPool(const ConnectionPool&)            = delete;
    ConnectionPool& operator=(const ConnectionPool&) = delete;

    // Забрать соединение из пула (создать при необходимости).
    // Если пул исчерпан и все соединения заняты — блокируемся на cv_.
    std::shared_ptr<pqxx::connection> acquire() {
        std::unique_lock<std::mutex> lock(mutex_);

        if (!pool_.empty()) {
            auto c = pool_.front();
            pool_.pop();
            return c;
        }

        if (created_ < size_) {
            auto c = std::make_shared<pqxx::connection>(connString_);
            ++created_;
            return c;
        }

        // Ждём освобождения.
        cv_.wait(lock, [this] { return !pool_.empty(); });
        auto c = pool_.front();
        pool_.pop();
        return c;
    }

    // Вернуть соединение в пул.
    void release(std::shared_ptr<pqxx::connection> conn) {
        if (!conn) return;

        {
            std::lock_guard<std::mutex> lock(mutex_);
            pool_.push(std::move(conn));
        }
        cv_.notify_one();
    }

    void shutdown() noexcept {
        std::lock_guard<std::mutex> lock(mutex_);

        while (!pool_.empty()) pool_.pop();
        created_ = 0;

        cv_.notify_all();
    }

    std::size_t active() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return pool_.size();
    }

private:
    std::string connString_;
    std::size_t size_;

    std::queue<std::shared_ptr<pqxx::connection>> pool_;
    std::size_t created_{0};

    mutable std::mutex      mutex_;
    std::condition_variable cv_;
};

// RAII-обёртка для возврата соединения в пул.
class PooledConnection {
public:
    PooledConnection(ConnectionPool& pool,
                     std::shared_ptr<pqxx::connection> conn)
        : pool_(&pool), conn_(std::move(conn)) {}

    ~PooledConnection() {
        if (pool_ && conn_) pool_->release(std::move(conn_));
    }

    PooledConnection(const PooledConnection&)            = delete;
    PooledConnection& operator=(const PooledConnection&) = delete;

    pqxx::connection& ref() { return *conn_; }
    pqxx::connection* operator->() { return conn_.get(); }
    pqxx::connection& operator*()  { return *conn_; }

private:
    ConnectionPool* pool_;
    std::shared_ptr<pqxx::connection> conn_;
};

} // namespace

// =====================================================================
// Transaction
// =====================================================================

Transaction::Transaction(pqxx::connection& conn)
    : work_(std::make_unique<pqxx::work>(conn)) {}

Transaction::~Transaction() {
    if (!finished_ && work_) {
        try {
            work_->abort();
        } catch (...) {
            // Деструктор не должен бросать исключения.
        }
    }
}

void Transaction::commit() {
    if (finished_ || !work_) return;
    work_->commit();
    finished_ = true;
}

void Transaction::rollback() noexcept {
    if (finished_ || !work_) return;
    try {
        work_->abort();
    } catch (...) {
        // Игнорируем: rollback вызывается в т.ч. из деструкторов.
    }
    finished_ = true;
}

// =====================================================================
// DbManager::Impl
// =====================================================================

class DbManager::Impl {
public:
    DbConfig                        config;
    std::unique_ptr<ConnectionPool> pool;
};

// =====================================================================
// Конструктор / деструктор
// =====================================================================

DbManager::DbManager()
    : d_(std::make_unique<Impl>()) {}

DbManager::~DbManager() {
    shutdown();
}

// =====================================================================
// Конфигурация
// =====================================================================

DbConfig DbManager::loadConfig(const std::string& configFile) {
    DbConfig cfg;

    // ---- 1. Файл ----
    if (!configFile.empty() && std::filesystem::exists(configFile)) {
        std::ifstream f(configFile);
        std::string line;

        while (std::getline(f, line)) {
            if (line.empty() || line[0] == '#') continue;

            const auto eq = line.find('=');
            if (eq == std::string::npos) continue;

            const std::string key = line.substr(0, eq);
            const std::string val = line.substr(eq + 1);

            try {
                if      (key == "host")        cfg.host = val;
                else if (key == "port")        cfg.port = static_cast<std::uint16_t>(std::stoi(val));
                else if (key == "database")    cfg.database = val;
                else if (key == "user")        cfg.user = val;
                else if (key == "password")    cfg.password = val;
                else if (key == "sslMode")     cfg.sslMode = val;
                else if (key == "poolSize")    cfg.poolSize = std::stoi(val);
                else if (key == "autoMigrate") cfg.autoMigrate = (val == "1" || val == "true");
            } catch (...) {
                // Некорректное значение в файле — игнорируем.
            }
        }
    }

    // ---- 2. Переменные окружения (приоритет выше файла) ----
    cfg.host             = getEnv("TP3D_DB_HOST",       cfg.host);
    cfg.port             = static_cast<std::uint16_t>(
                               getEnvInt("TP3D_DB_PORT", cfg.port));
    cfg.database         = getEnv("TP3D_DB_NAME",       cfg.database);
    cfg.user             = getEnv("TP3D_DB_USER",       cfg.user);
    cfg.password         = getEnv("TP3D_DB_PASSWORD",   cfg.password);
    cfg.sslMode          = getEnv("TP3D_DB_SSLMODE",    cfg.sslMode);
    cfg.poolSize         = getEnvInt("TP3D_DB_POOL_SIZE", cfg.poolSize);
    cfg.autoMigrate      = getEnvBool("TP3D_DB_AUTO_MIGRATE", cfg.autoMigrate);

    return cfg;
}

// =====================================================================
// Инициализация
// =====================================================================

DbResult DbManager::initialize(const DbConfig& config) {
    DbResult result;

    d_->config = config;

    const std::string connStr = makeConnString(config);

    try {
        d_->pool = std::make_unique<ConnectionPool>(connStr, config.poolSize);

        // Проверяем, что соединение открывается.
        auto c = d_->pool->acquire();
        {
            pqxx::nontransaction ntx(*c);
            ntx.exec("SELECT 1");
        }
        d_->pool->release(std::move(c));

        result.success = true;
    } catch (const pqxx::sql_error& e) {
        result.success      = false;
        result.errorMessage = e.what();
        result.sqlState     = e.sqlstate();
    } catch (const std::exception& e) {
        result.success      = false;
        result.errorMessage = e.what();
    }

    if (!result.success) {
        // Не оставляем полуинициализированный пул.
        d_->pool.reset();
        return result;
    }

    // ---- Миграции ----
    if (config.autoMigrate) {
        const DbResult migResult = migrate();
        if (!migResult.success) {
            result.success = false;
            result.errorMessage =
                "Миграции не применены: " + migResult.errorMessage;
        }
    }

    return result;
}

DbResult DbManager::ping() {
    DbResult result;

    if (!d_->pool) {
        result.errorMessage = "Пул соединений не инициализирован.";
        return result;
    }

    try {
        auto c = d_->pool->acquire();
        {
            pqxx::nontransaction ntx(*c);
            ntx.exec("SELECT 1");
        }
        d_->pool->release(std::move(c));
        result.success = true;
    } catch (const pqxx::sql_error& e) {
        result.errorMessage = e.what();
        result.sqlState     = e.sqlstate();
    } catch (const std::exception& e) {
        result.errorMessage = e.what();
    }

    return result;
}

void DbManager::shutdown() noexcept {
    if (d_ && d_->pool) {
        d_->pool->shutdown();
        d_->pool.reset();
    }
}

std::size_t DbManager::activeConnections() const noexcept {
    if (!d_ || !d_->pool) return 0;
    return d_->pool->active();
}

// =====================================================================
// Транзакции
// =====================================================================

template <typename Func>
auto DbManager::withTransaction(Func&& func)
    -> decltype(func(std::declval<Transaction&>())) {

    if (!d_->pool) {
        throw std::runtime_error("Пул соединений не инициализирован.");
    }

    auto conn = d_->pool->acquire();

    try {
        Transaction tx(*conn);
        auto result = func(tx);
        tx.commit();
        d_->pool->release(std::move(conn));
        return result;
    } catch (...) {
        // Транзакция откатится в деструкторе Transaction.
        d_->pool->release(std::move(conn));
        throw;
    }
}

// Явные инстанцирования для типичных возвращаемых типов.
template int         DbManager::withTransaction<int>        (std::function<int(Transaction&)>&&);
template std::string DbManager::withTransaction<std::string>(std::function<std::string(Transaction&)>&&);
template void        DbManager::withTransaction<void>       (std::function<void(Transaction&)>&&);

// =====================================================================
// Миграции
// =====================================================================

DbResult DbManager::migrate() {
    DbResult result;

    if (!d_->pool) {
        result.errorMessage = "Пул соединений не инициализирован.";
        return result;
    }

    // ---- 1. Таблица учёта миграций ----
    try {
        auto c = d_->pool->acquire();
        {
            pqxx::work tx(*c);
            tx.exec(
                "CREATE TABLE IF NOT EXISTS schema_migrations ("
                "  version     INTEGER PRIMARY KEY,"
                "  description TEXT NOT NULL,"
                "  applied_at  TIMESTAMPTZ NOT NULL DEFAULT NOW()"
                ")");
            tx.commit();
        }
        d_->pool->release(std::move(c));
    } catch (const std::exception& e) {
        result.errorMessage =
            std::string("Не удалось создать schema_migrations: ") + e.what();
        return result;
    }

    // ---- 2. Сбор файлов миграций ----
    const auto dir = d_->config.migrationsDir;
    if (!std::filesystem::exists(dir)) {
        // Нет каталога — нет миграций; это не ошибка.
        result.success = true;
        return result;
    }

    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (!entry.is_regular_file()) continue;
        if (parseMigrationFileName(entry.path().filename().string())) {
            files.push_back(entry.path());
        }
    }

    std::sort(files.begin(), files.end(),
              [](const auto& a, const auto& b) {
                  return a.filename().string() < b.filename().string();
              });

    // ---- 3. Применение миграций ----
    for (const auto& f : files) {
        const auto parsed = parseMigrationFileName(f.filename().string());
        if (!parsed) continue;

        const int         version = parsed->first;
        const std::string desc    = parsed->second;

        if (isMigrationApplied(version)) continue;

        const DbResult r = applyMigration(f, version);
        if (!r.success) {
            result.errorMessage = "Миграция " + f.filename().string() +
                                  " не применена: " + r.errorMessage;
            return result;
        }

        const DbResult rr = recordMigration(version, desc);
        if (!rr.success) {
            result.errorMessage = "Не удалось записать миграцию " +
                                  std::to_string(version) + ": " +
                                  rr.errorMessage;
            return result;
        }
    }

    result.success = true;
    return result;
}

bool DbManager::isMigrationApplied(int version) {
    auto c = d_->pool->acquire();

    bool applied = false;
    {
        pqxx::work tx(*c);
        auto r = tx.exec_params1(
            "SELECT COUNT(*) FROM schema_migrations WHERE version = $1",
            version);
        const auto count = r[0].as<long long>();
        tx.commit();
        applied = (count > 0);
    }

    d_->pool->release(std::move(c));
    return applied;
}

DbResult DbManager::applyMigration(const std::filesystem::path& file,
                                   int /*version*/) {
    DbResult result;

    std::ifstream f(file);
    if (!f) {
        result.errorMessage = "Не удалось открыть файл миграции.";
        return result;
    }

    std::stringstream ss;
    ss << f.rdbuf();
    const std::string sql = ss.str();

    try {
        auto c = d_->pool->acquire();
        {
            pqxx::work tx(*c);
            tx.exec(sql);
            tx.commit();
        }
        d_->pool->release(std::move(c));
        result.success = true;
    } catch (const pqxx::sql_error& e) {
        result.errorMessage = e.what();
        result.sqlState     = e.sqlstate();
    } catch (const std::exception& e) {
        result.errorMessage = e.what();
    }

    return result;
}

DbResult DbManager::recordMigration(int version,
                                    const std::string& description) {
    DbResult result;

    try {
        auto c = d_->pool->acquire();
        {
            pqxx::work tx(*c);
            tx.exec_params(
                "INSERT INTO schema_migrations (version, description) "
                "VALUES ($1, $2)",
                version, description);
            tx.commit();
        }
        d_->pool->release(std::move(c));
        result.success = true;
    } catch (const std::exception& e) {
        result.errorMessage = e.what();
    }

    return result;
}

std::optional<SchemaVersion> DbManager::currentSchemaVersion() {
    if (!d_->pool) return std::nullopt;

    try {
        auto c = d_->pool->acquire();

        std::optional<SchemaVersion> out;
        {
            pqxx::nontransaction ntx(*c);
            auto r = ntx.exec(
                "SELECT version, description, "
                "       to_char(applied_at, 'YYYY-MM-DD\"T\"HH24:MI:SS') "
                "FROM schema_migrations "
                "ORDER BY version DESC LIMIT 1");

            if (!r.empty()) {
                SchemaVersion v;
                v.version     = r[0][0].as<int>();
                v.description = r[0][1].as<std::string>();
                v.appliedAt   = r[0][2].as<std::string>();
                out = v;
            }
        }

        d_->pool->release(std::move(c));
        return out;
    } catch (...) {
        return std::nullopt;
    }
}

std::optional<std::string> DbManager::serverVersion() {
    if (!d_->pool) return std::nullopt;

    try {
        auto c = d_->pool->acquire();

        std::optional<std::string> out;
        {
            pqxx::nontransaction ntx(*c);
            auto r = ntx.exec("SHOW server_version");
            if (!r.empty()) out = r[0][0].as<std::string>();
        }

        d_->pool->release(std::move(c));
        return out;
    } catch (...) {
        return std::nullopt;
    }
}

// =====================================================================
// Экранирование
// =====================================================================

std::string DbManager::quoteIdentifier(const std::string& ident) {
    // Двойные кавычки внутри идентификатора удваиваются.
    std::string out = "\"";
    out.reserve(ident.size() + 2);
    for (char ch : ident) {
        if (ch == '"') out += "\"\"";
        else           out += ch;
    }
    out += "\"";
    return out;
}

std::string DbManager::quoteLiteral(const std::string& value) {
    // Одинарные кавычки удваиваются. Для большинства случаев достаточно;
    // для запросов с параметрами используйте exec_params.
    std::string out = "'";
    out.reserve(value.size() + 2);
    for (char ch : value) {
        if (ch == '\'') out += "''";
        else            out += ch;
    }
    out += "'";
    return out;
}

} // namespace tp3d::db