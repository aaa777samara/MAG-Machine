// src/db/repositories/detail_repo.h
// Репозиторий деталей, версий и носителей.
// Контролируемые аспекты качества: БД и хранение, безопасность, тестирование.
//
// Принципы:
//   - все SQL-запросы — параметризованные (exec_params), конкатенация запрещена;
//   - работа с pqxx — только через DbManager::withTransaction;
//   - ошибки возвращаются в RepoResult, исключения не бросаются наружу;
//   - копирование запрещено (RAII).
//
// Соответствие схеме БД (001_init.sql):
//   - details            → Detail / NewDetailParams
//   - detail_versions    → DetailVersion / NewVersionParams
//   - media_files        → MediaFile / NewMediaFileParams
//   - media_types        → mediaTypeCode (code)

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "../db_manager.h"
#include "../../core/geometry/geometry_engine.h"

// Forward declaration: используется только в приватных сигнатурах.
namespace pqxx { class row; }

namespace tp3d::db {

// =====================================================================
// Результат операции с идентификатором
// =====================================================================

/// Результат операции репозитория.
///
/// Отличается от `DbResult` наличием `id` — идентификатора созданной
/// или найденной сущности.
struct RepoResult {
    bool         success{false};
    std::int64_t id{0};           ///< ID созданной / найденной сущности.
    std::string  errorMessage;    ///< Текст ошибки для логов / UI.
};

// =====================================================================
// Модели данных
// =====================================================================

/// Файл-носитель (таблица media_files).
struct MediaFile {
    std::int64_t id{0};              ///< Первичный ключ.
    std::string  fileName;           ///< Имя файла (без пути).
    std::string  filePath;           ///< Абсолютный путь / ключ хранилища.
    std::int64_t fileSize{0};        ///< Размер в байтах.
    std::string  sha256;             ///< SHA-256 (64 hex-символа).
    std::string  mediaTypeCode;      ///< jpg / pdf / dxf / step / stl / iges.
    std::string  uploadedAt;         ///< ISO 8601 (UTC).
};

/// Версия детали (таблица detail_versions).
struct DetailVersion {
    std::int64_t id{0};              ///< Первичный ключ.
    std::int64_t detailId{0};        ///< Ссылка на details.id.
    int          versionNumber{0};   ///< Порядковый номер версии.
    std::int64_t mediaFileId{0};     ///< Ссылка на media_files.id.
    std::string  buildMethod;        ///< extrude / revolve / imported.
    bool         isValid{false};     ///< BRepCheck_Analyzer пройден.
    bool         healed{false};      ///< Healing применялся.
    std::optional<double> volumeMm3; ///< Объём, мм³.
    std::optional<double> areaMm2;   ///< Площадь поверхности, мм².
    std::string  warningsJson;       ///< JSON-массив предупреждений.
    std::string  createdAt;          ///< ISO 8601 (UTC).
};

/// Деталь (таблица details).
struct Detail {
    std::int64_t id{0};              ///< Первичный ключ.
    std::string  designation;        ///< Обозначение по ЕСКД (уникально).
    std::string  name;               ///< Наименование.
    std::string  materialGrade;      ///< Марка материала.
    std::string  workpieceType;      ///< Прокат / поковка / отливка / ...
    std::string  detailClassCode;    ///< shaft / flange / bushing / body / plate / unknown.
    std::string  notes;              ///< Примечания.
    std::string  createdAt;          ///< ISO 8601 (UTC).
    std::string  updatedAt;          ///< ISO 8601 (UTC).
};

// =====================================================================
// Параметры создания
// =====================================================================

/// Параметры создания новой детали.
struct NewDetailParams {
    std::string  designation;        ///< Обязательное. Уникально.
    std::string  name;               ///< Обязательное.
    std::string  materialGrade;      ///< Опционально.
    std::string  workpieceType;      ///< Опционально.
    std::string  detailClassCode;    ///< По умолчанию "unknown".
    std::string  notes;              ///< Опционально.
    std::int64_t createdBy{0};       ///< users.id или 0.
};

/// Параметры регистрации файла-носителя.
struct NewMediaFileParams {
    std::string  fileName;           ///< Обязательное.
    std::string  filePath;           ///< Обязательное, уникально.
    std::int64_t fileSize{0};        ///< Обязательное, > 0.
    std::string  sha256;             ///< Обязательное, 64 hex-символа.
    std::string  mediaTypeCode;      ///< jpg / pdf / dxf / step / stl / iges.
    std::int64_t uploadedBy{0};      ///< users.id или 0.
};

/// Параметры создания новой версии детали.
struct NewVersionParams {
    std::int64_t detailId{0};        ///< Обязательное.
    std::int64_t mediaFileId{0};     ///< Обязательное.
    std::string  buildMethod;        ///< extrude / revolve / imported.
    bool         isValid{false};     ///< BRepCheck_Analyzer пройден.
    bool         healed{false};      ///< Healing применялся.
    std::optional<double> volumeMm3; ///< Опционально.
    std::optional<double> areaMm2;   ///< Опционально.
    std::string  warningsJson;       ///< JSON-массив предупреждений.
    std::int64_t createdBy{0};       ///< users.id или 0.
};

// =====================================================================
// DetailRepo
// =====================================================================

/// Репозиторий деталей, версий и носителей.
///
/// Все методы:
///   - выполняются в одной транзакции (`DbManager::withTransaction`);
///   - используют параметризованные запросы;
///   - возвращают `RepoResult` / `std::optional` / `std::vector`;
///   - не бросают исключений — ошибки в `errorMessage`.
///
/// Экземпляр хранит ссылку на `DbManager`, но не владеет ею.
class DetailRepo {
public:
    /// @param db Менеджер БД (должен быть инициализирован).
    explicit DetailRepo(DbManager& db);
    ~DetailRepo();

    DetailRepo(const DetailRepo&)            = delete;
    DetailRepo& operator=(const DetailRepo&) = delete;
    DetailRepo(DetailRepo&&)                 = delete;
    DetailRepo& operator=(DetailRepo&&)      = delete;

    // -----------------------------------------------------------------
    // Детали
    // -----------------------------------------------------------------

    /// Создать деталь.
    /// Проверяет уникальность `designation`; при конфликте — ошибка.
    RepoResult create(const NewDetailParams& params);

    /// Обновить поля детали (только разрешённые).
    /// @return true, если строка обновлена.
    bool update(std::int64_t detailId,
                const std::string& name,
                const std::string& materialGrade,
                const std::string& workpieceType,
                const std::string& detailClassCode,
                const std::string& notes);

    /// Удалить деталь. Версии и ТП удаляются каскадно (ON DELETE CASCADE).
    /// @return true, если строка удалена.
    bool remove(std::int64_t detailId);

    /// Найти деталь по ID.
    std::optional<Detail> findById(std::int64_t detailId) const;

    /// Найти деталь по обозначению по ЕСКД.
    std::optional<Detail> findByDesignation(const std::string& designation) const;

    /// Список деталей с пагинацией.
    /// @param limit  Максимум записей (1..1000). По умолчанию 100.
    /// @param offset Смещение (>= 0).
    std::vector<Detail> list(int limit = 100, int offset = 0) const;

    /// Поиск деталей по name / designation (ILIKE, регистронезависимо).
    std::vector<Detail> searchByName(const std::string& pattern,
                                     int limit = 100) const;

    // -----------------------------------------------------------------
    // Носители
    // -----------------------------------------------------------------

    /// Зарегистрировать файл-носитель (идемпотентно).
    ///
    /// Поведение:
    ///   - если `filePath` уже зарегистрирован и `sha256` совпадает —
    ///     возвращает существующий ID;
    ///   - если `filePath` тот же, а `sha256` другой — ошибка;
    ///   - иначе — создаёт новую запись.
    RepoResult registerMediaFile(const NewMediaFileParams& params);

    /// Найти файл-носитель по ID.
    std::optional<MediaFile> findMediaById(std::int64_t mediaFileId) const;

    /// Найти файл-носитель по пути.
    std::optional<MediaFile> findMediaByPath(const std::string& filePath) const;

    // -----------------------------------------------------------------
    // Версии
    // -----------------------------------------------------------------

    /// Создать новую версию детали.
    /// Номер версии определяется автоматически (MAX + 1).
    RepoResult createVersion(const NewVersionParams& params);

    /// Найти версию по ID.
    std::optional<DetailVersion> findVersionById(std::int64_t versionId) const;

    /// Все версии детали, отсортированные по убыванию номера.
    std::vector<DetailVersion> listVersions(std::int64_t detailId) const;

    /// Последняя (актуальная) версия детали.
    std::optional<DetailVersion> latestVersion(std::int64_t detailId) const;

    /// Габариты последней версии (из geometry_bbox).
    std::optional<geometry::BoundingBox>
        latestBoundingBox(std::int64_t detailId) const;

    /// Число версий детали.
    int countVersions(std::int64_t detailId) const;

private:
    // -----------------------------------------------------------------
    // Преобразование строк БД в модели
    // -----------------------------------------------------------------

    static Detail        rowToDetail (const pqxx::row& row);
    static DetailVersion rowToVersion(const pqxx::row& row);
    static MediaFile     rowToMedia  (const pqxx::row& row);

    // -----------------------------------------------------------------
    // Данные
    // -----------------------------------------------------------------

    DbManager& db_;
};

} // namespace tp3d::db