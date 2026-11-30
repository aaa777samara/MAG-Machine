#!/usr/bin/env bash
# =====================================================================
# scripts/ci/build.sh
# Сборка проекта TP3D в CI.
# Контролируемые аспекты качества: CI/CD, воспроизводимость сборки.
# =====================================================================
#
# Назначение:
#   - сконфигурировать CMake с нужными опциями;
#   - собрать библиотеки и бинарники (Release);
#   - сгенерировать C++-код из tp3d.proto (через CMake add_custom_command).
#
# Использование:
#   ./scripts/ci/build.sh                    # стандартная сборка
#   BUILD_TYPE=Debug ./scripts/ci/build.sh   # debug-сборка
#   ENABLE_TESTS=OFF ./scripts/ci/build.sh   # без тестов
#   CLEAN=1 ./scripts/ci/build.sh            # чистая сборка
#
# Переменные окружения:
#   BUILD_TYPE      — тип сборки (Release / Debug / RelWithDebInfo); по умолчанию Release.
#   BUILD_DIR       — каталог сборки; по умолчанию ./build.
#   ENABLE_TESTS    — ON / OFF; по умолчанию ON.
#   ENABLE_API      — ON / OFF (REST + gRPC); по умолчанию ON.
#   ENABLE_COVERAGE — ON / OFF (gcov/lcov); по умолчанию OFF.
#   CLEAN           — 1, чтобы удалить BUILD_DIR перед конфигурацией.
#   JOBS            — число параллельных задач; по умолчанию — nproc/2.
#   VCPKG_ROOT      — путь к vcpkg (Windows / macOS); опционально.
#
# Возвращает:
#   0 — успешная сборка.
#   1 — ошибка конфигурации / сборки.
# =====================================================================

set -euo pipefail

# ---------------------------------------------------------------------
# 0. Определение каталогов
# ---------------------------------------------------------------------

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"

cd "${PROJECT_ROOT}"

# ---------------------------------------------------------------------
# 1. Параметры сборки
# ---------------------------------------------------------------------

BUILD_TYPE="${BUILD_TYPE:-Release}"
BUILD_DIR="${BUILD_DIR:-build}"
ENABLE_TESTS="${ENABLE_TESTS:-ON}"
ENABLE_API="${ENABLE_API:-ON}"
ENABLE_COVERAGE="${ENABLE_COVERAGE:-OFF}"
CLEAN="${CLEAN:-0}"

# JOBS: если не задан — половина доступных ядер, но не менее 2.
if [[ -z "${JOBS:-}" ]]; then
    if command -v nproc >/dev/null 2>&1; then
        NPROC="$(nproc)"
    elif command -v sysctl >/dev/null 2>&1; then
        NPROC="$(sysctl -n hw.ncpu 2>/dev/null || echo 2)"
    else
        NPROC=2
    fi
    JOBS="$(( NPROC / 2 ))"
    [[ "${JOBS}" -lt 2 ]] && JOBS=2
fi

# ---------------------------------------------------------------------
# 2. Информация о среде
# ---------------------------------------------------------------------

echo "============================================================"
echo "TP3D: сборка"
echo "------------------------------------------------------------"
echo "  Каталог проекта : ${PROJECT_ROOT}"
echo "  Каталог сборки  : ${BUILD_DIR}"
echo "  Тип сборки      : ${BUILD_TYPE}"
echo "  Тесты           : ${ENABLE_TESTS}"
echo "  API (REST/gRPC) : ${ENABLE_API}"
echo "  Покрытие        : ${ENABLE_COVERAGE}"
echo "  Параллельно     : ${JOBS} задач"
echo "  Чистая сборка   : ${CLEAN}"
echo "============================================================"

# ---------------------------------------------------------------------
# 3. Проверка обязательных инструментов
# ---------------------------------------------------------------------

require_cmd() {
    local cmd="$1"
    if ! command -v "${cmd}" >/dev/null 2>&1; then
        echo "[build] Ошибка: не найдена команда '${cmd}'." >&2
        exit 1
    fi
}

require_cmd cmake
require_cmd protoc
require_cmd grpc_cpp_plugin

CMAKE_VERSION="$(cmake --version | head -n1)"
PROTOC_VERSION="$(protoc --version)"
echo "[build] ${CMAKE_VERSION}"
echo "[build] ${PROTOC_VERSION}"

# ---------------------------------------------------------------------
# 4. Чистая сборка
# ---------------------------------------------------------------------

if [[ "${CLEAN}" == "1" ]]; then
    echo "[build] Очистка ${BUILD_DIR}..."
    rm -rf "${BUILD_DIR}"
fi

# ---------------------------------------------------------------------
# 5. Формирование аргументов CMake
# ---------------------------------------------------------------------

CMAKE_ARGS=(
    -S .
    -B "${BUILD_DIR}"
    -DCMAKE_BUILD_TYPE="${BUILD_TYPE}"
    -DENABLE_TESTS="${ENABLE_TESTS}"
    -DENABLE_API="${ENABLE_API}"
    -DENABLE_COVERAGE="${ENABLE_COVERAGE}"
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON
)

# vcpkg (Windows / macOS / кастомные сборки Linux).
if [[ -n "${VCPKG_ROOT:-}" ]]; then
    TOOLCHAIN="${VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake"
    if [[ -f "${TOOLCHAIN}" ]]; then
        echo "[build] Используется vcpkg: ${VCPKG_ROOT}"
        CMAKE_ARGS+=( -DCMAKE_TOOLCHAIN_FILE="${TOOLCHAIN}" )
    else
        echo "[build] Предупреждение: VCPKG_ROOT задан, но toolchain не найден." >&2
    fi
fi

# ---------------------------------------------------------------------
# 6. Конфигурация
# ---------------------------------------------------------------------

echo "[build] Конфигурация CMake..."
cmake "${CMAKE_ARGS[@]}"

# ---------------------------------------------------------------------
# 7. Сборка
# ---------------------------------------------------------------------

echo "[build] Сборка (jobs=${JOBS})..."
cmake --build "${BUILD_DIR}" --config "${BUILD_TYPE}" -j "${JOBS}"

# ---------------------------------------------------------------------
# 8. Проверка артефактов
# ---------------------------------------------------------------------

echo "[build] Проверка артефактов..."

# Основные бинарники: расположение зависит от генератора (Ninja / Make / MSVC).
find_binary() {
    local name="$1"
    local found
    found="$(find "${BUILD_DIR}" -type f -name "${name}${EXE_SUFFIX}" \
             -not -path "*/CMakeFiles/*" 2>/dev/null | head -n1 || true)"
    if [[ -z "${found}" ]]; then
        echo "[build] Ошибка: бинарник '${name}' не найден в ${BUILD_DIR}." >&2
        exit 1
    fi
    echo "[build]   ✓ ${name} → ${found}"
}

EXE_SUFFIX=""
if [[ "${OSTYPE:-}" == "msys" || "${OSTYPE:-}" == "cygwin" || \
      "${OSTYPE:-}" == "win32" ]]; then
    EXE_SUFFIX=".exe"
fi

find_binary "TP3D"

if [[ "${ENABLE_API}" == "ON" ]]; then
    find_binary "tp3d-server"
fi

# ---------------------------------------------------------------------
# 9. Проверка сгенерированных proto-файлов
# ---------------------------------------------------------------------
#
# CMake-цель generate_proto создаёт четыре файла в src/api/proto/.
# Они не коммитятся, но их наличие нужно для сборки tp3d_proto.

PROTO_DIR="src/api/proto"
for f in tp3d.pb.h tp3d.pb.cc tp3d.grpc.pb.h tp3d.grpc.pb.cc; do
    if [[ ! -f "${PROTO_DIR}/${f}" ]]; then
        echo "[build] Предупреждение: ${PROTO_DIR}/${f} не найден." >&2
    fi
done

echo "============================================================"
echo "TP3D: сборка успешно завершена."
echo "============================================================"

exit 0