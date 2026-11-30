// src/db/db_manager.h
// Менеджер подключения к PostgreSQL: пул соединений, транзакции,
// миграции, экранирование.
// Контролируемые аспекты качества: БД и хранение, безопасность, CI/CD.
//
// Принципы:
//   - единственная точка работы с PostgreSQL во всём проекте (ADR-3);
//   - все запросы — параметризованные (exec_params), конкатенация запрещена;
//   - RAII-транзакции: откат в деструкторе, commit — явный;
//   - пул соединений ограничен по размеру (защита от исчерпания);
//   - ошибки возвращаются в DbResult, исключения не бросаются наружу;
//   - копирование запрещено (RAII, pimpl).

#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

// Единственное место, где проект «знает» про pqxx.
#include <pqxx/pqxx>

namespace tp3d::db {

// =====================================================================
// Конфигурация
// =====================================================================

/// Параметры подключения к PostgreSQL.
///
/// Загружаются в порядке приоритета:
///   1. аргументы `DbManager::loadConfig`;
///   2. переменные окружения `TP3D_DB_*`;
///   3. файл `db.conf` (INI-подобный key=value);
///   4. значения по умолчанию из этой структуры.
struct DbConfig {
    std::string   host{"localhost"};              ///< Хост PostgreSQL.
    std::uint16_t port{5432};                     ///< Порт.
    std::string   database{"tp3d"};               ///< Имя БД.
    std::string   user{"tp3d_app"};               ///< Пользователь БД.
    std::string   password;                       ///< Пароль (не логируется).
    std::string   sslMode{"prefer"};              ///< disable/prefer/require/verify-full.
    std::string   applicationName{"TP3D"};        ///< application_name для pg_stat.
    int           connectTimeoutSec{10};          ///< Таймаут подключения, с.
    int           poolSize{4};                    ///< Размер пула соединений.
    bool          autoMigrate{true};              ///< Применять миграции при старте.
    std::string   migrationsDir{"migrations"};    ///< Каталог SQL-миграций.
};

// =====================================================================
// Результаты и версии схемы
// =====================================================================

/// Результат операции с БД.
struct DbResult {
    bool        success{false};
    std::string errorMessage;   ///< Текст ошибки для логов/UI.
    std::string sqlState;       ///< SQLSTATE (5 символов), если применимо.
};

/// Информация о версии схемы БД.
struct SchemaVersion {
    int         version{0};    ///< Номер применённой миграции.
    std::string description;   ///< Человекочитаемое описание.
    std::string appliedAt;     ///< ISO 8601 (UTC).
};

// =====================================================================
// Транзакция
// =====================================================================

/// RAII-обёртка над `pqxx::work`.
///
/// Поведение:
///   - `commit()` — фиксирует изменения;
///   - `rollback()` — откатывает явно;
///   - деструктор откатывает транзакцию, если не было commit().
///
/// Экземпляр не копируется; время жизни — внутри `withTransaction`.
class Transaction {
public:
    /// Создать транзакцию на указанном соединении.
    /// @throws pqxx::sql_error при ошибке начала транзакции.
    explicit Transaction(pqxx::connection& conn);
    ~Transaction();

    Transaction(const Transaction&)            = delete;
    Transaction& operator=(const Transaction&) = delete;
    Transaction(Transaction&&)                 = delete;
    Transaction& operator=(Transaction&&)      = delete;

    /// Доступ к рабочему объекту pqxx для выполнения запросов.
    /// Все запросы обязаны использовать `exec_params` / `exec_params1`.
    pqxx::work& work() noexcept { return *work_; }

    /// Зафиксировать изменения.
    void commit();

    /// Откатить изменения. Не бросает исключений (noexcept).
    void rollback() noexcept;

private:
    std::unique_ptr<pqxx::work> work_;
    bool                        finished_{false};
};

// =====================================================================
// DbManager
// =====================================================================

/// Менеджер подключения к PostgreSQL.
///
/// Отвечает за:
///   - загрузку конфигурации (файл / ENV / значения по умолчанию);
///   - пул соединений (`poolSize`);
///   - выполнение лямбд в транзакции (`withTransaction`);
///   - применение миграций (`migrate`);
///   - экранирование идентификаторов и литералов.
///
/// Не работает с бизнес-сущностями: репозитории (`detail_repo`,
/// `tech_process_repo`) используют `withTransaction` и `exec_params`.
class DbManager {
public:
    DbManager();
    ~DbManager();

    // Копирование и перемещение запрещены (RAII, pimpl).
    DbManager(const DbManager&)            = delete;
    DbManager& operator=(const DbManager&) = delete;
    DbManager(DbManager&&)                 = delete;
    DbManager& operator=(DbManager&&)      = delete;

    // -----------------------------------------------------------------
    // Конфигурация
    // -----------------------------------------------------------------

    /// Загрузить конфигурацию из файла и переменных окружения.
    ///
    /// Приоритет:
    ///   1. `TP3D_DB_HOST`, `TP3D_DB_PORT`, `TP3D_DB_NAME`,
    ///      `TP3D_DB_USER`, `TP3D_DB_PASSWORD`, `TP3D_DB_SSLMODE`,
    ///      `TP3D_DB_POOL_SIZE`, `TP3D_DB_AUTO_MIGRATE`;
    ///   2. файл `configFile` (по умолчанию `db.conf`);
    ///   3. значения по умолчанию из `DbConfig`.
    ///
    /// @param configFile Путь к файлу конфигурации (пусто — пропустить).
    static DbConfig loadConfig(const std::string& configFile = "db.conf");

    // -----------------------------------------------------------------
    // Подключение
    // -----------------------------------------------------------------

    /// Инициализировать пул соединений.
    /// Если `config.autoMigrate == true` — применить миграции.
    /// @return DbResult.success == true при успехе.
    DbResult initialize(const DbConfig& config);

    /// Проверить соединение (SELECT 1).
    DbResult ping();

    /// Закрыть все соединения. Идемпотентен.
    void shutdown() noexcept;

    /// Число свободных соединений в пуле (для мониторинга).
    std::size_t activeConnections() const noexcept;

    // -----------------------------------------------------------------
    // Транзакции
    // -----------------------------------------------------------------

    /// Выполнить лямбду в транзакции.
    ///
    /// Поведение:
    ///   - соединение берётся из пула и возвращается даже при исключении;
    ///   - транзакция автоматически коммитится после успешного func;
    ///   - при исключении — откат и проброс исключения.
    ///
    /// @param func Лямбда вида `T(Transaction&)`.
    /// @return Значение, возвращённое func.
    /// @throws std::runtime_error если пул не инициализирован.
    template <typename Func>
    auto withTransaction(Func&& func)
        -> decltype(func(std::declval<Transaction&>()));

    // -----------------------------------------------------------------
    // Миграции
    // -----------------------------------------------------------------

    /// Применить все неприменённые миграции из `migrationsDir`.
    /// Идемпотентно: файлы, записанные в `schema_migrations`,
    /// пропускаются.
    /// @return DbResult.success == true, если все миграции применены.
    DbResult migrate();

    /// Текущая версия схемы (последняя применённая миграция).
    /// @return SchemaVersion или std::nullopt при ошибке / пустой БД.
    std::optional<SchemaVersion> currentSchemaVersion();

    // -----------------------------------------------------------------
    // Служебные
    // -----------------------------------------------------------------

    /// Версия сервера PostgreSQL (SHOW server_version).
    std::optional<std::string> serverVersion();

    // -----------------------------------------------------------------
    // Экранирование (статическое; см. примечание)
    // -----------------------------------------------------------------

    /// Экранировать SQL-идентификатор (имя таблицы/столбца).
    /// Двойные кавычки внутри идентификатора удваиваются.
    ///
    /// Примечание: применять только там, где параметризация невозможна
    /// (динамические имена таблиц). В проекте такие случаи не используются,
    /// метод оставлен для расширений и тестируется.
    static std::string quoteIdentifier(const std::string& ident);

    /// Экранировать строковый литерал (одинарные кавычки удваиваются).
    ///
    /// Примечание: предпочтительна параметризация через exec_params.
    /// Метод — для случаев, когда параметризация невозможна (DDL).
    static std::string quoteLiteral(const std::string& value);

private:
    /// Применить одну миграцию из файла.
    /// SQL выполняется в одной транзакции; при ошибке — откат.
    DbResult applyMigration(const std::filesystem::path& file,
                            int version);

    /// Проверить, применена ли миграция с указанной версией.
    bool isMigrationApplied(int version);

    /// Зарегистрировать миграцию в schema_migrations.
    DbResult recordMigration(int version,
                             const std::string& description);

    class Impl;
    std::unique_ptr<Impl> d_;
};

} // namespace tp3d::db