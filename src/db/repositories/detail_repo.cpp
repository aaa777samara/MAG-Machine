// src/db/repositories/detail_repo.cpp
// Реализация репозитория деталей, версий и носителей.
// Контролируемые аспекты качества: БД и хранение, безопасность, тестирование.
//
// Все SQL-запросы — через exec_params / exec_params1.
// Конкатенация SQL-строк запрещена (см. code_style_guide.md, раздел 9).

#include "detail_repo.h"

#include <algorithm>
#include <cctype>
#include <optional>
#include <string>
#include <utility>

#include <pqxx/pqxx>

namespace tp3d::db {

// =====================================================================
// Внутренние утилиты
// =====================================================================

namespace {

// Допустимые коды классов деталей (совпадают со справочником detail_classes).
bool isValidClassCode(const std::string& c) {
    static const char* allowed[] = {
        "shaft", "flange", "bushing", "body", "plate", "unknown"
    };
    for (auto* a : allowed) {
        if (c == a) return true;
    }
    return false;
}

// Допустимые коды типов носителей (совпадают со справочником media_types).
bool isValidMediaCode(const std::string& c) {
    static const char* allowed[] = {
        "jpg", "jpeg", "pdf", "dxf", "step", "stp", "stl", "iges", "igs"
    };
    for (auto* a : allowed) {
        if (c == a) return true;
    }
    return false;
}

// Усечение строки до допустимой длины (защита от «мусорных» входных данных).
std::string clampString(const std::string& s, std::size_t maxLen) {
    return s.size() <= maxLen ? s : s.substr(0, maxLen);
}

// Обёртка над optional<string>: пустая строка → NULL в БД.
std::optional<std::string> optString(const std::string& s) {
    if (s.empty()) return std::nullopt;
    return s;
}

// Обёртка над optional<int64>: 0 → NULL в БД.
std::optional<std::int64_t> optId(std::int64_t id) {
    if (id <= 0) return std::nullopt;
    return id;
}

// Обёртка над optional<double>: значение должно быть > 0.
std::optional<double> optPositive(double v) {
    if (v <= 0.0) return std::nullopt;
    return v;
}

} // namespace

// =====================================================================
// Конструктор / деструктор
// =====================================================================

DetailRepo::DetailRepo(DbManager& db) : db_(db) {}
DetailRepo::~DetailRepo() = default;

// =====================================================================
// Преобразование строк БД в модели
// =====================================================================

Detail DetailRepo::rowToDetail(const pqxx::row& row) {
    Detail d;
    d.id              = row["id"].as<std::int64_t>();
    d.designation     = row["designation"].as<std::string>();
    d.name            = row["name"].as<std::string>();

    d.materialGrade   = row["material_grade"].is_null()
                            ? std::string{}
                            : row["material_grade"].as<std::string>();
    d.workpieceType   = row["workpiece_type"].is_null()
                            ? std::string{}
                            : row["workpiece_type"].as<std::string>();
    d.detailClassCode = row["detail_class_code"].is_null()
                            ? std::string{}
                            : row["detail_class_code"].as<std::string>();
    d.notes           = row["notes"].is_null()
                            ? std::string{}
                            : row["notes"].as<std::string>();
    d.createdAt       = row["created_at"].as<std::string>();
    d.updatedAt       = row["updated_at"].as<std::string>();
    return d;
}

DetailVersion DetailRepo::rowToVersion(const pqxx::row& row) {
    DetailVersion v;
    v.id            = row["id"].as<std::int64_t>();
    v.detailId      = row["detail_id"].as<std::int64_t>();
    v.versionNumber = row["version_number"].as<int>();
    v.mediaFileId   = row["media_file_id"].as<std::int64_t>();

    v.buildMethod = row["build_method"].is_null()
                        ? std::string{}
                        : row["build_method"].as<std::string>();
    v.isValid     = row["is_valid"].as<bool>();
    v.healed      = row["healed"].as<bool>();

    if (!row["geometry_volume"].is_null()) {
        v.volumeMm3 = row["geometry_volume"].as<double>();
    }
    if (!row["geometry_area"].is_null()) {
        v.areaMm2 = row["geometry_area"].as<double>();
    }
    if (!row["warnings"].is_null()) {
        v.warningsJson = row["warnings"].as<std::string>();
    }

    v.createdAt = row["created_at"].as<std::string>();
    return v;
}

MediaFile DetailRepo::rowToMedia(const pqxx::row& row) {
    MediaFile m;
    m.id            = row["id"].as<std::int64_t>();
    m.fileName      = row["file_name"].as<std::string>();
    m.filePath      = row["file_path"].as<std::string>();
    m.fileSize      = row["file_size"].as<std::int64_t>();
    m.sha256        = row["sha256"].as<std::string>();
    m.mediaTypeCode = row["code"].as<std::string>();
    m.uploadedAt    = row["uploaded_at"].as<std::string>();
    return m;
}

// =====================================================================
// Детали
// =====================================================================

RepoResult DetailRepo::create(const NewDetailParams& params) {
    RepoResult result;

    // ---- 1. Валидация входных данных ----
    if (params.designation.empty()) {
        result.errorMessage = "Не указано обозначение детали.";
        return result;
    }
    if (params.name.empty()) {
        result.errorMessage = "Не указано наименование детали.";
        return result;
    }
    if (!params.detailClassCode.empty() &&
        !isValidClassCode(params.detailClassCode)) {
        result.errorMessage = "Недопустимый код класса детали: " +
                              params.detailClassCode;
        return result;
    }

    try {
        return db_.withTransaction<RepoResult>([&](Transaction& tx) -> RepoResult {
            RepoResult r;

            // ---- 2. Проверка уникальности designation ----
            auto exists = tx.work().exec_params1(
                "SELECT id FROM details WHERE designation = $1",
                clampString(params.designation, 128));
            if (!exists.empty()) {
                r.errorMessage =
                    "Деталь с таким обозначением уже существует.";
                return r;
            }

            // ---- 3. Поиск id класса детали ----
            std::optional<int> classId;
            if (!params.detailClassCode.empty()) {
                auto row = tx.work().exec_params1(
                    "SELECT id FROM detail_classes WHERE code = $1",
                    params.detailClassCode);
                if (!row.empty()) {
                    classId = row[0].as<int>();
                }
            }

            // ---- 4. INSERT ----
            const std::string className =
                params.detailClassCode.empty() ? "unknown"
                                               : params.detailClassCode;
            if (!classId.has_value()) {
                auto row = tx.work().exec_params1(
                    "SELECT id FROM detail_classes WHERE code = $1",
                    className);
                if (!row.empty()) classId = row[0].as<int>();
            }

            pqxx::result inserted;
            if (classId.has_value()) {
                inserted = tx.work().exec_params(
                    "INSERT INTO details "
                    "(designation, name, material_grade, workpiece_type, "
                    " detail_class_id, notes, created_by) "
                    "VALUES ($1, $2, $3, $4, $5, $6, $7) "
                    "RETURNING id",
                    clampString(params.designation, 128),
                    clampString(params.name, 256),
                    optString(clampString(params.materialGrade, 128)),
                    optString(clampString(params.workpieceType, 64)),
                    *classId,
                    optString(params.notes),
                    optId(params.createdBy));
            } else {
                // Класс не найден — вставляем без ссылки.
                inserted = tx.work().exec_params(
                    "INSERT INTO details "
                    "(designation, name, material_grade, workpiece_type, "
                    " notes, created_by) "
                    "VALUES ($1, $2, $3, $4, $5, $6) "
                    "RETURNING id",
                    clampString(params.designation, 128),
                    clampString(params.name, 256),
                    optString(clampString(params.materialGrade, 128)),
                    optString(clampString(params.workpieceType, 64)),
                    optString(params.notes),
                    optId(params.createdBy));
            }

            r.success = true;
            r.id      = inserted[0]["id"].as<std::int64_t>();
            return r;
        });

    } catch (const pqxx::unique_violation&) {
        result.errorMessage =
            "Нарушение уникальности: обозначение уже занято.";
    } catch (const pqxx::sql_error& e) {
        result.errorMessage = std::string("SQL error [") + e.sqlstate() +
                              "]: " + e.what();
    } catch (const std::exception& e) {
        result.errorMessage = e.what();
    }
    return result;
}

bool DetailRepo::update(std::int64_t detailId,
                        const std::string& name,
                        const std::string& materialGrade,
                        const std::string& workpieceType,
                        const std::string& detailClassCode,
                        const std::string& notes) {
    if (detailId <= 0) return false;
    if (!detailClassCode.empty() && !isValidClassCode(detailClassCode)) {
        return false;
    }

    try {
        return db_.withTransaction<bool>([&](Transaction& tx) -> bool {
            // ---- Поиск id класса ----
            std::optional<int> classId;
            if (!detailClassCode.empty()) {
                auto row = tx.work().exec_params1(
                    "SELECT id FROM detail_classes WHERE code = $1",
                    detailClassCode);
                if (!row.empty()) classId = row[0].as<int>();
            }

            auto r = tx.work().exec_params(
                "UPDATE details SET "
                "  name            = $1,"
                "  material_grade  = $2,"
                "  workpiece_type  = $3,"
                "  detail_class_id = $4,"
                "  notes           = $5 "
                "WHERE id = $6",
                clampString(name, 256),
                optString(clampString(materialGrade, 128)),
                optString(clampString(workpieceType, 64)),
                classId.has_value()
                    ? std::optional<int>{ *classId }
                    : std::optional<int>{},
                optString(notes),
                detailId);

            return r.affected_rows() > 0;
        });
    } catch (const std::exception&) {
        return false;
    }
}

bool DetailRepo::remove(std::int64_t detailId) {
    if (detailId <= 0) return false;

    try {
        return db_.withTransaction<bool>([&](Transaction& tx) -> bool {
            // Версии, ТП и УП удаляются каскадно (ON DELETE CASCADE).
            auto r = tx.work().exec_params(
                "DELETE FROM details WHERE id = $1", detailId);
            return r.affected_rows() > 0;
        });
    } catch (const std::exception&) {
        return false;
    }
}

std::optional<Detail> DetailRepo::findById(std::int64_t detailId) const {
    if (detailId <= 0) return std::nullopt;

    try {
        return db_.withTransaction<std::optional<Detail>>(
            [&](Transaction& tx) -> std::optional<Detail> {
                auto r = tx.work().exec_params(
                    "SELECT d.id, d.designation, d.name, d.material_grade, "
                    "       d.workpiece_type, dc.code AS detail_class_code, "
                    "       d.notes, "
                    "       to_char(d.created_at, 'YYYY-MM-DD\"T\"HH24:MI:SS') AS created_at, "
                    "       to_char(d.updated_at, 'YYYY-MM-DD\"T\"HH24:MI:SS') AS updated_at "
                    "FROM details d "
                    "LEFT JOIN detail_classes dc ON dc.id = d.detail_class_id "
                    "WHERE d.id = $1",
                    detailId);
                if (r.empty()) return std::nullopt;
                return rowToDetail(r[0]);
            });
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::optional<Detail>
DetailRepo::findByDesignation(const std::string& designation) const {
    if (designation.empty()) return std::nullopt;

    try {
        return db_.withTransaction<std::optional<Detail>>(
            [&](Transaction& tx) -> std::optional<Detail> {
                auto r = tx.work().exec_params(
                    "SELECT d.id, d.designation, d.name, d.material_grade, "
                    "       d.workpiece_type, dc.code AS detail_class_code, "
                    "       d.notes, "
                    "       to_char(d.created_at, 'YYYY-MM-DD\"T\"HH24:MI:SS') AS created_at, "
                    "       to_char(d.updated_at, 'YYYY-MM-DD\"T\"HH24:MI:SS') AS updated_at "
                    "FROM details d "
                    "LEFT JOIN detail_classes dc ON dc.id = d.detail_class_id "
                    "WHERE d.designation = $1",
                    clampString(designation, 128));
                if (r.empty()) return std::nullopt;
                return rowToDetail(r[0]);
            });
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::vector<Detail> DetailRepo::list(int limit, int offset) const {
    // Защита от некорректных значений.
    if (limit  <= 0)   limit  = 100;
    if (limit  > 1000) limit  = 1000;
    if (offset < 0)    offset = 0;

    try {
        return db_.withTransaction<std::vector<Detail>>(
            [&](Transaction& tx) -> std::vector<Detail> {
                auto r = tx.work().exec_params(
                    "SELECT d.id, d.designation, d.name, d.material_grade, "
                    "       d.workpiece_type, dc.code AS detail_class_code, "
                    "       d.notes, "
                    "       to_char(d.created_at, 'YYYY-MM-DD\"T\"HH24:MI:SS') AS created_at, "
                    "       to_char(d.updated_at, 'YYYY-MM-DD\"T\"HH24:MI:SS') AS updated_at "
                    "FROM details d "
                    "LEFT JOIN detail_classes dc ON dc.id = d.detail_class_id "
                    "ORDER BY d.updated_at DESC, d.id DESC "
                    "LIMIT $1 OFFSET $2",
                    limit, offset);

                std::vector<Detail> out;
                out.reserve(r.size());
                for (const auto& row : r) out.push_back(rowToDetail(row));
                return out;
            });
    } catch (const std::exception&) {
        return {};
    }
}

std::vector<Detail> DetailRepo::searchByName(const std::string& pattern,
                                             int limit) const {
    if (pattern.empty()) return list(limit);
    if (limit  <= 0)   limit = 100;
    if (limit  > 1000) limit = 1000;

    // % добавляем к шаблону на стороне C++ — ILIKE получит готовую строку.
    // Спецсимволы % и _ в pattern не экранируем: это фича поиска.
    const std::string likePattern = "%" + pattern + "%";

    try {
        return db_.withTransaction<std::vector<Detail>>(
            [&](Transaction& tx) -> std::vector<Detail> {
                auto r = tx.work().exec_params(
                    "SELECT d.id, d.designation, d.name, d.material_grade, "
                    "       d.workpiece_type, dc.code AS detail_class_code, "
                    "       d.notes, "
                    "       to_char(d.created_at, 'YYYY-MM-DD\"T\"HH24:MI:SS') AS created_at, "
                    "       to_char(d.updated_at, 'YYYY-MM-DD\"T\"HH24:MI:SS') AS updated_at "
                    "FROM details d "
                    "LEFT JOIN detail_classes dc ON dc.id = d.detail_class_id "
                    "WHERE d.name ILIKE $1 OR d.designation ILIKE $1 "
                    "ORDER BY d.updated_at DESC, d.id DESC "
                    "LIMIT $2",
                    likePattern, limit);

                std::vector<Detail> out;
                out.reserve(r.size());
                for (const auto& row : r) out.push_back(rowToDetail(row));
                return out;
            });
    } catch (const std::exception&) {
        return {};
    }
}

// =====================================================================
// Носители
// =====================================================================

RepoResult DetailRepo::registerMediaFile(const NewMediaFileParams& params) {
    RepoResult result;

    // ---- 1. Валидация ----
    if (params.fileName.empty() || params.filePath.empty()) {
        result.errorMessage = "Не указано имя или путь файла.";
        return result;
    }
    if (params.fileSize <= 0) {
        result.errorMessage = "Недопустимый размер файла.";
        return result;
    }
    if (params.sha256.size() != 64) {
        result.errorMessage = "Некорректная контрольная сумма SHA-256.";
        return result;
    }
    if (!isValidMediaCode(params.mediaTypeCode)) {
        result.errorMessage = "Недопустимый код типа носителя: " +
                              params.mediaTypeCode;
        return result;
    }

    try {
        return db_.withTransaction<RepoResult>([&](Transaction& tx) -> RepoResult {
            RepoResult r;

            // ---- 2. Идемпотентность: проверяем file_path ----
            auto existing = tx.work().exec_params1(
                "SELECT id, sha256 FROM media_files WHERE file_path = $1",
                params.filePath);
            if (!existing.empty()) {
                const std::string existingSha =
                    existing[0]["sha256"].as<std::string>();
                if (existingSha == params.sha256) {
                    // Файл уже зарегистрирован с тем же содержимым.
                    r.success = true;
                    r.id      = existing[0]["id"].as<std::int64_t>();
                    return r;
                }
                r.errorMessage =
                    "Файл с таким путём уже зарегистрирован, "
                    "но контрольная сумма отличается.";
                return r;
            }

            // ---- 3. Поиск id типа носителя ----
            auto mediaTypeRow = tx.work().exec_params1(
                "SELECT id FROM media_types WHERE code = $1",
                params.mediaTypeCode);
            if (mediaTypeRow.empty()) {
                r.errorMessage = "Тип носителя не найден в справочнике.";
                return r;
            }
            const int mediaTypeId = mediaTypeRow[0].as<int>();

            // ---- 4. INSERT ----
            auto inserted = tx.work().exec_params(
                "INSERT INTO media_files "
                "(media_type_id, file_name, file_path, file_size, "
                " sha256, uploaded_by) "
                "VALUES ($1, $2, $3, $4, $5, $6) "
                "RETURNING id",
                mediaTypeId,
                clampString(params.fileName, 256),
                params.filePath,
                params.fileSize,
                params.sha256,
                optId(params.uploadedBy));

            r.success = true;
            r.id      = inserted[0]["id"].as<std::int64_t>();
            return r;
        });

    } catch (const pqxx::unique_violation&) {
        result.errorMessage =
            "Конфликт уникальности при регистрации файла.";
    } catch (const pqxx::sql_error& e) {
        result.errorMessage = std::string("SQL error [") + e.sqlstate() +
                              "]: " + e.what();
    } catch (const std::exception& e) {
        result.errorMessage = e.what();
    }
    return result;
}

std::optional<MediaFile>
DetailRepo::findMediaById(std::int64_t mediaFileId) const {
    if (mediaFileId <= 0) return std::nullopt;

    try {
        return db_.withTransaction<std::optional<MediaFile>>(
            [&](Transaction& tx) -> std::optional<MediaFile> {
                auto r = tx.work().exec_params(
                    "SELECT m.id, m.file_name, m.file_path, m.file_size, "
                    "       m.sha256, mt.code, "
                    "       to_char(m.uploaded_at, 'YYYY-MM-DD\"T\"HH24:MI:SS') AS uploaded_at "
                    "FROM media_files m "
                    "JOIN media_types mt ON mt.id = m.media_type_id "
                    "WHERE m.id = $1",
                    mediaFileId);
                if (r.empty()) return std::nullopt;
                return rowToMedia(r[0]);
            });
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::optional<MediaFile>
DetailRepo::findMediaByPath(const std::string& filePath) const {
    if (filePath.empty()) return std::nullopt;

    try {
        return db_.withTransaction<std::optional<MediaFile>>(
            [&](Transaction& tx) -> std::optional<MediaFile> {
                auto r = tx.work().exec_params(
                    "SELECT m.id, m.file_name, m.file_path, m.file_size, "
                    "       m.sha256, mt.code, "
                    "       to_char(m.uploaded_at, 'YYYY-MM-DD\"T\"HH24:MI:SS') AS uploaded_at "
                    "FROM media_files m "
                    "JOIN media_types mt ON mt.id = m.media_type_id "
                    "WHERE m.file_path = $1",
                    filePath);
                if (r.empty()) return std::nullopt;
                return rowToMedia(r[0]);
            });
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

// =====================================================================
// Версии
// =====================================================================

RepoResult DetailRepo::createVersion(const NewVersionParams& params) {
    RepoResult result;

    // ---- 1. Валидация ----
    if (params.detailId <= 0) {
        result.errorMessage = "Не указан идентификатор детали.";
        return result;
    }
    if (params.mediaFileId <= 0) {
        result.errorMessage = "Не указан идентификатор файла-носителя.";
        return result;
    }

    try {
        return db_.withTransaction<RepoResult>([&](Transaction& tx) -> RepoResult {
            RepoResult r;

            // ---- 2. Проверка существования ссылок ----
            auto detailRow = tx.work().exec_params1(
                "SELECT id FROM details WHERE id = $1", params.detailId);
            if (detailRow.empty()) {
                r.errorMessage = "Деталь не найдена.";
                return r;
            }
            auto mediaRow = tx.work().exec_params1(
                "SELECT id FROM media_files WHERE id = $1", params.mediaFileId);
            if (mediaRow.empty()) {
                r.errorMessage = "Файл-носитель не найден.";
                return r;
            }

            // ---- 3. Определение следующего номера версии ----
            auto versionRow = tx.work().exec_params1(
                "SELECT COALESCE(MAX(version_number), 0) AS v "
                "FROM detail_versions WHERE detail_id = $1",
                params.detailId);
            const int nextVersion = versionRow[0]["v"].as<int>() + 1;

            // ---- 4. INSERT ----
            auto inserted = tx.work().exec_params(
                "INSERT INTO detail_versions "
                "(detail_id, version_number, media_file_id, build_method, "
                " is_valid, healed, geometry_volume, geometry_area, "
                " warnings, created_by) "
                "VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9, $10) "
                "RETURNING id",
                params.detailId,
                nextVersion,
                params.mediaFileId,
                optString(params.buildMethod),
                params.isValid,
                params.healed,
                params.volumeMm3.has_value()
                    ? optPositive(*params.volumeMm3)
                    : std::optional<double>{},
                params.areaMm2.has_value()
                    ? optPositive(*params.areaMm2)
                    : std::optional<double>{},
                optString(params.warningsJson),
                optId(params.createdBy));

            r.success = true;
            r.id      = inserted[0]["id"].as<std::int64_t>();
            return r;
        });

    } catch (const pqxx::unique_violation&) {
        result.errorMessage =
            "Конфликт версии: такая версия уже существует.";
    } catch (const pqxx::sql_error& e) {
        result.errorMessage = std::string("SQL error [") + e.sqlstate() +
                              "]: " + e.what();
    } catch (const std::exception& e) {
        result.errorMessage = e.what();
    }
    return result;
}

std::optional<DetailVersion>
DetailRepo::findVersionById(std::int64_t versionId) const {
    if (versionId <= 0) return std::nullopt;

    try {
        return db_.withTransaction<std::optional<DetailVersion>>(
            [&](Transaction& tx) -> std::optional<DetailVersion> {
                auto r = tx.work().exec_params(
                    "SELECT id, detail_id, version_number, media_file_id, "
                    "       build_method, is_valid, healed, "
                    "       geometry_volume, geometry_area, warnings, "
                    "       to_char(created_at, 'YYYY-MM-DD\"T\"HH24:MI:SS') AS created_at "
                    "FROM detail_versions WHERE id = $1",
                    versionId);
                if (r.empty()) return std::nullopt;
                return rowToVersion(r[0]);
            });
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::vector<DetailVersion>
DetailRepo::listVersions(std::int64_t detailId) const {
    if (detailId <= 0) return {};

    try {
        return db_.withTransaction<std::vector<DetailVersion>>(
            [&](Transaction& tx) -> std::vector<DetailVersion> {
                auto r = tx.work().exec_params(
                    "SELECT id, detail_id, version_number, media_file_id, "
                    "       build_method, is_valid, healed, "
                    "       geometry_volume, geometry_area, warnings, "
                    "       to_char(created_at, 'YYYY-MM-DD\"T\"HH24:MI:SS') AS created_at "
                    "FROM detail_versions WHERE detail_id = $1 "
                    "ORDER BY version_number DESC",
                    detailId);

                std::vector<DetailVersion> out;
                out.reserve(r.size());
                for (const auto& row : r) out.push_back(rowToVersion(row));
                return out;
            });
    } catch (const std::exception&) {
        return {};
    }
}

std::optional<DetailVersion>
DetailRepo::latestVersion(std::int64_t detailId) const {
    if (detailId <= 0) return std::nullopt;

    try {
        return db_.withTransaction<std::optional<DetailVersion>>(
            [&](Transaction& tx) -> std::optional<DetailVersion> {
                auto r = tx.work().exec_params(
                    "SELECT id, detail_id, version_number, media_file_id, "
                    "       build_method, is_valid, healed, "
                    "       geometry_volume, geometry_area, warnings, "
                    "       to_char(created_at, 'YYYY-MM-DD\"T\"HH24:MI:SS') AS created_at "
                    "FROM detail_versions WHERE detail_id = $1 "
                    "ORDER BY version_number DESC LIMIT 1",
                    detailId);
                if (r.empty()) return std::nullopt;
                return rowToVersion(r[0]);
            });
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::optional<geometry::BoundingBox>
DetailRepo::latestBoundingBox(std::int64_t detailId) const {
    if (detailId <= 0) return std::nullopt;

    try {
        return db_.withTransaction<std::optional<geometry::BoundingBox>>(
            [&](Transaction& tx) -> std::optional<geometry::BoundingBox> {
                auto r = tx.work().exec_params(
                    "SELECT geometry_bbox FROM detail_versions "
                    "WHERE detail_id = $1 AND geometry_bbox IS NOT NULL "
                    "ORDER BY version_number DESC LIMIT 1",
                    detailId);

                if (r.empty() || r[0][0].is_null()) return std::nullopt;

                // geometry_bbox — JSONB. Извлекаем значения по ключам.
                // В M3+ — разбор через nlohmann::json.
                const std::string j = r[0][0].as<std::string>();

                auto extract = [&j](const std::string& key)
                    -> std::optional<double> {
                    const std::string pat = "\"" + key + "\":";
                    const auto pos = j.find(pat);
                    if (pos == std::string::npos) return std::nullopt;

                    const auto start = pos + pat.size();
                    const auto end   = j.find_first_of(",}", start);
                    if (end == std::string::npos) return std::nullopt;

                    try {
                        return std::stod(j.substr(start, end - start));
                    } catch (...) {
                        return std::nullopt;
                    }
                };

                auto xMin = extract("xMin");
                auto yMin = extract("yMin");
                auto zMin = extract("zMin");
                auto xMax = extract("xMax");
                auto yMax = extract("yMax");
                auto zMax = extract("zMax");

                if (!xMin || !yMin || !zMin || !xMax || !yMax || !zMax) {
                    return std::nullopt;
                }

                geometry::BoundingBox box;
                box.xMin = *xMin;
                box.yMin = *yMin;
                box.zMin = *zMin;
                box.xMax = *xMax;
                box.yMax = *yMax;
                box.zMax = *zMax;
                return box;
            });
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

int DetailRepo::countVersions(std::int64_t detailId) const {
    if (detailId <= 0) return 0;

    try {
        return db_.withTransaction<int>([&](Transaction& tx) -> int {
            auto r = tx.work().exec_params1(
                "SELECT COUNT(*) FROM detail_versions WHERE detail_id = $1",
                detailId);
            return static_cast<int>(r[0][0].as<long long>());
        });
    } catch (const std::exception&) {
        return 0;
    }
}

} // namespace tp3d::db