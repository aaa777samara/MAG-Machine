-- =====================================================================
-- 001_init.sql
-- Начальная схема БД TP3D.
-- СУБД: PostgreSQL 14+. Кодировка: UTF-8.
-- Контролируемые аспекты качества: нормализация (3НФ), индексы,
-- версионность, аудит, безопасность.
--
-- ВАЖНО: файл НЕ содержит BEGIN/COMMIT.
-- DbManager::applyMigration() оборачивает SQL в pqxx::work —
-- транзакция открывается и коммитится автоматически. Явный
-- COMMIT внутри привёл бы к ошибке "no transaction in progress".
--
-- Идемпотентность: повторное применение не даёт ошибок
-- (IF NOT EXISTS, ON CONFLICT DO NOTHING, DO-блоки для ролей).
-- =====================================================================


-- =====================================================================
-- 1. Расширения
-- =====================================================================

-- pgcrypto: gen_random_uuid(), crypt() для хеширования паролей.
CREATE EXTENSION IF NOT EXISTS "pgcrypto";

-- citext: регистронезависимые строки для login/email.
CREATE EXTENSION IF NOT EXISTS "citext";

-- Схема по умолчанию — public.
SET search_path = public;


-- =====================================================================
-- 2. Справочники
-- =====================================================================

-- ---------------------------------------------------------------------
-- roles — роли пользователей.
-- ---------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS roles (
    id          SERIAL PRIMARY KEY,
    code        VARCHAR(32)  NOT NULL UNIQUE,
    name        VARCHAR(128) NOT NULL,
    description TEXT,
    created_at  TIMESTAMPTZ  NOT NULL DEFAULT NOW()
);

COMMENT ON TABLE  roles             IS 'Справочник ролей пользователей.';
COMMENT ON COLUMN roles.code        IS 'Машинный код: admin, technologist, constructor, operator.';
COMMENT ON COLUMN roles.description IS 'Описание зоны ответственности роли.';

-- ---------------------------------------------------------------------
-- media_types — типы носителей (2D-чертежи и 3D-модели).
-- ---------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS media_types (
    id          SERIAL PRIMARY KEY,
    code        VARCHAR(32)  NOT NULL UNIQUE,
    name        VARCHAR(128) NOT NULL,
    is_2d       BOOLEAN      NOT NULL,
    mime_type   VARCHAR(128),
    created_at  TIMESTAMPTZ  NOT NULL DEFAULT NOW()
);

COMMENT ON TABLE  media_types      IS 'Справочник типов носителей.';
COMMENT ON COLUMN media_types.is_2d IS 'TRUE — требуется формирование 3D из 2D.';

-- ---------------------------------------------------------------------
-- production_types — типы производств по ГОСТ 3.1108-74.
-- ---------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS production_types (
    id          SERIAL PRIMARY KEY,
    code        VARCHAR(32)  NOT NULL UNIQUE,
    name        VARCHAR(128) NOT NULL,
    description TEXT
);

COMMENT ON TABLE production_types IS 'Типы производств по ГОСТ 3.1108-74.';

-- ---------------------------------------------------------------------
-- detail_classes — классы деталей.
-- ---------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS detail_classes (
    id          SERIAL PRIMARY KEY,
    code        VARCHAR(32)  NOT NULL UNIQUE,
    name        VARCHAR(128) NOT NULL
);

COMMENT ON TABLE detail_classes IS 'Классы деталей: shaft, flange, bushing, body, plate, unknown.';

-- ---------------------------------------------------------------------
-- controllers — стойки ЧПУ.
-- ---------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS controllers (
    id          SERIAL PRIMARY KEY,
    code        VARCHAR(32)  NOT NULL UNIQUE,
    name        VARCHAR(128) NOT NULL,
    dialect     VARCHAR(32),
    is_active   BOOLEAN      NOT NULL DEFAULT TRUE
);

COMMENT ON TABLE  controllers          IS 'Стойки ЧПУ и их диалекты G-кода.';
COMMENT ON COLUMN controllers.dialect  IS 'iso / sinumerik / klartext.';
COMMENT ON COLUMN controllers.is_active IS 'FALSE — стойка выведена из эксплуатации.';


-- =====================================================================
-- 3. Пользователи и роли
-- =====================================================================

CREATE TABLE IF NOT EXISTS users (
    id              BIGSERIAL PRIMARY KEY,
    login           CITEXT       NOT NULL UNIQUE,
    full_name       VARCHAR(256) NOT NULL,
    email           CITEXT,
    password_hash   TEXT,
    ldap_dn         TEXT,
    role_id         INTEGER      NOT NULL REFERENCES roles(id),
    is_active       BOOLEAN      NOT NULL DEFAULT TRUE,
    last_login_at   TIMESTAMPTZ,
    created_at      TIMESTAMPTZ  NOT NULL DEFAULT NOW(),
    updated_at      TIMESTAMPTZ  NOT NULL DEFAULT NOW(),

    CONSTRAINT users_login_format
        CHECK (login ~ '^[A-Za-z0-9_.\-]{3,64}$'),
    CONSTRAINT users_auth_method
        CHECK (password_hash IS NOT NULL OR ldap_dn IS NOT NULL)
);

COMMENT ON TABLE  users               IS 'Пользователи комплекса. Локальная и LDAP/AD аутентификация.';
COMMENT ON COLUMN users.password_hash IS 'NULL, если используется LDAP/AD.';
COMMENT ON COLUMN users.ldap_dn       IS 'DN в LDAP/AD.';


-- =====================================================================
-- 4. Носители
-- =====================================================================

CREATE TABLE IF NOT EXISTS media_files (
    id              BIGSERIAL PRIMARY KEY,
    media_type_id   INTEGER      NOT NULL REFERENCES media_types(id),
    file_name       VARCHAR(256) NOT NULL,
    file_path       TEXT         NOT NULL,
    file_size       BIGINT       NOT NULL,
    sha256          CHAR(64)     NOT NULL,
    is_uploaded     BOOLEAN      NOT NULL DEFAULT TRUE,
    uploaded_by     BIGINT REFERENCES users(id),
    uploaded_at     TIMESTAMPTZ  NOT NULL DEFAULT NOW(),

    CONSTRAINT media_files_size_positive CHECK (file_size > 0),
    CONSTRAINT media_files_sha256_format CHECK (sha256 ~ '^[0-9a-f]{64}$')
);

COMMENT ON TABLE  media_files           IS 'Файлы-носители: 2D-чертежи и 3D-модели.';
COMMENT ON COLUMN media_files.file_path IS 'Абсолютный путь или ключ в объектном хранилище.';
COMMENT ON COLUMN media_files.sha256    IS 'SHA-256 для проверки целостности и дедупликации.';


-- =====================================================================
-- 5. Детали и версии
-- =====================================================================

CREATE TABLE IF NOT EXISTS details (
    id                  BIGSERIAL PRIMARY KEY,
    designation         VARCHAR(128) NOT NULL,
    name                VARCHAR(256) NOT NULL,
    material_grade      VARCHAR(128),
    workpiece_type      VARCHAR(64),
    detail_class_id     INTEGER REFERENCES detail_classes(id),
    notes               TEXT,
    created_by          BIGINT REFERENCES users(id),
    created_at          TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    updated_at          TIMESTAMPTZ NOT NULL DEFAULT NOW(),

    CONSTRAINT details_designation_format
        CHECK (designation ~ '^[A-Za-zА-Яа-я0-9.\- ]{3,128}$')
);

COMMENT ON TABLE  details             IS 'Детали, для которых формируются ТП и УП.';
COMMENT ON COLUMN details.designation IS 'Обозначение по ЕСКД, уникально.';

CREATE TABLE IF NOT EXISTS detail_versions (
    id                  BIGSERIAL PRIMARY KEY,
    detail_id           BIGINT      NOT NULL REFERENCES details(id) ON DELETE CASCADE,
    version_number      INTEGER     NOT NULL,
    media_file_id       BIGINT      NOT NULL REFERENCES media_files(id),
    geometry_bbox       JSONB,
    geometry_volume     NUMERIC(24,6),
    geometry_area       NUMERIC(24,6),
    is_valid            BOOLEAN     NOT NULL DEFAULT FALSE,
    healed              BOOLEAN     NOT NULL DEFAULT FALSE,
    build_method        VARCHAR(32),
    warnings            JSONB,
    created_by          BIGINT REFERENCES users(id),
    created_at          TIMESTAMPTZ NOT NULL DEFAULT NOW(),

    CONSTRAINT detail_versions_version_positive CHECK (version_number > 0),
    CONSTRAINT detail_versions_unique UNIQUE (detail_id, version_number)
);

COMMENT ON TABLE  detail_versions                 IS 'Версии детали. Привязаны к носителю.';
COMMENT ON COLUMN detail_versions.geometry_bbox   IS 'JSONB: {xMin,yMin,zMin,xMax,yMax,zMax}.';
COMMENT ON COLUMN detail_versions.geometry_volume IS 'Объём, мм³.';
COMMENT ON COLUMN detail_versions.geometry_area   IS 'Площадь поверхности, мм².';
COMMENT ON COLUMN detail_versions.build_method    IS 'extrude / revolve / imported.';
COMMENT ON COLUMN detail_versions.warnings        IS 'JSONB-массив предупреждений.';


-- =====================================================================
-- 6. Программы выпуска
-- =====================================================================

CREATE TABLE IF NOT EXISTS production_programs (
    id                  BIGSERIAL PRIMARY KEY,
    detail_id           BIGINT       NOT NULL REFERENCES details(id),
    order_number        VARCHAR(64),
    annual_volume       INTEGER      NOT NULL,
    batch_size          INTEGER      NOT NULL,
    batch_ratio         NUMERIC(8,6),
    production_type_id  INTEGER      NOT NULL REFERENCES production_types(id),
    created_by          BIGINT REFERENCES users(id),
    created_at          TIMESTAMPTZ  NOT NULL DEFAULT NOW(),

    CONSTRAINT production_programs_annual_positive CHECK (annual_volume > 0),
    CONSTRAINT production_programs_batch_positive  CHECK (batch_size > 0),
    CONSTRAINT production_programs_batch_le_annual CHECK (batch_size <= annual_volume)
);

COMMENT ON TABLE production_programs IS 'Программы выпуска деталей.';


-- =====================================================================
-- 7. ТП и операции
-- =====================================================================

CREATE TABLE IF NOT EXISTS tech_processes (
    id                      BIGSERIAL PRIMARY KEY,
    detail_version_id       BIGINT      NOT NULL REFERENCES detail_versions(id) ON DELETE CASCADE,
    production_program_id   BIGINT      NOT NULL REFERENCES production_programs(id),
    gost_version            VARCHAR(32) NOT NULL DEFAULT '3.1404-86',
    route_card              TEXT,
    operational_cards       TEXT,
    tech_process_card       TEXT,
    sketch_cards            TEXT,
    control_card            TEXT,
    operations              JSONB,
    created_by              BIGINT REFERENCES users(id),
    created_at              TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    updated_at              TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

COMMENT ON TABLE  tech_processes                   IS 'Комплекты ТД по ГОСТ 3.1404.';
COMMENT ON COLUMN tech_processes.route_card        IS 'МК — маршрутная карта.';
COMMENT ON COLUMN tech_processes.operational_cards IS 'ОК — операционные карты.';
COMMENT ON COLUMN tech_processes.tech_process_card IS 'КТП — карта технологического процесса.';
COMMENT ON COLUMN tech_processes.sketch_cards      IS 'КЭ — карты эскизов.';
COMMENT ON COLUMN tech_processes.control_card      IS 'КК — карта контроля.';

CREATE TABLE IF NOT EXISTS tech_operations (
    id                  BIGSERIAL PRIMARY KEY,
    tech_process_id     BIGINT       NOT NULL REFERENCES tech_processes(id) ON DELETE CASCADE,
    sequence_number     INTEGER      NOT NULL,
    code                VARCHAR(8)   NOT NULL,
    name                VARCHAR(256) NOT NULL,
    equipment           VARCHAR(256),
    tooling             TEXT,
    transitions         JSONB,
    dimensions          JSONB,

    CONSTRAINT tech_operations_unique UNIQUE (tech_process_id, sequence_number),
    CONSTRAINT tech_operations_code_format CHECK (code ~ '^[0-9]{3}$')
);

COMMENT ON TABLE  tech_operations             IS 'Технологические операции в составе ТП.';
COMMENT ON COLUMN tech_operations.code        IS 'Код операции: 005, 010, 015, ...';
COMMENT ON COLUMN tech_operations.transitions IS 'JSONB-массив строк-переходов.';
COMMENT ON COLUMN tech_operations.dimensions  IS 'JSONB-массив контролируемых размеров.';


-- =====================================================================
-- 8. Управляющие программы
-- =====================================================================

CREATE TABLE IF NOT EXISTS cnc_programs (
    id                      BIGSERIAL PRIMARY KEY,
    detail_version_id       BIGINT      NOT NULL REFERENCES detail_versions(id) ON DELETE CASCADE,
    controller_id           INTEGER     NOT NULL REFERENCES controllers(id),
    program_number          VARCHAR(16),
    program_name            VARCHAR(128),
    program_text            TEXT        NOT NULL,
    estimated_time_min      NUMERIC(10,3),
    checksum_sha256         CHAR(64),
    operations              JSONB,
    generated_by            BIGINT REFERENCES users(id),
    generated_at            TIMESTAMPTZ NOT NULL DEFAULT NOW(),

    CONSTRAINT cnc_programs_checksum_format
        CHECK (checksum_sha256 IS NULL OR checksum_sha256 ~ '^[0-9a-f]{64}$')
);

COMMENT ON TABLE  cnc_programs                    IS 'Управляющие программы для станков с ЧПУ.';
COMMENT ON COLUMN cnc_programs.estimated_time_min IS 'Оценочное время обработки, мин.';


-- =====================================================================
-- 9. Журналы
-- =====================================================================

CREATE TABLE IF NOT EXISTS validation_log (
    id              BIGSERIAL PRIMARY KEY,
    entity_type     VARCHAR(64) NOT NULL,
    entity_ref      TEXT,
    is_valid        BOOLEAN     NOT NULL,
    error_count     INTEGER     NOT NULL DEFAULT 0,
    warning_count   INTEGER     NOT NULL DEFAULT 0,
    issues          JSONB,
    performed_by    BIGINT REFERENCES users(id),
    performed_at    TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

COMMENT ON TABLE  validation_log             IS 'Журнал запусков валидатора.';
COMMENT ON COLUMN validation_log.entity_type IS 'file / shape / program / gcode.';
COMMENT ON COLUMN validation_log.issues      IS 'JSONB-массив Issue.';

CREATE TABLE IF NOT EXISTS audit_log (
    id              BIGSERIAL PRIMARY KEY,
    user_id         BIGINT REFERENCES users(id),
    action          VARCHAR(32)  NOT NULL,
    entity_type     VARCHAR(64)  NOT NULL,
    entity_id       BIGINT,
    before_state    JSONB,
    after_state     JSONB,
    client_ip       INET,
    user_agent      TEXT,
    performed_at    TIMESTAMPTZ  NOT NULL DEFAULT NOW()
);

COMMENT ON TABLE  audit_log             IS 'Аудит всех значимых изменений и событий безопасности.';
COMMENT ON COLUMN audit_log.action      IS 'insert / update / delete / login / export.';


-- =====================================================================
-- 10. Индексы
-- =====================================================================

-- ---- users ----
CREATE INDEX IF NOT EXISTS idx_users_role    ON users(role_id);
CREATE INDEX IF NOT EXISTS idx_users_active  ON users(is_active) WHERE is_active;
CREATE INDEX IF NOT EXISTS idx_users_ldap_dn ON users(ldap_dn)   WHERE ldap_dn IS NOT NULL;

-- ---- media_files ----
CREATE INDEX        IF NOT EXISTS idx_media_files_type    ON media_files(media_type_id);
CREATE INDEX        IF NOT EXISTS idx_media_files_sha256  ON media_files(sha256);
CREATE UNIQUE INDEX IF NOT EXISTS uq_media_files_path     ON media_files(file_path);

-- ---- details ----
CREATE UNIQUE INDEX IF NOT EXISTS uq_details_designation ON details(designation);
CREATE INDEX        IF NOT EXISTS idx_details_name        ON details(name);
CREATE INDEX        IF NOT EXISTS idx_details_material    ON details(material_grade);
CREATE INDEX        IF NOT EXISTS idx_details_class       ON details(detail_class_id);

-- ---- detail_versions ----
CREATE INDEX IF NOT EXISTS idx_detail_versions_detail ON detail_versions(detail_id);
CREATE INDEX IF NOT EXISTS idx_detail_versions_media  ON detail_versions(media_file_id);
CREATE INDEX IF NOT EXISTS idx_detail_versions_valid  ON detail_versions(is_valid) WHERE is_valid;
CREATE INDEX IF NOT EXISTS idx_detail_versions_bbox   ON detail_versions USING gin (geometry_bbox);

-- ---- production_programs ----
CREATE INDEX IF NOT EXISTS idx_prod_programs_detail ON production_programs(detail_id);
CREATE INDEX IF NOT EXISTS idx_prod_programs_order  ON production_programs(order_number);
CREATE INDEX IF NOT EXISTS idx_prod_programs_type   ON production_programs(production_type_id);

-- ---- tech_processes ----
CREATE INDEX IF NOT EXISTS idx_tech_processes_version ON tech_processes(detail_version_id);
CREATE INDEX IF NOT EXISTS idx_tech_processes_program ON tech_processes(production_program_id);
CREATE INDEX IF NOT EXISTS idx_tech_processes_gost    ON tech_processes(gost_version);

-- ---- tech_operations ----
CREATE INDEX IF NOT EXISTS idx_tech_operations_process ON tech_operations(tech_process_id);
CREATE INDEX IF NOT EXISTS idx_tech_operations_code    ON tech_operations(code);

-- ---- cnc_programs ----
CREATE INDEX IF NOT EXISTS idx_cnc_programs_version    ON cnc_programs(detail_version_id);
CREATE INDEX IF NOT EXISTS idx_cnc_programs_controller ON cnc_programs(controller_id);
CREATE INDEX IF NOT EXISTS idx_cnc_programs_number     ON cnc_programs(program_number);

-- ---- validation_log ----
CREATE INDEX IF NOT EXISTS idx_validation_log_entity    ON validation_log(entity_type);
CREATE INDEX IF NOT EXISTS idx_validation_log_performed ON validation_log(performed_at DESC);
CREATE INDEX IF NOT EXISTS idx_validation_log_valid     ON validation_log(is_valid) WHERE NOT is_valid;

-- ---- audit_log ----
CREATE INDEX IF NOT EXISTS idx_audit_log_user   ON audit_log(user_id);
CREATE INDEX IF NOT EXISTS idx_audit_log_entity ON audit_log(entity_type, entity_id);
CREATE INDEX IF NOT EXISTS idx_audit_log_time   ON audit_log(performed_at DESC);
CREATE INDEX IF NOT EXISTS idx_audit_log_action ON audit_log(action);


-- =====================================================================
-- 11. Триггеры
-- =====================================================================

-- ---- Автообновление updated_at ----
CREATE OR REPLACE FUNCTION trg_set_updated_at()
RETURNS TRIGGER LANGUAGE plpgsql AS $$
BEGIN
    NEW.updated_at := NOW();
    RETURN NEW;
END;
$$;

DROP TRIGGER IF EXISTS users_set_updated_at ON users;
CREATE TRIGGER users_set_updated_at
    BEFORE UPDATE ON users
    FOR EACH ROW EXECUTE FUNCTION trg_set_updated_at();

DROP TRIGGER IF EXISTS details_set_updated_at ON details;
CREATE TRIGGER details_set_updated_at
    BEFORE UPDATE ON details
    FOR EACH ROW EXECUTE FUNCTION trg_set_updated_at();

DROP TRIGGER IF EXISTS tech_processes_set_updated_at ON tech_processes;
CREATE TRIGGER tech_processes_set_updated_at
    BEFORE UPDATE ON tech_processes
    FOR EACH ROW EXECUTE FUNCTION trg_set_updated_at();

-- ---- Автоматический аудит деталей ----
CREATE OR REPLACE FUNCTION trg_audit_details()
RETURNS TRIGGER LANGUAGE plpgsql AS $$
BEGIN
    IF (TG_OP = 'INSERT') THEN
        INSERT INTO audit_log(action, entity_type, entity_id, after_state)
        VALUES ('insert', 'detail', NEW.id, to_jsonb(NEW));
        RETURN NEW;
    ELSIF (TG_OP = 'UPDATE') THEN
        INSERT INTO audit_log(action, entity_type, entity_id, before_state, after_state)
        VALUES ('update', 'detail', NEW.id, to_jsonb(OLD), to_jsonb(NEW));
        RETURN NEW;
    ELSIF (TG_OP = 'DELETE') THEN
        INSERT INTO audit_log(action, entity_type, entity_id, before_state)
        VALUES ('delete', 'detail', OLD.id, to_jsonb(OLD));
        RETURN OLD;
    END IF;
    RETURN NULL;
END;
$$;

DROP TRIGGER IF EXISTS details_audit ON details;
CREATE TRIGGER details_audit
    AFTER INSERT OR UPDATE OR DELETE ON details
    FOR EACH ROW EXECUTE FUNCTION trg_audit_details();


-- =====================================================================
-- 12. Представления
-- =====================================================================

CREATE OR REPLACE VIEW v_latest_detail_versions AS
SELECT DISTINCT ON (dv.detail_id)
       d.id             AS detail_id,
       d.designation,
       d.name,
       dv.id            AS version_id,
       dv.version_number,
       dv.geometry_volume,
       dv.is_valid,
       dv.created_at
FROM details d
JOIN detail_versions dv ON dv.detail_id = d.id
ORDER BY dv.detail_id, dv.version_number DESC;

COMMENT ON VIEW v_latest_detail_versions IS 'Последняя (актуальная) версия каждой детали.';

CREATE OR REPLACE VIEW v_detail_summary AS
SELECT
    d.id,
    d.designation,
    d.name,
    d.material_grade,
    COUNT(DISTINCT dv.id)          AS version_count,
    COUNT(DISTINCT tp.id)          AS tech_process_count,
    COUNT(DISTINCT cp.id)          AS cnc_program_count,
    MAX(dv.created_at)             AS last_version_at
FROM details d
LEFT JOIN detail_versions dv  ON dv.detail_id = d.id
LEFT JOIN tech_processes  tp  ON tp.detail_version_id = dv.id
LEFT JOIN cnc_programs    cp  ON cp.detail_version_id = dv.id
GROUP BY d.id;

COMMENT ON VIEW v_detail_summary IS 'Сводка по деталям: версии, ТП, УП.';


-- =====================================================================
-- 13. Роли БД и права доступа
-- =====================================================================

DO $$
BEGIN
    IF NOT EXISTS (SELECT 1 FROM pg_roles WHERE rolname = 'tp3d_app') THEN
        CREATE ROLE tp3d_app LOGIN;
    END IF;
    IF NOT EXISTS (SELECT 1 FROM pg_roles WHERE rolname = 'tp3d_ro') THEN
        CREATE ROLE tp3d_ro LOGIN;
    END IF;
END
$$;

GRANT USAGE ON SCHEMA public TO tp3d_app;
GRANT SELECT, INSERT, UPDATE, DELETE ON ALL TABLES    IN SCHEMA public TO tp3d_app;
GRANT USAGE, SELECT                  ON ALL SEQUENCES IN SCHEMA public TO tp3d_app;
GRANT EXECUTE                        ON ALL FUNCTIONS IN SCHEMA public TO tp3d_app;

GRANT USAGE ON SCHEMA public TO tp3d_ro;
GRANT SELECT ON ALL TABLES IN SCHEMA public TO tp3d_ro;


-- =====================================================================
-- 14. Начальные данные справочников
-- =====================================================================

INSERT INTO roles (code, name, description) VALUES
    ('admin',        'Администратор', 'Полный доступ, управление пользователями'),
    ('technologist', 'Технолог',      'Проектирование ТП, генерация УП'),
    ('constructor',  'Конструктор',   'Загрузка моделей, работа с 2D/3D'),
    ('operator',     'Оператор ЧПУ',  'Просмотр и выгрузка УП')
ON CONFLICT (code) DO NOTHING;

INSERT INTO media_types (code, name, is_2d, mime_type) VALUES
    ('jpg',  'JPEG-чертёж', TRUE,  'image/jpeg'),
    ('jpeg', 'JPEG-чертёж', TRUE,  'image/jpeg'),
    ('pdf',  'PDF-чертёж',  TRUE,  'application/pdf'),
    ('dxf',  'DXF-чертёж',  TRUE,  'image/vnd.dxf'),
    ('step', 'STEP-модель', FALSE, 'model/step'),
    ('stp',  'STEP-модель', FALSE, 'model/step'),
    ('stl',  'STL-модель',  FALSE, 'model/stl'),
    ('iges', 'IGES-модель', FALSE, 'model/iges'),
    ('igs',  'IGES-модель', FALSE, 'model/iges')
ON CONFLICT (code) DO NOTHING;

INSERT INTO production_types (code, name) VALUES
    ('single',       'Единичное'),
    ('small_batch',  'Мелкосерийное'),
    ('medium_batch', 'Среднесерийное'),
    ('large_batch',  'Крупносерийное'),
    ('mass',         'Массовое')
ON CONFLICT (code) DO NOTHING;

INSERT INTO detail_classes (code, name) VALUES
    ('shaft',   'Вал'),
    ('flange',  'Фланец'),
    ('bushing', 'Втулка'),
    ('body',    'Корпус'),
    ('plate',   'Плита'),
    ('unknown', 'Не определён')
ON CONFLICT (code) DO NOTHING;

INSERT INTO controllers (code, name, dialect) VALUES
    ('fanuc',      'Fanuc',      'iso'),
    ('siemens',    'Siemens',    'sinumerik'),
    ('heidenhain', 'Heidenhain', 'klartext'),
    ('haas',       'Haas',       'iso')
ON CONFLICT (code) DO NOTHING;

-- Финальная строка — напоминание, что COMMIT здесь не нужен.
-- DbManager::applyMigration() закоммитит транзакцию автоматически.