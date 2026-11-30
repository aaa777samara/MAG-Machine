# =====================================================================
# CMakeLists.txt
# Корневой сборочный скрипт проекта TP3D.
# =====================================================================
#
# Стек:
#   - C++17, CMake 3.20+
#   - OpenCASCADE 7.6+  (CAD-ядро)
#   - Qt 6 Widgets      (UI)
#   - OpenCV 4.5+       (растровые операции)
#   - Poppler           (PDF)
#   - libdxfrw          (DXF)
#   - PostgreSQL/libpqxx (БД)
#   - cpp-httplib       (REST, header-only)
#   - nlohmann/json     (JSON, header-only, FetchContent)
#   - gRPC + protobuf   (внутреннее API)
#   - GoogleTest        (тесты)
#
# Использование:
#   cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DENABLE_TESTS=ON
#   cmake --build build -j
#   ctest --test-dir build --output-on-failure
#
# =====================================================================

cmake_minimum_required(VERSION 3.20)

# ---------------------------------------------------------------------
# Проект и опции
# ---------------------------------------------------------------------

project(TP3D
    VERSION     0.1.0
    DESCRIPTION "Программно-технологический комплекс TP3D"
    LANGUAGES   CXX
)

# Стандарт C++17, без расширений компилятора (см. code_style_guide.md).
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Экспорт compile_commands.json (для clang-tidy).
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Единые пути для артефактов.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

# По умолчанию — Release, если не задано явно.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# ---------------------------------------------------------------------
# Опции сборки
# ---------------------------------------------------------------------

option(ENABLE_TESTS     "Собирать тесты (GoogleTest)"              OFF)
option(ENABLE_API       "Собирать REST и gRPC серверы"             ON)
option(ENABLE_CLANG_TIDY "Запускать clang-tidy при сборке"        OFF)
option(ENABLE_COVERAGE  "Включать покрытие (gcov/llvm-cov)"        OFF)
option(ENABLE_WERROR    "Трактовать предупреждения как ошибки"     OFF)

# ---------------------------------------------------------------------
# Предупреждения компилятора (code_style_guide.md, раздел 2.1)
# ---------------------------------------------------------------------

if(MSVC)
    add_compile_options(/W4)
    if(ENABLE_WERROR)
        add_compile_options(/WX)
    endif()
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
    if(ENABLE_WERROR)
        add_compile_options(-Werror)
    endif()
endif()

# ---------------------------------------------------------------------
# Покрытие (для CI: gcovr --fail-under-line 70)
# ---------------------------------------------------------------------

if(ENABLE_COVERAGE)
    if(MSVC)
        message(WARNING "Coverage не поддерживается для MSVC в этом проекте.")
    else()
        add_compile_options(--coverage -O0 -g)
        add_link_options(--coverage)
    endif()
endif()

# ---------------------------------------------------------------------
# clang-tidy (опционально, в CI — всегда через отдельный шаг)
# ---------------------------------------------------------------------

if(ENABLE_CLANG_TIDY)
    find_program(CLANG_TIDY_EXE NAMES clang-tidy)
    if(CLANG_TIDY_EXE)
        set(CMAKE_CXX_CLANG_TIDY "${CLANG_TIDY_EXE}")
    else()
        message(WARNING "clang-tidy не найден — опция ENABLE_CLANG_TIDY игнорируется.")
    endif()
endif()

# ---------------------------------------------------------------------
# Поиск зависимостей
# ---------------------------------------------------------------------

# --- C++17 filesystem ---
# В GCC 8 требуется отдельная линковка stdc++fs.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 9.0)
    link_libraries(stdc++fs)
endif()

# --- OpenCASCADE ---
find_package(OpenCASCADE 7.6 REQUIRED)

# --- Qt 6 Widgets ---
find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets)
qt_standard_project_setup()

# --- OpenCV ---
find_package(OpenCV 4.5 REQUIRED COMPONENTS core imgcodecs imgproc)

# --- Poppler (cpp) ---
find_package(PkgConfig REQUIRED)
pkg_check_modules(POPPLER_CPP REQUIRED poppler-cpp)

# --- libdxfrw ---
pkg_check_modules(LIBDXFRW REQUIRED libdxfrw)

# --- PostgreSQL / libpqxx ---
find_package(PostgreSQL REQUIRED)
find_package(libpqxx CONFIG REQUIRED)

# --- gRPC / protobuf ---
if(ENABLE_API)
    find_package(Protobuf REQUIRED)
    find_package(gRPC CONFIG REQUIRED)

    # Генерация C++ из proto (tp3d.pb.*, tp3d.grpc.pb.*).
    set(PROTO_DIR  ${CMAKE_CURRENT_SOURCE_DIR}/src/api/proto)
    set(PROTO_FILE ${PROTO_DIR}/tp3d.proto)

    set(PROTO_GENERATED
        ${PROTO_DIR}/tp3d.pb.cc
        ${PROTO_DIR}/tp3d.pb.h
        ${PROTO_DIR}/tp3d.grpc.pb.cc
        ${PROTO_DIR}/tp3d.grpc.pb.h
    )

    add_custom_command(
        OUTPUT  ${PROTO_GENERATED}
        COMMAND protobuf::protoc
        ARGS
            --proto_path=${PROTO_DIR}
            --cpp_out=${PROTO_DIR}
            --grpc_out=${PROTO_DIR}
            --plugin=protoc-gen-grpc=$<TARGET_FILE:gRPC::grpc_cpp_plugin>
            ${PROTO_FILE}
        DEPENDS ${PROTO_FILE}
        COMMENT "Генерация C++ из tp3d.proto"
        VERBATIM
    )

    add_library(tp3d_proto STATIC ${PROTO_GENERATED})
    target_include_directories(tp3d_proto PUBLIC ${PROTO_DIR})
    target_link_libraries(tp3d_proto
        PUBLIC protobuf::libprotobuf
               gRPC::grpc++
    )
endif()

# ---------------------------------------------------------------------
# Header-only библиотеки: cpp-httplib, nlohmann/json
# ---------------------------------------------------------------------

# --- nlohmann/json (FetchContent, фиксированная версия) ---
include(FetchContent)
FetchContent_Declare(
    nlohmann_json
    URL      https://github.com/nlohmann/json/releases/download/v3.11.3/json.hpp
    URL_HASH SHA256=9cca280a4d0ccf0c08f47a99aa71d1b0e52f8d03c13f8de0d21b3805b4f2c1b8
)
# Объявляем INTERFACE-библиотеку вручную, чтобы не тянуть весь проект.
FetchContent_GetProperties(nlohmann_json)
if(NOT nlohmann_json_POPULATED)
    FetchContent_Populate(nlohmann_json)
endif()

add_library(nlohmann_json INTERFACE)
target_include_directories(nlohmann_json INTERFACE
    ${nlohmann_json_SOURCE_DIR}
)
add_library(nlohmann_json::nlohmann_json ALIAS nlohmann_json)

# --- cpp-httplib (header-only, коммитится в third_party) ---
add_library(cpp_httplib INTERFACE)
target_include_directories(cpp_httplib INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/httplib
)
add_library(cpp_httplib::httplib ALIAS cpp_httplib)

# ---------------------------------------------------------------------
# Библиотека ядра: tp3d_core
# ---------------------------------------------------------------------

add_library(tp3d_core STATIC

    # --- Геометрическое ядро ---
    src/core/geometry/geometry_engine.cpp

    # --- Импорт ---
    src/core/import/import_2d.cpp
    src/core/import/import_3d.cpp

    # --- Построение модели ---
    src/core/modeling/model_builder.cpp

    # --- Техпроцесс ---
    src/core/tech_process/process_generator.cpp

    # --- ЧПУ ---
    src/core/cnc/up_generator.cpp
    src/core/cnc/postprocessor_fanuc.cpp

    # --- Валидация ---
    src/core/validation/validator.cpp
)

target_include_directories(tp3d_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(tp3d_core
    PUBLIC
        OpenCASCADE::TKernel
        OpenCASCADE::TKMath
        OpenCASCADE::TKBRep
        OpenCASCADE::TKTopAlgo
        OpenCASCADE::TKPrim
        OpenCASCADE::TKBO
        OpenCASCADE::TKBool
        OpenCASCADE::TKFillet
        OpenCASCADE::TKGeomAlgo
        OpenCASCADE::TKGeomBase
        OpenCASCADE::TKG3d
        OpenCASCADE::TKG2d
        OpenCASCADE::TKService
        OpenCASCADE::TKSTEP
        OpenCASCADE::TKSTL
        OpenCASCADE::TKIGES
        OpenCASCADE::TKShHealing
        OpenCASCADE::TKMesh

        opencv_core
        opencv_imgcodecs
        opencv_imgproc

    PRIVATE
        ${POPPLER_CPP_LIBRARIES}
        ${LIBDXFRW_LIBRARIES}
)

target_include_directories(tp3d_core PRIVATE
    ${POPPLER_CPP_INCLUDE_DIRS}
    ${LIBDXFRW_INCLUDE_DIRS}
)

# OpenCASCADE требует определения своих путей.
target_compile_definitions(tp3d_core PRIVATE
    OCC_VERSION_COMPLETE_HEADER_ONLY
)

# ---------------------------------------------------------------------
# Библиотека БД: tp3d_db
# ---------------------------------------------------------------------

add_library(tp3d_db STATIC
    src/db/db_manager.cpp
    src/db/repositories/detail_repo.cpp
    src/db/repositories/tech_process_repo.cpp
)

target_include_directories(tp3d_db PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(tp3d_db
    PUBLIC
        tp3d_core
        libpqxx::pqxx
)

# Копируем миграции рядом с бинарником при сборке — для autoMigrate.
add_custom_command(TARGET tp3d_db POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_CURRENT_SOURCE_DIR}/src/db/migrations
        ${CMAKE_BINARY_DIR}/bin/migrations
    COMMENT "Копирование миграций БД"
)

# ---------------------------------------------------------------------
# Библиотека API: tp3d_api (REST + gRPC)
# ---------------------------------------------------------------------

if(ENABLE_API)
    add_library(tp3d_api STATIC
        src/api/rest_server.cpp
        src/api/grpc_service.cpp
        src/api/routes/health_routes.cpp
        src/api/routes/detail_routes.cpp
        src/api/routes/tech_process_routes.cpp
        src/api/routes/validation_routes.cpp
    )

    target_include_directories(tp3d_api PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src
    )

    target_link_libraries(tp3d_api
        PUBLIC
            tp3d_db
            cpp_httplib::httplib
            nlohmann_json::nlohmann_json
            tp3d_proto
            gRPC::grpc++
            gRPC::grpc++_reflection
    )
endif()

# ---------------------------------------------------------------------
# Приложение: TP3D (исполняемый файл)
# ---------------------------------------------------------------------

add_executable(TP3D
    src/core/main.cpp
    src/ui/main_window.cpp
    src/ui/wizard/wizard_controller.cpp
    src/ui/viewer/3d_viewer.cpp
    src/ui/forms/input_forms.cpp
)

target_include_directories(TP3D PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(TP3D PRIVATE
    tp3d_core
    tp3d_db

    Qt6::Core
    Qt6::Gui
    Qt6::Widgets

    OpenCASCADE::TKOpenGl
    OpenCASCADE::TKV3d
)

if(ENABLE_API)
    target_link_libraries(TP3D PRIVATE tp3d_api)
    target_compile_definitions(TP3D PRIVATE TP3D_ENABLE_API=1)
endif()

# Qt автоматически обрабатывает moc/uic.
set_target_properties(TP3D PROPERTIES
    AUTOMOC ON
    AUTOUIC ON
    AUTORCC ON
)

# ---------------------------------------------------------------------
# Тесты
# ---------------------------------------------------------------------

if(ENABLE_TESTS)
    enable_testing()

    find_package(GTest 1.12 REQUIRED)

    # Каталог с unit-тестами.
    file(GLOB_RECURSE TEST_UNIT_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/*.cpp
    )
    file(GLOB_RECURSE TEST_INT_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/*.cpp
    )
    file(GLOB_RECURSE TEST_E2E_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/*.cpp
    )

    # Общая библиотека для всех тестов.
    add_library(tp3d_test_support INTERFACE)
    target_include_directories(tp3d_test_support INTERFACE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/tests
    )
    target_link_libraries(tp3d_test_support INTERFACE
        GTest::gtest
        GTest::gtest_main
    )

    # --- Unit-тесты ---
    if(TEST_UNIT_SOURCES)
        add_executable(tp3d_unit_tests ${TEST_UNIT_SOURCES})
        target_link_libraries(tp3d_unit_tests
            PRIVATE
                tp3d_core
                tp3d_db
                tp3d_test_support
        )
        if(ENABLE_API)
            target_link_libraries(tp3d_unit_tests PRIVATE tp3d_api)
            target_compile_definitions(tp3d_unit_tests PRIVATE TP3D_ENABLE_API=1)
        endif()

        add_test(NAME unit COMMAND tp3d_unit_tests)
        set_tests_properties(unit PROPERTIES LABELS "unit")
    endif()

    # --- Интеграционные тесты ---
    if(TEST_INT_SOURCES)
        add_executable(tp3d_integration_tests ${TEST_INT_SOURCES})
        target_link_libraries(tp3d_integration_tests
            PRIVATE
                tp3d_core
                tp3d_db
                tp3d_test_support
        )
        if(ENABLE_API)
            target_link_libraries(tp3d_integration_tests PRIVATE tp3d_api)
        endif()

        add_test(NAME integration COMMAND tp3d_integration_tests)
        set_tests_properties(integration PROPERTIES LABELS "integration")
    endif()

    # --- E2E-тесты ---
    if(TEST_E2E_SOURCES)
        add_executable(tp3d_e2e_tests ${TEST_E2E_SOURCES})
        target_link_libraries(tp3d_e2e_tests
            PRIVATE
                tp3d_core
                tp3d_db
                Qt6::Widgets
                Qt6::Test
                tp3d_test_support
        )
        set_target_properties(tp3d_e2e_tests PROPERTIES AUTOMOC ON)

        add_test(NAME e2e COMMAND tp3d_e2e_tests)
        set_tests_properties(e2e PROPERTIES LABELS "e2e")
    endif()

    # Копирование фикстур рядом с тестами.
    add_custom_command(TARGET tp3d_unit_tests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures
            ${CMAKE_BINARY_DIR}/bin/fixtures
        COMMENT "Копирование тестовых фикстур"
    )
endif()

# ---------------------------------------------------------------------
# Установка
# ---------------------------------------------------------------------

include(GNUInstallDirs)

install(TARGETS TP3D
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

install(DIRECTORY src/db/migrations/
    DESTINATION ${CMAKE_INSTALL_DATADIR}/tp3d/migrations
)

install(FILES docs/final_TZ.md
              docs/architecture.md
              docs/deployment_guide.md
    DESTINATION ${CMAKE_INSTALL_DOCDIR}
)

# ---------------------------------------------------------------------
# Утилитарные цели
# ---------------------------------------------------------------------

# ctest -L unit / integration / e2e / smoke
# Пользовательские метки: smoke, performance, security — добавляются
# через set_tests_properties(... PROPERTIES LABELS "...").

add_custom_target(format
    COMMAND clang-format -i
        ${CMAKE_CURRENT_SOURCE_DIR}/src/**/*.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/**/*.h
    COMMENT "Форматирование кода через clang-format"
    VERBATIM
)

add_custom_target(tidy
    COMMAND clang-tidy -p ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/src/**/*.cpp
    COMMENT "Статический анализ через clang-tidy"
    VERBATIM
)

add_custom_target(coverage
    COMMAND gcovr --root ${CMAKE_CURRENT_SOURCE_DIR}
                  --xml-pretty
                  --output ${CMAKE_BINARY_DIR}/coverage.xml
                  --fail-under-line 70
    COMMENT "Проверка покрытия (>= 70%)"
    VERBATIM
)

# ---------------------------------------------------------------------
# Итоговая сводка
# ---------------------------------------------------------------------

message(STATUS "")
message(STATUS "==================================================")
message(STATUS "  TP3D ${PROJECT_VERSION}")
message(STATUS "==================================================")
message(STATUS "  Сборка:          ${CMAKE_BUILD_TYPE}")
message(STATUS "  C++ стандарт:    ${CMAKE_CXX_STANDARD}")
message(STATUS "  Тесты:           ${ENABLE_TESTS}")
message(STATUS "  API (REST+gRPC): ${ENABLE_API}")
message(STATUS "  clang-tidy:      ${ENABLE_CLANG_TIDY}")
message(STATUS "  Coverage:        ${ENABLE_COVERAGE}")
message(STATUS "  OpenCASCADE:     ${OpenCASCADE_VERSION}")
message(STATUS "  Qt:              ${Qt6_VERSION}")
message(STATUS "  OpenCV:          ${OpenCV_VERSION}")
message(STATUS "  PostgreSQL:      ${PostgreSQL_VERSION_STRING}")
message(STATUS "  libpqxx:         ${libpqxx_VERSION}")
if(ENABLE_API)
    message(STATUS "  Protobuf:        ${Protobuf_VERSION}")
    message(STATUS "  gRPC:            ${gRPC_VERSION}")
endif()
message(STATUS "==================================================")
message(STATUS "")