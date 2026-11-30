// src/db/repositories/tech_process_repo.h
// Репозиторий ТП, операций и УП.
// Контролируемые аспекты качества: БД и хранение, безопасность, тестирование.
//
// Принципы:
//   - все SQL-запросы — параметризованные (exec_params), конкатенация запрещена;
//   - работа с pqxx — только через DbManager::withTransaction;
//   - ошибки возвращаются в RepoResult, исключения не бросаются наружу;
//   - создание ТП и его операций выполняется в одной транзакции;
//   - копирование запрещено (RAII).
//
// Соответствие схеме БД (001_init.sql):
//   - tech_processes  → TechProcessRecord / NewTechProcessParams
//   - tech_operations → TechOperationRecord
//   - cnc_programs    → CncProgramRecord / NewCncProgramParams
//   - controllers     → controllerCode (code)

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "../db_manager.h"
#include "../../core/tech_process/process_generator.h"

// Forward declaration: используется только в приватных сигнатурах.
namespace pqxx { class row; }

namespace tp3d::db {

// =====================================================================
// Результат операции с идентификатором
// =====================================================================

/// Результат операции репозитория.
/// Отличается от `DbResult` наличием `id` — идентификатора сущности.
struct RepoResult {
    bool         success{false};
    std::int64_t id{0};           ///< ID созданной / найденной сущности.
    std::string  errorMessage;    ///< Текст ошибки для логов / UI.
};

// =====================================================================
// Модели данных
// =====================================================================

/// Технологическая операция (таблица tech_operations).
struct TechOperationRecord {
    std::int64_t id{0};              ///< Первичный ключ.
    std::int64_t techProcessId{0};   ///< Ссылка на tech_processes.id.
    int          sequenceNumber{0};  ///< Номер по порядку (1, 2, 3, ...).
    std::string  code;               ///< Код операции (005, 010, ...).
    std::string  name;               ///< Наименование.
    std::string  equipment;          ///< Оборудование.
    std::string  tooling;            ///< Приспособление / инструмент.
    std::string  transitionsJson;    ///< JSON-массив переходов.
    std::string  dimensionsJson;     ///< JSON-массив контролируемых размеров.
};

/// Технологический процесс (таблица tech_processes).
struct TechProcessRecord {
    std::int64_t id{0};                  ///< Первичный ключ.
    std::int64_t detailVersionId{0};     ///< Ссылка на detail_versions.id.
    std::int64_t productionProgramId{0}; ///< Ссылка на production_programs.id.
    std::string  gostVersion;            ///< Версия ГОСТ (например, "3.1404-86").

    // Карты комплекта ТД (МК, ОК, КТП, КЭ, КК).
    std::string  routeCard;              ///< МК — маршрутная карта.
    std::string  operationalCards;       ///< ОК — операционные карты.
    std::string  techProcessCard;        ///< КТП — карта технологического процесса.
    std::string  sketchCards;            ///< КЭ — карты эскизов.
    std::string  controlCard;            ///< КК — карта контроля.

    std::string  operationsJson;         ///< JSON-снимок списка операций.
    std::string  createdAt;              ///< ISO 8601 (UTC).
    std::string  updatedAt;              ///< ISO 8601 (UTC).

    /// Операции ТП. Заполняется только `findById` (при явном запросе).
    std::vector<TechOperationRecord> operations;
};

/// Управляющая программа (таблица cnc_programs).
struct CncProgramRecord {
    std::int64_t id{0};                  ///< Первичный ключ.
    std::int64_t detailVersionId{0};     ///< Ссылка на detail_versions.id.
    std::string  controllerCode;         ///< fanuc / siemens / heidenhain / haas.
    std::string  programNumber;          ///< Номер программы (O-номер).
    std::string  programName;            ///< Наименование программы.
    std::string  programText;            ///< Текст G-кода.
    std::optional<double> estimatedTimeMin; ///< Оценочное время обработки, мин.
    std::optional<std::string> checksumSha256; ///< SHA-256 текста УП.
    std::string  operationsJson;         ///< JSON-снимок операций.
    std::string  generatedAt;            ///< ISO 8601 (UTC).
};

// =====================================================================
// Параметры создания
// =====================================================================

/// Параметры создания ТП.
struct NewTechProcessParams {
    std::int64_t detailVersionId{0};     ///< Обязательное.
    std::int64_t productionProgramId{0}; ///< Обязательное.
    std::string  gostVersion{"3.1404-86"}; ///< Версия ГОСТ.

    // Карты комплекта ТД (могут быть пустыми).
    std::string  routeCard;
    std::string  operationalCards;
    std::string  techProcessCard;
    std::string  sketchCards;
    std::string  controlCard;

    std::string  operationsJson;         ///< JSON-снимок списка операций.

    /// Операции, записываемые в tech_operations (в одной транзакции).
    std::vector<tech_process::Operation> operations;

    std::int64_t createdBy{0};           ///< users.id или 0.
};

/// Параметры создания УП.
struct NewCncProgramParams {
    std::int64_t detailVersionId{0};     ///< Обязательное.
    std::string  controllerCode{"fanuc"};///< fanuc / siemens / heidenhain / haas.
    std::string  programNumber;          ///< O-номер.
    std::string  programName;            ///< Наименование программы.
    std::string  programText;            ///< Обязательное, непустое.
    std::optional<double> estimatedTimeMin;   ///< Опционально.
    std::optional<std::string> checksumSha256;///< Опционально, 64 hex.
    std::string  operationsJson;         ///< JSON-снимок операций.
    std::int64_t generatedBy{0};         ///< users.id или 0.
};

// =====================================================================
// TechProcessRepo
// =====================================================================

/// Репозиторий ТП, операций и УП.
///
/// Все методы:
///   - выполняются в одной транзакции (`DbManager::withTransaction`);
///   - используют параметризованные запросы;
///   - возвращают `RepoResult` / `std::optional` / `std::vector`;
///   - не бросают исключений — ошибки в `errorMessage`.
///
/// Экземпляр хранит ссылку на `DbManager`, но не владеет ею.
class TechProcessRepo {
public:
    /// @param db Менеджер БД (должен быть инициализирован).
    explicit TechProcessRepo(DbManager& db);
    ~TechProcessRepo();

    TechProcessRepo(const TechProcessRepo&)            = delete;
    TechProcessRepo& operator=(const TechProcessRepo&) = delete;
    TechProcessRepo(TechProcessRepo&&)                 = delete;
    TechProcessRepo& operator=(TechProcessRepo&&)      = delete;

    // -----------------------------------------------------------------
    // ТП
    // -----------------------------------------------------------------

    /// Создать ТП вместе с операциями.
    /// Операции записываются в tech_operations в той же транзакции:
    /// при ошибке в любой операции откатывается весь ТП.
    RepoResult create(const NewTechProcessParams& params);

    /// Найти ТП по ID (без операций; operations заполняются вызовом
    /// `listOperations`).
    std::optional<TechProcessRecord> findById(std::int64_t techProcessId) const;

    /// Все ТП для версии детали (по убыванию даты создания).
    std::vector<TechProcessRecord> listByVersion(std::int64_t detailVersionId) const;

    /// Последний (самый свежий) ТП для версии детали.
    std::optional<TechProcessRecord>
        latestForVersion(std::int64_t detailVersionId) const;

    /// Удалить ТП. Операции удаляются каскадно (ON DELETE CASCADE).
    bool remove(std::int64_t techProcessId);

    // -----------------------------------------------------------------
    // Операции ТП
    // -----------------------------------------------------------------

    /// Все операции ТП, упорядоченные по `sequence_number`.
    std::vector<TechOperationRecord>
        listOperations(std::int64_t techProcessId) const;

    // -----------------------------------------------------------------
    // УП
    // -----------------------------------------------------------------

    /// Создать УП.
    RepoResult createCncProgram(const NewCncProgramParams& params);

    /// Найти УП по ID (с текстом программы).
    std::optional<CncProgramRecord> findCncById(std::int64_t cncProgramId) const;

    /// Все УП для версии детали (по убыванию даты генерации).
    std::vector<CncProgramRecord>
        listCncByVersion(std::int64_t detailVersionId) const;

    /// Последняя УП для версии детали.
    /// @param controllerCode Если не пусто — фильтр по коду стойки.
    std::optional<CncProgramRecord>
        latestCncForVersion(std::int64_t detailVersionId,
                            const std::string& controllerCode = {}) const;

    /// Удалить УП.
    bool removeCncProgram(std::int64_t cncProgramId);

    /// Только текст УП (без метаданных).
    std::optional<std::string> cncProgramText(std::int64_t cncProgramId) const;

private:
    // -----------------------------------------------------------------
    // Преобразование строк БД в модели
    // -----------------------------------------------------------------

    static TechProcessRecord   rowToTechProcess(const pqxx::row& row);
    static TechOperationRecord rowToOperation  (const pqxx::row& row);
    static CncProgramRecord    rowToCnc        (const pqxx::row& row);

    // -----------------------------------------------------------------
    // Утилиты
    // -----------------------------------------------------------------

    /// Проверка допустимости кода стойки ЧПУ (белый список).
    static bool isKnownController(const std::string& code);

    // -----------------------------------------------------------------
    // Данные
    // -----------------------------------------------------------------

    DbManager& db_;
};

} // namespace tp3d::db