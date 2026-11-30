// src/db/repositories/tech_process_repo.cpp
// Реализация репозитория ТП, операций и УП.
// Контролируемые аспекты качества: БД и хранение, безопасность, тестирование.
//
// Все SQL-запросы — через exec_params / exec_params1.
// Конкатенация SQL-строк запрещена (см. code_style_guide.md, раздел 9).

#include "tech_process_repo.h"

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

// Допустимые коды стоек ЧПУ (совпадают со справочником controllers).
bool isKnownControllerCode(const std::string& c) {
    static const char* allowed[] = {
        "fanuc", "siemens", "heidenhain", "haas"
    };
    for (auto* a : allowed) {
        if (c == a) return true;
    }
    return false;
}

// Усечение строки до допустимой длины.
std::string clampString(const std::string& s, std::size_t maxLen) {
    return s.size() <= maxLen ? s : s.substr(0, maxLen);
}

// Пустая строка → NULL в БД.
std::optional<std::string> optString(const std::string& s) {
    if (s.empty()) return std::nullopt;
    return s;
}

// 0 → NULL в БД.
std::optional<std::int64_t> optId(std::int64_t id) {
    if (id <= 0) return std::nullopt;
    return id;
}

// Положительное число → значение; иначе NULL.
std::optional<double> optPositive(double v) {
    if (v <= 0.0) return std::nullopt;
    return v;
}

// Код операции: три цифры. Если не соответствует — заменяется на "000".
bool isValidOperationCode(const std::string& code) {
    if (code.size() != 3) return false;
    for (char c : code) {
        if (c < '0' || c > '9') return false;
    }
    return true;
}

// Сериализация массива строк в JSON-массив (для JSONB-полей).
std::string toJsonStringArray(const std::vector<std::string>& v) {
    std::string out = "[";
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (i) out += ",";
        out += "\"";
        for (char c : v[i]) {
            switch (c) {
                case '"':  out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\n': out += "\\n";  break;
                case '\r': out += "\\r";  break;
                case '\t': out += "\\t";  break;
                default:   out += c;      break;
            }
        }
        out += "\"";
    }
    out += "]";
    return out;
}

} // namespace

// =====================================================================
// Конструктор / деструктор
// =====================================================================

TechProcessRepo::TechProcessRepo(DbManager& db) : db_(db) {}
TechProcessRepo::~TechProcessRepo() = default;

// =====================================================================
// Утилиты (приватные)
// =====================================================================

bool TechProcessRepo::isKnownController(const std::string& code) {
    return isKnownControllerCode(code);
}

// =====================================================================
// Преобразование строк БД в модели
// =====================================================================

TechProcessRecord TechProcessRepo::rowToTechProcess(const pqxx::row& row) {
    TechProcessRecord r;
    r.id                  = row["id"].as<std::int64_t>();
    r.detailVersionId     = row["detail_version_id"].as<std::int64_t>();
    r.productionProgramId = row["production_program_id"].as<std::int64_t>();
    r.gostVersion         = row["gost_version"].as<std::string>();

    r.routeCard        = row["route_card"].is_null()
                            ? std::string{}
                            : row["route_card"].as<std::string>();
    r.operationalCards = row["operational_cards"].is_null()
                            ? std::string{}
                            : row["operational_cards"].as<std::string>();
    r.techProcessCard  = row["tech_process_card"].is_null()
                            ? std::string{}
                            : row["tech_process_card"].as<std::string>();
    r.sketchCards      = row["sketch_cards"].is_null()
                            ? std::string{}
                            : row["sketch_cards"].as<std::string>();
    r.controlCard      = row["control_card"].is_null()
                            ? std::string{}
                            : row["control_card"].as<std::string>();

    r.operationsJson = row["operations"].is_null()
                            ? std::string{}
                            : row["operations"].as<std::string>();
    r.createdAt      = row["created_at"].as<std::string>();
    r.updatedAt      = row["updated_at"].as<std::string>();
    return r;
}

TechOperationRecord TechProcessRepo::rowToOperation(const pqxx::row& row) {
    TechOperationRecord r;
    r.id             = row["id"].as<std::int64_t>();
    r.techProcessId  = row["tech_process_id"].as<std::int64_t>();
    r.sequenceNumber = row["sequence_number"].as<int>();
    r.code           = row["code"].as<std::string>();
    r.name           = row["name"].as<std::string>();

    r.equipment = row["equipment"].is_null()
                      ? std::string{}
                      : row["equipment"].as<std::string>();
    r.tooling   = row["tooling"].is_null()
                      ? std::string{}
                      : row["tooling"].as<std::string>();

    r.transitionsJson = row["transitions"].is_null()
                            ? std::string{}
                            : row["transitions"].as<std::string>();
    r.dimensionsJson  = row["dimensions"].is_null()
                            ? std::string{}
                            : row["dimensions"].as<std::string>();
    return r;
}

CncProgramRecord TechProcessRepo::rowToCnc(const pqxx::row& row) {
    CncProgramRecord r;
    r.id              = row["id"].as<std::int64_t>();
    r.detailVersionId = row["detail_version_id"].as<std::int64_t>();
    r.controllerCode  = row["controller_code"].as<std::string>();

    r.programNumber = row["program_number"].is_null()
                          ? std::string{}
                          : row["program_number"].as<std::string>();
    r.programName   = row["program_name"].is_null()
                          ? std::string{}
                          : row["program_name"].as<std::string>();
    r.programText   = row["program_text"].as<std::string>();

    if (!row["estimated_time_min"].is_null()) {
        r.estimatedTimeMin = row["estimated_time_min"].as<double>();
    }
    if (!row["checksum_sha256"].is_null()) {
        r.checksumSha256 = row["checksum_sha256"].as<std::string>();
    }

    r.operationsJson = row["operations"].is_null()
                           ? std::string{}
                           : row["operations"].as<std::string>();
    r.generatedAt    = row["generated_at"].as<std::string>();
    return r;
}

// =====================================================================
// ТП
// =====================================================================

RepoResult TechProcessRepo::create(const NewTechProcessParams& params) {
    RepoResult result;

    // ---- 1. Валидация входных данных ----
    if (params.detailVersionId <= 0) {
        result.errorMessage = "Не указан идентификатор версии детали.";
        return result;
    }
    if (params.productionProgramId <= 0) {
        result.errorMessage = "Не указан идентификатор программы выпуска.";
        return result;
    }
    if (params.gostVersion.empty()) {
        result.errorMessage = "Не указана версия ГОСТ.";
        return result;
    }

    try {
        return db_.withTransaction<RepoResult>([&](Transaction& tx) -> RepoResult {
            RepoResult r;

            // ---- 2. Проверка существования ссылок ----
            auto vRow = tx.work().exec_params1(
                "SELECT id FROM detail_versions WHERE id = $1",
                params.detailVersionId);
            if (vRow.empty()) {
                r.errorMessage = "Версия детали не найдена.";
                return r;
            }

            auto pRow = tx.work().exec_params1(
                "SELECT id FROM production_programs WHERE id = $1",
                params.productionProgramId);
            if (pRow.empty()) {
                r.errorMessage = "Программа выпуска не найдена.";
                return r;
            }

            // ---- 3. INSERT tech_processes ----
            auto inserted = tx.work().exec_params(
                "INSERT INTO tech_processes "
                "(detail_version_id, production_program_id, gost_version, "
                " route_card, operational_cards, tech_process_card, "
                " sketch_cards, control_card, operations, created_by) "
                "VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9::jsonb, $10) "
                "RETURNING id",
                params.detailVersionId,
                params.productionProgramId,
                clampString(params.gostVersion, 32),
                optString(params.routeCard),
                optString(params.operationalCards),
                optString(params.techProcessCard),
                optString(params.sketchCards),
                optString(params.controlCard),
                optString(params.operationsJson),
                optId(params.createdBy));

            const std::int64_t techProcessId =
                inserted[0]["id"].as<std::int64_t>();

            // ---- 4. INSERT tech_operations (в той же транзакции) ----
            for (const auto& op : params.operations) {
                // Код операции должен соответствовать ^[0-9]{3}$.
                const std::string code =
                    isValidOperationCode(op.code) ? op.code : "000";

                tx.work().exec_params(
                    "INSERT INTO tech_operations "
                    "(tech_process_id, sequence_number, code, name, "
                    " equipment, tooling, transitions, dimensions) "
                    "VALUES ($1, $2, $3, $4, $5, $6, $7::jsonb, $8::jsonb)",
                    techProcessId,
                    op.number,
                    code,
                    clampString(op.name, 256),
                    optString(clampString(op.equipment, 256)),
                    optString(op.tooling),
                    toJsonStringArray(op.transitions),
                    toJsonStringArray(op.dimensions));
            }

            r.success = true;
            r.id      = techProcessId;
            return r;
        });

    } catch (const pqxx::unique_violation&) {
        result.errorMessage =
            "Нарушение уникальности операций ТП "
            "(проверьте sequence_number).";
    } catch (const pqxx::sql_error& e) {
        result.errorMessage = std::string("SQL error [") + e.sqlstate() +
                              "]: " + e.what();
    } catch (const std::exception& e) {
        result.errorMessage = e.what();
    }
    return result;
}

std::optional<TechProcessRecord>
TechProcessRepo::findById(std::int64_t techProcessId) const {
    if (techProcessId <= 0) return std::nullopt;

    try {
        return db_.withTransaction<std::optional<TechProcessRecord>>(
            [&](Transaction& tx) -> std::optional<TechProcessRecord> {
                auto r = tx.work().exec_params(
                    "SELECT id, detail_version_id, production_program_id, "
                    "       gost_version, route_card, operational_cards, "
                    "       tech_process_card, sketch_cards, control_card, "
                    "       operations, "
                    "       to_char(created_at, 'YYYY-MM-DD\"T\"HH24:MI:SS') AS created_at, "
                    "       to_char(updated_at, 'YYYY-MM-DD\"T\"HH24:MI:SS') AS updated_at "
                    "FROM tech_processes WHERE id = $1",
                    techProcessId);
                if (r.empty()) return std::nullopt;
                return rowToTechProcess(r[0]);
            });
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::vector<TechProcessRecord>
TechProcessRepo::listByVersion(std::int64_t detailVersionId) const {
    if (detailVersionId <= 0) return {};

    try {
        return db_.withTransaction<std::vector<TechProcessRecord>>(
            [&](Transaction& tx) -> std::vector<TechProcessRecord> {
                auto r = tx.work().exec_params(
                    "SELECT id, detail_version_id, production_program_id, "
                    "       gost_version, route_card, operational_cards, "
                    "       tech_process_card, sketch_cards, control_card, "
                    "       operations, "
                    "       to_char(created_at, 'YYYY-MM-DD\"T\"HH24:MI:SS') AS created_at, "
                    "       to_char(updated_at, 'YYYY-MM-DD\"T\"HH24:MI:SS') AS updated_at "
                    "FROM tech_processes WHERE detail_version_id = $1 "
                    "ORDER BY created_at DESC, id DESC",
                    detailVersionId);

                std::vector<TechProcessRecord> out;
                out.reserve(r.size());
                for (const auto& row : r) out.push_back(rowToTechProcess(row));
                return out;
            });
    } catch (const std::exception&) {
        return {};
    }
}

std::optional<TechProcessRecord>
TechProcessRepo::latestForVersion(std::int64_t detailVersionId) const {
    if (detailVersionId <= 0) return std::nullopt;

    try {
        return db_.withTransaction<std::optional<TechProcessRecord>>(
            [&](Transaction& tx) -> std::optional<TechProcessRecord> {
                auto r = tx.work().exec_params(
                    "SELECT id, detail_version_id, production_program_id, "
                    "       gost_version, route_card, operational_cards, "
                    "       tech_process_card, sketch_cards, control_card, "
                    "       operations, "
                    "       to_char(created_at, 'YYYY-MM-DD\"T\"HH24:MI:SS') AS created_at, "
                    "       to_char(updated_at, 'YYYY-MM-DD\"T\"HH24:MI:SS') AS updated_at "
                    "FROM tech_processes WHERE detail_version_id = $1 "
                    "ORDER BY created_at DESC, id DESC LIMIT 1",
                    detailVersionId);
                if (r.empty()) return std::nullopt;
                return rowToTechProcess(r[0]);
            });
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

bool TechProcessRepo::remove(std::int64_t techProcessId) {
    if (techProcessId <= 0) return false;

    try {
        return db_.withTransaction<bool>([&](Transaction& tx) -> bool {
            // tech_operations удаляются каскадно (ON DELETE CASCADE).
            auto r = tx.work().exec_params(
                "DELETE FROM tech_processes WHERE id = $1",
                techProcessId);
            return r.affected_rows() > 0;
        });
    } catch (const std::exception&) {
        return false;
    }
}

// =====================================================================
// Операции ТП
// =====================================================================

std::vector<TechOperationRecord>
TechProcessRepo::listOperations(std::int64_t techProcessId) const {
    if (techProcessId <= 0) return {};

    try {
        return db_.withTransaction<std::vector<TechOperationRecord>>(
            [&](Transaction& tx) -> std::vector<TechOperationRecord> {
                auto r = tx.work().exec_params(
                    "SELECT id, tech_process_id, sequence_number, code, name, "
                    "       equipment, tooling, transitions, dimensions "
                    "FROM tech_operations WHERE tech_process_id = $1 "
                    "ORDER BY sequence_number ASC",
                    techProcessId);

                std::vector<TechOperationRecord> out;
                out.reserve(r.size());
                for (const auto& row : r) out.push_back(rowToOperation(row));
                return out;
            });
    } catch (const std::exception&) {
        return {};
    }
}

// =====================================================================
// УП
// =====================================================================

RepoResult
TechProcessRepo::createCncProgram(const NewCncProgramParams& params) {
    RepoResult result;

    // ---- 1. Валидация ----
    if (params.detailVersionId <= 0) {
        result.errorMessage = "Не указан идентификатор версии детали.";
        return result;
    }
    if (params.programText.empty()) {
        result.errorMessage = "Текст УП пуст.";
        return result;
    }
    if (!isKnownController(params.controllerCode)) {
        result.errorMessage = "Неизвестный код стойки ЧПУ: " +
                              params.controllerCode;
        return result;
    }
    if (params.checksumSha256.has_value() &&
        params.checksumSha256->size() != 64) {
        result.errorMessage = "Некорректная контрольная сумма SHA-256.";
        return result;
    }

    try {
        return db_.withTransaction<RepoResult>([&](Transaction& tx) -> RepoResult {
            RepoResult r;

            // ---- 2. Проверка существования версии детали ----
            auto vRow = tx.work().exec_params1(
                "SELECT id FROM detail_versions WHERE id = $1",
                params.detailVersionId);
            if (vRow.empty()) {
                r.errorMessage = "Версия детали не найдена.";
                return r;
            }

            // ---- 3. Поиск id стойки в controllers ----
            auto cRow = tx.work().exec_params1(
                "SELECT id FROM controllers WHERE code = $1 AND is_active",
                params.controllerCode);
            if (cRow.empty()) {
                r.errorMessage = "Стойка ЧПУ не найдена или неактивна.";
                return r;
            }
            const int controllerId = cRow[0].as<int>();

            // ---- 4. INSERT cnc_programs ----
            auto inserted = tx.work().exec_params(
                "INSERT INTO cnc_programs "
                "(detail_version_id, controller_id, program_number, "
                " program_name, program_text, estimated_time_min, "
                " checksum_sha256, operations, generated_by) "
                "VALUES ($1, $2, $3, $4, $5, $6, $7, $8::jsonb, $9) "
                "RETURNING id",
                params.detailVersionId,
                controllerId,
                optString(clampString(params.programNumber, 16)),
                optString(clampString(params.programName, 128)),
                params.programText,
                params.estimatedTimeMin.has_value()
                    ? optPositive(*params.estimatedTimeMin)
                    : std::optional<double>{},
                params.checksumSha256.has_value()
                    ? std::optional<std::string>{ *params.checksumSha256 }
                    : std::optional<std::string>{},
                optString(params.operationsJson),
                optId(params.generatedBy));

            r.success = true;
            r.id      = inserted[0]["id"].as<std::int64_t>();
            return r;
        });

    } catch (const pqxx::sql_error& e) {
        result.errorMessage = std::string("SQL error [") + e.sqlstate() +
                              "]: " + e.what();
    } catch (const std::exception& e) {
        result.errorMessage = e.what();
    }
    return result;
}

std::optional<CncProgramRecord>
TechProcessRepo::findCncById(std::int64_t cncProgramId) const {
    if (cncProgramId <= 0) return std::nullopt;

    try {
        return db_.withTransaction<std::optional<CncProgramRecord>>(
            [&](Transaction& tx) -> std::optional<CncProgramRecord> {
                auto r = tx.work().exec_params(
                    "SELECT cp.id, cp.detail_version_id, "
                    "       c.code AS controller_code, "
                    "       cp.program_number, cp.program_name, "
                    "       cp.program_text, cp.estimated_time_min, "
                    "       cp.checksum_sha256, cp.operations, "
                    "       to_char(cp.generated_at, "
                    "               'YYYY-MM-DD\"T\"HH24:MI:SS') AS generated_at "
                    "FROM cnc_programs cp "
                    "JOIN controllers c ON c.id = cp.controller_id "
                    "WHERE cp.id = $1",
                    cncProgramId);
                if (r.empty()) return std::nullopt;
                return rowToCnc(r[0]);
            });
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::vector<CncProgramRecord>
TechProcessRepo::listCncByVersion(std::int64_t detailVersionId) const {
    if (detailVersionId <= 0) return {};

    try {
        return db_.withTransaction<std::vector<CncProgramRecord>>(
            [&](Transaction& tx) -> std::vector<CncProgramRecord> {
                auto r = tx.work().exec_params(
                    "SELECT cp.id, cp.detail_version_id, "
                    "       c.code AS controller_code, "
                    "       cp.program_number, cp.program_name, "
                    "       cp.program_text, cp.estimated_time_min, "
                    "       cp.checksum_sha256, cp.operations, "
                    "       to_char(cp.generated_at, "
                    "               'YYYY-MM-DD\"T\"HH24:MI:SS') AS generated_at "
                    "FROM cnc_programs cp "
                    "JOIN controllers c ON c.id = cp.controller_id "
                    "WHERE cp.detail_version_id = $1 "
                    "ORDER BY cp.generated_at DESC, cp.id DESC",
                    detailVersionId);

                std::vector<CncProgramRecord> out;
                out.reserve(r.size());
                for (const auto& row : r) out.push_back(rowToCnc(row));
                return out;
            });
    } catch (const std::exception&) {
        return {};
    }
}

std::optional<CncProgramRecord>
TechProcessRepo::latestCncForVersion(std::int64_t detailVersionId,
                                     const std::string& controllerCode) const {
    if (detailVersionId <= 0) return std::nullopt;

    // Если controllerCode задан — фильтруем по нему; иначе — любая.
    try {
        return db_.withTransaction<std::optional<CncProgramRecord>>(
            [&](Transaction& tx) -> std::optional<CncProgramRecord> {
                pqxx::result r;

                if (controllerCode.empty()) {
                    r = tx.work().exec_params(
                        "SELECT cp.id, cp.detail_version_id, "
                        "       c.code AS controller_code, "
                        "       cp.program_number, cp.program_name, "
                        "       cp.program_text, cp.estimated_time_min, "
                        "       cp.checksum_sha256, cp.operations, "
                        "       to_char(cp.generated_at, "
                        "               'YYYY-MM-DD\"T\"HH24:MI:SS') AS generated_at "
                        "FROM cnc_programs cp "
                        "JOIN controllers c ON c.id = cp.controller_id "
                        "WHERE cp.detail_version_id = $1 "
                        "ORDER BY cp.generated_at DESC, cp.id DESC LIMIT 1",
                        detailVersionId);
                } else {
                    r = tx.work().exec_params(
                        "SELECT cp.id, cp.detail_version_id, "
                        "       c.code AS controller_code, "
                        "       cp.program_number, cp.program_name, "
                        "       cp.program_text, cp.estimated_time_min, "
                        "       cp.checksum_sha256, cp.operations, "
                        "       to_char(cp.generated_at, "
                        "               'YYYY-MM-DD\"T\"HH24:MI:SS') AS generated_at "
                        "FROM cnc_programs cp "
                        "JOIN controllers c ON c.id = cp.controller_id "
                        "WHERE cp.detail_version_id = $1 AND c.code = $2 "
                        "ORDER BY cp.generated_at DESC, cp.id DESC LIMIT 1",
                        detailVersionId, controllerCode);
                }

                if (r.empty()) return std::nullopt;
                return rowToCnc(r[0]);
            });
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

bool TechProcessRepo::removeCncProgram(std::int64_t cncProgramId) {
    if (cncProgramId <= 0) return false;

    try {
        return db_.withTransaction<bool>([&](Transaction& tx) -> bool {
            auto r = tx.work().exec_params(
                "DELETE FROM cnc_programs WHERE id = $1",
                cncProgramId);
            return r.affected_rows() > 0;
        });
    } catch (const std::exception&) {
        return false;
    }
}

std::optional<std::string>
TechProcessRepo::cncProgramText(std::int64_t cncProgramId) const {
    if (cncProgramId <= 0) return std::nullopt;

    try {
        return db_.withTransaction<std::optional<std::string>>(
            [&](Transaction& tx) -> std::optional<std::string> {
                auto r = tx.work().exec_params(
                    "SELECT program_text FROM cnc_programs WHERE id = $1",
                    cncProgramId);
                if (r.empty() || r[0][0].is_null()) return std::nullopt;
                return r[0][0].as<std::string>();
            });
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

} // namespace tp3d::db