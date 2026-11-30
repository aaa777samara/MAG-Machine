// src/api/grpc_service.cpp
// Реализация gRPC-сервера для внутренних модулей TP3D.
// Контролируемые аспекты качества: интеграция, безопасность, документация.
//
// Все вызовы делегируются репозиториям и Validator — та же логика,
// что и в REST, что исключает расхождение поведения между каналами.
//
// Реализует четыре сервиса (см. src/api/proto/tp3d.proto):
//   - DetailService        — детали, версии, носители.
//   - TechProcessService   — ТП, операции, УП.
//   - ValidationService    — валидация файлов и G-кода.
//   - HealthService        — проверка состояния.

#include "grpc_service.h"

#include <grpcpp/grpcpp.h>
#include <grpcpp/ext/proto_server_reflection_plugin.h>
#include <grpcpp/health_check_service_interface.h>
#include <grpcpp/server_builder.h>

#include <cstring>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "../core/validation/validator.h"
#include "proto/tp3d.grpc.pb.h"

namespace tp3d::api {

namespace v1 = ::tp3d::api::v1;

using db::CncProgramRecord;
using db::Detail;
using db::DetailVersion;
using db::MediaFile;
using db::NewCncProgramParams;
using db::NewDetailParams;
using db::NewMediaFileParams;
using db::NewTechProcessParams;
using db::NewVersionParams;
using db::RepoResult;
using db::TechOperationRecord;
using db::TechProcessRecord;

using validation::Issue;
using validation::Severity;
using validation::ValidationReport;
using validation::Validator;

// =====================================================================
// Внутренние утилиты
// =====================================================================

namespace {

// ---------------------------------------------------------------------
// Заполнение proto-сообщений
// ---------------------------------------------------------------------

void fillDetail(v1::Detail* out, const Detail& d) {
    out->set_id(d.id);
    out->set_designation(d.designation);
    out->set_name(d.name);
    out->set_material_grade(d.materialGrade);
    out->set_workpiece_type(d.workpieceType);
    out->set_detail_class_code(d.detailClassCode);
    out->set_notes(d.notes);
    out->set_created_at(d.createdAt);
    out->set_updated_at(d.updatedAt);
}

void fillVersion(v1::DetailVersion* out, const DetailVersion& v) {
    out->set_id(v.id);
    out->set_detail_id(v.detailId);
    out->set_version_number(v.versionNumber);
    out->set_media_file_id(v.mediaFileId);
    out->set_build_method(v.buildMethod);
    out->set_is_valid(v.isValid);
    out->set_healed(v.healed);
    if (v.volumeMm3) out->set_volume_mm3(*v.volumeMm3);
    if (v.areaMm2)   out->set_area_mm2(*v.areaMm2);
    out->set_warnings_json(v.warningsJson);
    out->set_created_at(v.createdAt);
}

void fillMedia(v1::MediaFile* out, const MediaFile& m) {
    out->set_id(m.id);
    out->set_file_name(m.fileName);
    out->set_file_path(m.filePath);
    out->set_file_size(m.fileSize);
    out->set_sha256(m.sha256);
    out->set_media_type_code(m.mediaTypeCode);
    out->set_uploaded_at(m.uploadedAt);
}

void fillOperation(v1::TechOperation* out, const TechOperationRecord& o) {
    out->set_sequence_number(o.sequenceNumber);
    out->set_code(o.code);
    out->set_name(o.name);
    out->set_equipment(o.equipment);
    out->set_tooling(o.tooling);
    out->set_transitions_json(o.transitionsJson);
    out->set_dimensions_json(o.dimensionsJson);
}

void fillTechProcess(v1::TechProcess* out,
                     const TechProcessRecord& t,
                     bool withOperations) {
    out->set_id(t.id);
    out->set_detail_version_id(t.detailVersionId);
    out->set_production_program_id(t.productionProgramId);
    out->set_gost_version(t.gostVersion);
    out->set_route_card(t.routeCard);
    out->set_operational_cards(t.operationalCards);
    out->set_tech_process_card(t.techProcessCard);
    out->set_sketch_cards(t.sketchCards);
    out->set_control_card(t.controlCard);
    out->set_created_at(t.createdAt);
    out->set_updated_at(t.updatedAt);

    if (withOperations) {
        for (const auto& o : t.operations) {
            fillOperation(out->add_operations(), o);
        }
    }
}

void fillCnc(v1::CncProgram* out,
             const CncProgramRecord& c,
             bool withText) {
    out->set_id(c.id);
    out->set_detail_version_id(c.detailVersionId);
    out->set_controller_code(c.controllerCode);
    out->set_program_number(c.programNumber);
    out->set_program_name(c.programName);
    if (withText) out->set_program_text(c.programText);
    if (c.estimatedTimeMin) out->set_estimated_time_min(*c.estimatedTimeMin);
    if (c.checksumSha256)   out->set_checksum_sha256(*c.checksumSha256);
    out->set_operations_json(c.operationsJson);
    out->set_generated_at(c.generatedAt);
}

void fillReport(v1::ValidationReport* out, const ValidationReport& r) {
    out->set_valid(r.valid);
    for (const auto& i : r.issues) {
        auto* issue = out->add_issues();
        switch (i.severity) {
        case Severity::Error:   issue->set_severity("error");   break;
        case Severity::Warning: issue->set_severity("warning"); break;
        case Severity::Info:    issue->set_severity("info");    break;
        }
        issue->set_code(i.code);
        issue->set_message(i.message);
        issue->set_field(i.field);
    }
}

// ---------------------------------------------------------------------
// Ошибки
// ---------------------------------------------------------------------

void setError(v1::Error* err,
              int code,
              const std::string& message,
              const std::string& details = {}) {
    if (!err) return;
    err->set_code(code);
    err->set_message(message);
    if (!details.empty()) err->set_details(details);
}

} // namespace

// =====================================================================
// DetailServiceImpl
// =====================================================================

class DetailServiceImpl final : public v1::DetailService::Service {
public:
    explicit DetailServiceImpl(db::DetailRepo& repo) : repo_(repo) {}

    // ---- Get ----
    grpc::Status Get(grpc::ServerContext*,
                     const v1::GetDetailRequest* req,
                     v1::GetDetailResponse* resp) override {

        std::optional<Detail> d;

        switch (req->key_case()) {
        case v1::GetDetailRequest::kId:
            d = repo_.findById(req->id());
            break;
        case v1::GetDetailRequest::kDesignation:
            d = repo_.findByDesignation(req->designation());
            break;
        case v1::GetDetailRequest::KEY_NOT_SET:
        default:
            resp->set_ok(false);
            setError(resp->mutable_error(), 400,
                     "Не указан id или designation.");
            return grpc::Status::OK;
        }

        if (!d) {
            resp->set_ok(false);
            setError(resp->mutable_error(), 404, "Деталь не найдена.");
            return grpc::Status::OK;
        }

        resp->set_ok(true);
        fillDetail(resp->mutable_detail(), *d);
        return grpc::Status::OK;
    }

    // ---- List ----
    grpc::Status List(grpc::ServerContext*,
                      const v1::ListDetailsRequest* req,
                      v1::ListDetailsResponse* resp) override {

        int limit  = req->limit()  > 0 ? req->limit()  : 100;
        int offset = req->offset() > 0 ? req->offset() : 0;

        std::vector<Detail> items;
        if (!req->query().empty()) {
            items = repo_.searchByName(req->query(), limit);
        } else {
            items = repo_.list(limit, offset);
        }

        for (const auto& d : items) {
            fillDetail(resp->add_items(), d);
        }
        resp->set_ok(true);
        return grpc::Status::OK;
    }

    // ---- Create ----
    grpc::Status Create(grpc::ServerContext*,
                        const v1::CreateDetailRequest* req,
                        v1::CreateDetailResponse* resp) override {

        NewDetailParams p;
        p.designation     = req->designation();
        p.name            = req->name();
        p.materialGrade   = req->material_grade();
        p.workpieceType   = req->workpiece_type();
        p.detailClassCode = req->detail_class_code().empty()
                                ? "unknown"
                                : req->detail_class_code();
        p.notes           = req->notes();
        p.createdBy       = req->created_by();

        if (p.designation.empty() || p.name.empty()) {
            resp->set_ok(false);
            setError(resp->mutable_error(), 400,
                     "Поля designation и name обязательны.");
            return grpc::Status::OK;
        }

        const RepoResult r = repo_.create(p);
        if (!r.success) {
            resp->set_ok(false);
            setError(resp->mutable_error(), 400, r.errorMessage);
            return grpc::Status::OK;
        }

        resp->set_ok(true);
        resp->set_id(r.id);
        return grpc::Status::OK;
    }

    // ---- ListVersions ----
    grpc::Status ListVersions(grpc::ServerContext*,
                              const v1::ListVersionsRequest* req,
                              v1::ListVersionsResponse* resp) override {

        const auto items = repo_.listVersions(req->detail_id());
        for (const auto& v : items) {
            fillVersion(resp->add_items(), v);
        }
        resp->set_ok(true);
        return grpc::Status::OK;
    }

    // ---- CreateVersion ----
    grpc::Status CreateVersion(grpc::ServerContext*,
                               const v1::CreateVersionRequest* req,
                               v1::CreateVersionResponse* resp) override {

        NewVersionParams p;
        p.detailId    = req->detail_id();
        p.mediaFileId = req->media_file_id();
        p.buildMethod = req->build_method();
        p.isValid     = req->is_valid();
        p.healed      = req->healed();
        if (req->volume_mm3() > 0.0) p.volumeMm3 = req->volume_mm3();
        if (req->area_mm2()   > 0.0) p.areaMm2   = req->area_mm2();
        p.warningsJson = req->warnings_json();
        p.createdBy    = req->created_by();

        if (p.detailId <= 0 || p.mediaFileId <= 0) {
            resp->set_ok(false);
            setError(resp->mutable_error(), 400,
                     "Поля detail_id и media_file_id обязательны.");
            return grpc::Status::OK;
        }

        const RepoResult r = repo_.createVersion(p);
        if (!r.success) {
            resp->set_ok(false);
            setError(resp->mutable_error(), 400, r.errorMessage);
            return grpc::Status::OK;
        }

        resp->set_ok(true);
        resp->set_id(r.id);
        return grpc::Status::OK;
    }

    // ---- RegisterMedia ----
    grpc::Status RegisterMedia(grpc::ServerContext*,
                               const v1::RegisterMediaRequest* req,
                               v1::RegisterMediaResponse* resp) override {

        NewMediaFileParams p;
        p.fileName      = req->file_name();
        p.filePath      = req->file_path();
        p.fileSize      = req->file_size();
        p.sha256        = req->sha256();
        p.mediaTypeCode = req->media_type_code();
        p.uploadedBy    = req->uploaded_by();

        const RepoResult r = repo_.registerMediaFile(p);
        if (!r.success) {
            resp->set_ok(false);
            setError(resp->mutable_error(), 400, r.errorMessage);
            return grpc::Status::OK;
        }

        resp->set_ok(true);
        resp->set_id(r.id);
        return grpc::Status::OK;
    }

private:
    db::DetailRepo& repo_;
};

// =====================================================================
// TechProcessServiceImpl
// =====================================================================

class TechProcessServiceImpl final : public v1::TechProcessService::Service {
public:
    explicit TechProcessServiceImpl(db::TechProcessRepo& repo)
        : repo_(repo) {}

    // ---- Create (ТП) ----
    grpc::Status Create(grpc::ServerContext*,
                        const v1::CreateTechProcessRequest* req,
                        v1::CreateTechProcessResponse* resp) override {

        NewTechProcessParams p;
        p.detailVersionId     = req->detail_version_id();
        p.productionProgramId = req->production_program_id();
        p.gostVersion         = req->gost_version().empty()
                                    ? "3.1404-86"
                                    : req->gost_version();
        p.routeCard           = req->route_card();
        p.operationalCards    = req->operational_cards();
        p.techProcessCard     = req->tech_process_card();
        p.sketchCards         = req->sketch_cards();
        p.controlCard         = req->control_card();
        p.operationsJson      = req->operations_json();
        p.createdBy           = req->created_by();

        // Конвертация proto → tech_process::Operation.
        for (const auto& o : req->operations()) {
            tech_process::Operation op;
            op.number    = o.sequence_number();
            op.code      = o.code();
            op.name      = o.name();
            op.equipment = o.equipment();
            op.tooling   = o.tooling();
            // transitions_json / dimensions_json из proto → строки.
            op.transitions.push_back(o.transitions_json());
            op.dimensions.push_back(o.dimensions_json());
            p.operations.push_back(std::move(op));
        }

        if (p.detailVersionId <= 0 || p.productionProgramId <= 0) {
            resp->set_ok(false);
            setError(resp->mutable_error(), 400,
                     "Поля detail_version_id и production_program_id "
                     "обязательны.");
            return grpc::Status::OK;
        }

        const RepoResult r = repo_.create(p);
        if (!r.success) {
            resp->set_ok(false);
            setError(resp->mutable_error(), 400, r.errorMessage);
            return grpc::Status::OK;
        }

        resp->set_ok(true);
        resp->set_id(r.id);
        return grpc::Status::OK;
    }

    // ---- Get (ТП) ----
    grpc::Status Get(grpc::ServerContext*,
                     const v1::GetTechProcessRequest* req,
                     v1::GetTechProcessResponse* resp) override {

        auto tp = repo_.findById(req->id());
        if (!tp) {
            resp->set_ok(false);
            setError(resp->mutable_error(), 404, "ТП не найден.");
            return grpc::Status::OK;
        }

        tp->operations = repo_.listOperations(req->id());

        resp->set_ok(true);
        fillTechProcess(resp->mutable_item(), *tp, /*withOperations*/ true);
        return grpc::Status::OK;
    }

    // ---- ListByVersion (ТП) ----
    grpc::Status ListByVersion(grpc::ServerContext*,
                               const v1::ListTechProcessesRequest* req,
                               v1::ListTechProcessesResponse* resp) override {

        const auto items = repo_.listByVersion(req->detail_version_id());
        for (const auto& t : items) {
            fillTechProcess(resp->add_items(), t, /*withOperations*/ false);
        }
        resp->set_ok(true);
        return grpc::Status::OK;
    }

    // ---- CreateCnc ----
    grpc::Status CreateCnc(grpc::ServerContext*,
                           const v1::CreateCncProgramRequest* req,
                           v1::CreateCncProgramResponse* resp) override {

        NewCncProgramParams p;
        p.detailVersionId = req->detail_version_id();
        p.controllerCode  = req->controller_code().empty()
                                ? "fanuc"
                                : req->controller_code();
        p.programNumber   = req->program_number();
        p.programName     = req->program_name();
        p.programText     = req->program_text();
        p.operationsJson  = req->operations_json();
        p.generatedBy     = req->generated_by();

        if (req->estimated_time_min() > 0.0) {
            p.estimatedTimeMin = req->estimated_time_min();
        }
        if (!req->checksum_sha256().empty()) {
            p.checksumSha256 = req->checksum_sha256();
        }

        if (p.detailVersionId <= 0 || p.programText.empty()) {
            resp->set_ok(false);
            setError(resp->mutable_error(), 400,
                     "Поля detail_version_id и program_text обязательны.");
            return grpc::Status::OK;
        }

        const RepoResult r = repo_.createCncProgram(p);
        if (!r.success) {
            resp->set_ok(false);
            setError(resp->mutable_error(), 400, r.errorMessage);
            return grpc::Status::OK;
        }

        resp->set_ok(true);
        resp->set_id(r.id);
        return grpc::Status::OK;
    }

    // ---- GetCnc ----
    grpc::Status GetCnc(grpc::ServerContext*,
                        const v1::GetCncProgramRequest* req,
                        v1::GetCncProgramResponse* resp) override {

        const auto c = repo_.findCncById(req->id());
        if (!c) {
            resp->set_ok(false);
            setError(resp->mutable_error(), 404, "УП не найдена.");
            return grpc::Status::OK;
        }

        resp->set_ok(true);
        fillCnc(resp->mutable_item(), *c, /*withText*/ true);
        return grpc::Status::OK;
    }

    // ---- ListCnc ----
    grpc::Status ListCnc(grpc::ServerContext*,
                         const v1::ListCncProgramsRequest* req,
                         v1::ListCncProgramsResponse* resp) override {

        auto items = repo_.listCncByVersion(req->detail_version_id());

        // Фильтр по стойке (если задан).
        if (!req->controller_code().empty()) {
            items.erase(
                std::remove_if(items.begin(), items.end(),
                    [&](const CncProgramRecord& c) {
                        return c.controllerCode != req->controller_code();
                    }),
                items.end());
        }

        for (const auto& c : items) {
            fillCnc(resp->add_items(), c, /*withText*/ false);
        }
        resp->set_ok(true);
        return grpc::Status::OK;
    }

private:
    db::TechProcessRepo& repo_;
};

// =====================================================================
// ValidationServiceImpl
// =====================================================================

class ValidationServiceImpl final : public v1::ValidationService::Service {
public:
    // ---- ValidateFile ----
    grpc::Status ValidateFile(grpc::ServerContext*,
                              const v1::ValidateFileRequest* req,
                              v1::ValidateResponse* resp) override {

        if (req->path().empty()) {
            resp->set_ok(false);
            setError(resp->mutable_error(), 400,
                     "Путь к файлу не указан.");
            return grpc::Status::OK;
        }

        Validator validator;
        const ValidationReport report = validator.validateFile(req->path());

        resp->set_ok(!report.hasErrors());
        fillReport(resp->mutable_report(), report);
        return grpc::Status::OK;
    }

    // ---- ValidateGCode ----
    grpc::Status ValidateGCode(grpc::ServerContext*,
                               const v1::ValidateGcodeRequest* req,
                               v1::ValidateResponse* resp) override {

        Validator validator;
        const ValidationReport report = validator.validateGcode(req->program());

        resp->set_ok(!report.hasErrors());
        fillReport(resp->mutable_report(), report);
        return grpc::Status::OK;
    }
};

// =====================================================================
// HealthServiceImpl
// =====================================================================

class HealthServiceImpl final : public v1::HealthService::Service {
public:
    explicit HealthServiceImpl(db::DbManager& db) : db_(db) {}

    grpc::Status Check(grpc::ServerContext*,
                       const v1::HealthRequest*,
                       v1::HealthResponse* resp) override {

        const db::DbResult ping = db_.ping();
        resp->set_ok(ping.success);
        resp->set_database(ping.success ? "ok" : "unavailable");

        if (const auto v = db_.serverVersion()) {
            resp->set_postgres_version(*v);
        }
        resp->set_app_version("0.1.0");
        return grpc::Status::OK;
    }

private:
    db::DbManager& db_;
};

// =====================================================================
// AuthInterceptor
// =====================================================================

namespace {

// Проверка metadata["authorization"] = "Bearer <token>".
class AuthInterceptor : public grpc::experimental::Interceptor {
public:
    explicit AuthInterceptor(std::string expected)
        : expected_(std::move(expected)) {}

    void Intercept(
        grpc::experimental::InterceptorBatchMethods* methods) override {

        if (methods->QueryInterceptionHookPoint(
                grpc::experimental::InterceptionHookPoints::
                    POST_RECV_INITIAL_METADATA)) {

            const auto* md = methods->GetRecvInitialMetadata();
            if (!md) {
                methods->Proceed();
                return;
            }

            bool authorized = false;
            const auto it = md->find("authorization");
            if (it != md->end()) {
                const std::string& v = it->second;
                constexpr const char* prefix = "Bearer ";
                const std::size_t prefixLen = std::strlen(prefix);

                if (v.size() > prefixLen &&
                    v.compare(0, prefixLen, prefix) == 0) {
                    authorized = (v.substr(prefixLen) == expected_);
                }
            }

            if (!authorized) {
                methods->ModifySendStatus(grpc::Status(
                    grpc::StatusCode::UNAUTHENTICATED,
                    "Недействительный или отсутствующий токен."));
            }
        }

        methods->Proceed();
    }

private:
    std::string expected_;
};

class AuthInterceptorFactory final
    : public grpc::experimental::ServerInterceptorFactoryInterface {
public:
    explicit AuthInterceptorFactory(std::string expected)
        : expected_(std::move(expected)) {}

    grpc::experimental::Interceptor* CreateServerInterceptor(
        grpc::experimental::ServerRpcInfo*) override {
        return new AuthInterceptor(expected_);
    }

private:
    std::string expected_;
};

} // namespace

// =====================================================================
// GrpcService::Impl
// =====================================================================

class GrpcService::Impl {
public:
    std::unique_ptr<DetailServiceImpl>       detail;
    std::unique_ptr<TechProcessServiceImpl>  techProcess;
    std::unique_ptr<ValidationServiceImpl>   validation;
    std::unique_ptr<HealthServiceImpl>       health;

    std::unique_ptr<grpc::Server>            server;

    // Ссылки на модули, которые нужны сервисам.
    db::DbManager&       db;
    db::DetailRepo&      detailRepo;
    db::TechProcessRepo& techProcessRepo;
    GrpcServerConfig     config;

    Impl(db::DbManager&       db_,
         db::DetailRepo&      dr,
         db::TechProcessRepo& tpr,
         GrpcServerConfig     cfg)
        : db(db_), detailRepo(dr), techProcessRepo(tpr),
          config(std::move(cfg)) {}
};

// =====================================================================
// Конструктор / деструктор
// =====================================================================

GrpcService::GrpcService(db::DbManager&       db,
                         db::DetailRepo&      detailRepo,
                         db::TechProcessRepo& techProcessRepo,
                         GrpcServerConfig     config)
    : d_(std::make_unique<Impl>(db, detailRepo, techProcessRepo,
                                std::move(config))),
      db_(db),
      detailRepo_(detailRepo),
      techProcessRepo_(techProcessRepo),
      config_(d_->config) {}

GrpcService::~GrpcService() {
    stop();
}

// =====================================================================
// Жизненный цикл
// =====================================================================

bool GrpcService::start() {
    if (running_.load()) return true;

    try {
        grpc::ServerBuilder builder;

        // ---- 1. Лимиты сообщений ----
        builder.SetMaxReceiveMessageSize(config_.maxReceiveMessageBytes);
        builder.SetMaxSendMessageSize(config_.maxSendMessageBytes);

        // ---- 2. Keepalive ----
        builder.AddChannelArgument(GRPC_ARG_KEEPALIVE_TIME_MS,
                                   config_.keepaliveTimeMs);
        builder.AddChannelArgument(GRPC_ARG_KEEPALIVE_TIMEOUT_MS,
                                   config_.keepaliveTimeoutMs);

        // ---- 3. Адрес (insecure; TLS — на уровне sidecar) ----
        builder.AddListeningPort(config_.bindAddress,
                                 grpc::InsecureServerCredentials());

        // ---- 4. Health-check (стандартный grpc.health.v1.Health) ----
        grpc::EnableDefaultHealthCheckService(true);

        // ---- 5. Reflection ----
        if (config_.enableReflection) {
            grpc::reflection::InitProtoReflectionServerBuilderPlugin();
        }

        // ---- 6. Создание сервисов ----
        d_->detail      = std::make_unique<DetailServiceImpl>(detailRepo_);
        d_->techProcess = std::make_unique<TechProcessServiceImpl>(
                              techProcessRepo_);
        d_->validation  = std::make_unique<ValidationServiceImpl>();
        d_->health      = std::make_unique<HealthServiceImpl>(db_);

        builder.RegisterService(d_->detail.get());
        builder.RegisterService(d_->techProcess.get());
        builder.RegisterService(d_->validation.get());
        builder.RegisterService(d_->health.get());

        // ---- 7. AuthInterceptor ----
        if (!config_.authToken.empty()) {
            std::vector<std::unique_ptr<
                grpc::experimental::ServerInterceptorFactoryInterface>>
                factories;

            factories.push_back(
                std::make_unique<AuthInterceptorFactory>(config_.authToken));

            builder.experimental().SetInterceptorCreators(
                std::move(factories));

            std::fprintf(stderr,
                         "[gRPC] Аутентификация включена (Bearer).\n");
        } else {
            std::fprintf(stderr,
                         "[gRPC] Аутентификация отключена "
                         "(authToken пуст).\n");
        }

        // ---- 8. Запуск ----
        d_->server = builder.BuildAndStart();
        if (!d_->server) {
            std::fprintf(stderr,
                         "[gRPC] Не удалось запустить сервер на %s\n",
                         config_.bindAddress.c_str());
            running_.store(false);
            return false;
        }

        running_.store(true);
        std::fprintf(stderr,
                     "[gRPC] Запущен: %s (reflection=%s)\n",
                     config_.bindAddress.c_str(),
                     config_.enableReflection ? "on" : "off");
        return true;

    } catch (const std::exception& e) {
        std::fprintf(stderr, "[gRPC] Ошибка запуска: %s\n", e.what());
        running_.store(false);
        return false;
    }
}

void GrpcService::stop() noexcept {
    if (d_ && d_->server) {
        try {
            d_->server->Shutdown();
        } catch (...) {
            // Shutdown не должен бросать; страхуемся от неожиданностей.
        }
        d_->server.reset();
    }
    running_.store(false);
}

std::string GrpcService::bindAddress() const {
    return config_.bindAddress;
}

} // namespace tp3d::api