#!/usr/bin/env bash
# =====================================================================
# scripts/ci/test.sh
# Прогон тестов TP3D в CI.
# Контролируемые аспекты качества: тестирование, CI/CD, воспроизводимость.
# =====================================================================
#
# Назначение:
#   - прогон unit / integration / e2e тестов через CTest;
#   - прогон security-тестов (опционально);
#   - прогон performance-тестов (опционально, nightly);
#   - сбор покрытия (gcovr) с порогом ≥ 70%;
#   - экспорт артефактов: junit.xml, coverage.xml, bench.json.
#
# Использование:
#   ./scripts/ci/test.sh                       # unit + integration + e2e + coverage
#   RUN_SECURITY=1 ./scripts/ci/test.sh        # + security
#   RUN_PERFORMANCE=1 ./scripts/ci/test.sh     # + performance
#   RUN_SMOKE=1 ./scripts/ci/test.sh           # только smoke (быстрый прогон)
#   COVERAGE=0 ./scripts/ci/test.sh            # без покрытия
#
# Переменные окружения:
#   BUILD_DIR           — каталог сборки; по умолчанию ./build.
#   BUILD_TYPE          — тип сборки (Release / Debug); по умолчанию Release.
#   ARTIFACTS_DIR       — каталог для артефактов; по умолчанию ./artifacts.
#   CTEST_PARALLEL      — число параллельных тестов; по умолчанию — nproc/2.
#   RUN_UNIT            — 1/0; по умолчанию 1.
#   RUN_INTEGRATION     — 1/0; по умолчанию 1.
#   RUN_E2E             — 1/0; по умолчанию 1.
#   RUN_SMOKE           — 1/0; если 1 — только smoke-тесты (быстро).
#   RUN_SECURITY        — 1/0; по умолчанию 0 (nightly).
#   RUN_PERFORMANCE     — 1/0; по умолчанию 0 (nightly).
#   COVERAGE            — 1/0; по умолчанию 1.
#   COVERAGE_THRESHOLD  — минимальный процент покрытия; по умолчанию 70.
#   TP3D_DB_HOST        — хост PostgreSQL для интеграционных тестов.
#   TP3D_DB_PORT        — порт PostgreSQL.
#   TP3D_DB_NAME        — имя БД.
#   TP3D_DB_USER        — пользователь БД.
#   TP3D_DB_PASSWORD    — пароль БД.
#
# Возвращает:
#   0 — все включённые тесты прошли, покрытие ≥ порога.
#   1 — ошибка (упавший тест / недостаточное покрытие / отсутствие ctest).
# =====================================================================

set -euo pipefail

# ---------------------------------------------------------------------
# 0. Определение каталогов
# ---------------------------------------------------------------------

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"

cd "${PROJECT_ROOT}"

# ---------------------------------------------------------------------
# 1. Параметры
# ---------------------------------------------------------------------

BUILD_DIR="${BUILD_DIR:-build}"
BUILD_TYPE="${BUILD_TYPE:-Release}"
ARTIFACTS_DIR="${ARTIFACTS_DIR:-artifacts}"

RUN_UNIT="${RUN_UNIT:-1}"
RUN_INTEGRATION="${RUN_INTEGRATION:-1}"
RUN_E2E="${RUN_E2E:-1}"
RUN_SMOKE="${RUN_SMOKE:-0}"
RUN_SECURITY="${RUN_SECURITY:-0}"
RUN_PERFORMANCE="${RUN_PERFORMANCE:-0}"
COVERAGE="${COVERAGE:-1}"
COVERAGE_THRESHOLD="${COVERAGE_THRESHOLD:-70}"

# CTEST_PARALLEL: половина ядер, но не менее 2.
if [[ -z "${CTEST_PARALLEL:-}" ]]; then
    if command -v nproc >/dev/null 2>&1; then
        NPROC="$(nproc)"
    elif command -v sysctl >/dev/null 2>&1; then
        NPROC="$(sysctl -n hw.ncpu 2>/dev/null || echo 2)"
    else
        NPROC=2
    fi
    CTEST_PARALLEL="$(( NPROC / 2 ))"
    [[ "${CTEST_PARALLEL}" -lt 2 ]] && CTEST_PARALLEL=2
fi

mkdir -p "${ARTIFACTS_DIR}"

# ---------------------------------------------------------------------
# 2. Информация о среде
# ---------------------------------------------------------------------

echo "============================================================"
echo "TP3D: прогон тестов"
echo "------------------------------------------------------------"
echo "  Каталог проекта   : ${PROJECT_ROOT}"
echo "  Каталог сборки    : ${BUILD_DIR}"
echo "  Тип сборки        : ${BUILD_TYPE}"
echo "  Артефакты         : ${ARTIFACTS_DIR}"
echo "  Параллельно       : ${CTEST_PARALLEL}"
echo "  Unit              : ${RUN_UNIT}"
echo "  Integration       : ${RUN_INTEGRATION}"
echo "  E2E               : ${RUN_E2E}"
echo "  Smoke only        : ${RUN_SMOKE}"
echo "  Security          : ${RUN_SECURITY}"
echo "  Performance       : ${RUN_PERFORMANCE}"
echo "  Coverage          : ${COVERAGE} (порог ${COVERAGE_THRESHOLD}%)"
echo "============================================================"

# ---------------------------------------------------------------------
# 3. Проверка окружения
# ---------------------------------------------------------------------

require_cmd() {
    local cmd="$1"
    if ! command -v "${cmd}" >/dev/null 2>&1; then
        echo "[test] Ошибка: не найдена команда '${cmd}'." >&2
        exit 1
    fi
}

require_cmd ctest

if [[ ! -d "${BUILD_DIR}" ]]; then
    echo "[test] Ошибка: каталог сборки '${BUILD_DIR}' не найден." >&2
    echo "[test] Сначала выполните scripts/ci/build.sh." >&2
    exit 1
fi

# Проверка переменных окружения БД для интеграционных тестов.
if [[ "${RUN_INTEGRATION}" == "1" || "${RUN_SMOKE}" == "1" ]]; then
    if [[ -z "${TP3D_DB_HOST:-}" ]]; then
        echo "[test] Предупреждение: TP3D_DB_HOST не задан." >&2
        echo "[test]   Интеграционные тесты будут использовать localhost." >&2
    fi
fi

# ---------------------------------------------------------------------
# 4. Вспомогательные функции
# ---------------------------------------------------------------------

# Прогон группы тестов CTest по метке.
# Аргументы:
#   $1 — метка (unit / integration / e2e / security / performance / smoke)
#   $2 — имя артефакта (например, unit_junit.xml)
run_ctest_label() {
    local label="$1"
    local artifact="$2"

    echo "[test] Прогон CTest -L ${label}..."
    ctest \
        --test-dir "${BUILD_DIR}" \
        -C "${BUILD_TYPE}" \
        -L "${label}" \
        --output-on-failure \
        --parallel "${CTEST_PARALLEL}" \
        --output-junit "${ARTIFACTS_DIR}/${artifact}"
}

# ---------------------------------------------------------------------
# 5. Быстрый прогон (smoke) — только если RUN_SMOKE=1
# ---------------------------------------------------------------------

if [[ "${RUN_SMOKE}" == "1" ]]; then
    echo "[test] Режим smoke: только быстрые тесты."
    run_ctest_label "smoke" "smoke_junit.xml"

    echo "============================================================"
    echo "TP3D: smoke-тесты пройдены."
    echo "============================================================"
    exit 0
fi

# ---------------------------------------------------------------------
# 6. Unit-тесты
# ---------------------------------------------------------------------

if [[ "${RUN_UNIT}" == "1" ]]; then
    run_ctest_label "unit" "unit_junit.xml"
else
    echo "[test] Unit-тесты пропущены (RUN_UNIT=0)."
fi

# ---------------------------------------------------------------------
# 7. Интеграционные тесты
# ---------------------------------------------------------------------
#
# Требуют запущенного PostgreSQL (testcontainers или внешний инстанс).
# Переменные TP3D_DB_* передаются тестам через окружение.

if [[ "${RUN_INTEGRATION}" == "1" ]]; then
    run_ctest_label "integration" "integration_junit.xml"
else
    echo "[test] Integration-тесты пропущены (RUN_INTEGRATION=0)."
fi

# ---------------------------------------------------------------------
# 8. E2E-тесты
# ---------------------------------------------------------------------

if [[ "${RUN_E2E}" == "1" ]]; then
    run_ctest_label "e2e" "e2e_junit.xml"
else
    echo "[test] E2E-тесты пропущены (RUN_E2E=0)."
fi

# ---------------------------------------------------------------------
# 9. Security-тесты (опционально)
# ---------------------------------------------------------------------

if [[ "${RUN_SECURITY}" == "1" ]]; then
    run_ctest_label "security" "security_junit.xml"
else
    echo "[test] Security-тесты пропущены (RUN_SECURITY=0)."
fi

# ---------------------------------------------------------------------
# 10. Performance-тесты (опционально)
# ---------------------------------------------------------------------
#
# Бенчмарки пишут результат в bench.json (Google Benchmark).
# Эти тесты не «проходят/падают» — они измеряют. Поэтому запускаются
# отдельно и сохраняются в артефакты.

if [[ "${RUN_PERFORMANCE}" == "1" ]]; then
    echo "[test] Прогон performance-тестов..."

    # Ожидается, что при сборке с ENABLE_TESTS=ON собран bench_all.
    BENCH_BIN="$(find "${BUILD_DIR}" -type f -name "bench_all*" \
                 -not -path "*/CMakeFiles/*" | head -n1 || true)"

    if [[ -z "${BENCH_BIN}" ]]; then
        echo "[test] Предупреждение: bench_all не найден — performance пропущен." >&2
    else
        "${BENCH_BIN}" \
            --benchmark_out="${ARTIFACTS_DIR}/bench.json" \
            --benchmark_out_format=json || {
            echo "[test] Ошибка: performance-тесты завершились с ошибкой." >&2
            exit 1
        }
        echo "[test]   ✓ ${ARTIFACTS_DIR}/bench.json"
    fi
else
    echo "[test] Performance-тесты пропущены (RUN_PERFORMANCE=0)."
fi

# ---------------------------------------------------------------------
# 11. Покрытие
# ---------------------------------------------------------------------
#
# gcovr собирает данные из *.gcda / *.gcno, которые создаются при
# сборке с ENABLE_COVERAGE=ON (флаг --coverage в CMake).
# Порог COVERAGE_THRESHOLD применяется к line coverage.

if [[ "${COVERAGE}" == "1" ]]; then
    if ! command -v gcovr >/dev/null 2>&1; then
        echo "[test] Предупреждение: gcovr не найден — покрытие пропущено." >&2
    else
        echo "[test] Сбор покрытия (порог ${COVERAGE_THRESHOLD}%)..."

        gcovr \
            --root "${PROJECT_ROOT}" \
            --build-dir "${BUILD_DIR}" \
            --exclude '.*third_party/.*' \
            --exclude '.*tests/.*' \
            --exclude '.*src/api/proto/.*' \
            --xml-pretty \
            --output "${ARTIFACTS_DIR}/coverage.xml" \
            --print-summary \
            --fail-under-line "${COVERAGE_THRESHOLD}"

        echo "[test]   ✓ ${ARTIFACTS_DIR}/coverage.xml"
    fi
else
    echo "[test] Покрытие пропущено (COVERAGE=0)."
fi

# ---------------------------------------------------------------------
# 12. Артефакты: сводка
# ---------------------------------------------------------------------

echo "[test] Артефакты в ${ARTIFACTS_DIR}:"
for f in unit_junit.xml integration_junit.xml e2e_junit.xml \
         security_junit.xml bench.json coverage.xml; do
    if [[ -f "${ARTIFACTS_DIR}/${f}" ]]; then
        echo "[test]   ✓ ${f}"
    fi
done

echo "============================================================"
echo "TP3D: тесты успешно пройдены."
echo "============================================================"

exit 0