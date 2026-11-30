# План тестирования проекта TP3D

**Документ:** `test_plan.md`  
**Версия:** 1.0  
**Статус:** утверждён  
**Связанные документы:** `final_TZ.md`, `architecture.md`, `security_audit.md`

---

## 1. Цель и область

### 1.1. Цель
Обеспечить гарантированное качество ПО TP3D по 8 аспектам, зафиксированным в ТЗ: алгоритмы, БД, полнота тестирования, безопасность, документация, CI/CD, UI/UX, управление кодом.

### 1.2. Область
Тестированию подлежат все модули `src/core/`, `src/ui/`, `src/db/`, `src/api/`:
- 8 модулей ядра (geometry, import_2d, import_3d, modeling, tech_process, cnc, postprocessor_fanuc, validation);
- 4 модуля UI (main_window, wizard_controller, 3d_viewer, input_forms);
- 3 модуля БД (db_manager, detail_repo, tech_process_repo);
- 2 API-слоя (REST, gRPC).

### 1.3. Вне области
- Аппаратное обеспечение станков ЧПУ (проверка УП на реальном станке — ответственность Заказчика);
- Внешние CAD/PDM/ERP-системы (тестируются интеграционные швы, но не сами системы);
- PostgreSQL и OpenCASCADE как таковые (используются как есть).

---

## 2. Уровни тестирования

| Уровень | Цель | Инструмент | Кто выполняет |
|---------|------|-----------|---------------|
| **Unit** | Проверить отдельные функции и классы | GoogleTest | Автоматизатор тестирования |
| **Integration** | Проверить взаимодействие модулей | GoogleTest + testcontainers | Автоматизатор + тестировщик |
| **E2E** | Проверить полный цикл пользователя | GoogleTest + Qt Test | Тестировщик |
| **Performance** | Проверить метрики времени | Google Benchmark | Автоматизатор |
| **Security** | Проверить защиту от атак | Инструменты + ручное | Специалист по ИБ |
| **Crash** | Проверить поведение при сбоях | Симуляция сбоев | Тестировщик |
| **UI/UX** | Проверить эргономику | Ручное + скриншоты | UX/UI-дизайнер + тестировщик |

---

## 3. Тестовое окружение

### 3.1. Конфигурации

| № | ОС | Компилятор | PostgreSQL | Назначение |
|---|----|-----------|-----------|------------|
| E1 | Windows 11 | MSVC 2022 | 14 | Основная |
| E2 | Windows 10 | MSVC 2022 | 14 | Совместимость |
| E3 | Ubuntu 22.04 | GCC 11 | 14 | CI + серверная часть |
| E4 | Ubuntu 22.04 (Docker) | GCC 11 | 14 | Интеграционные тесты |

### 3.2. Зависимости

| Компонент | Версия |
|-----------|--------|
| CMake | 3.20+ |
| GoogleTest | 1.12+ |
| Google Benchmark | 1.7+ |
| testcontainers-cpp | 0.3+ |
| OpenCASCADE | 7.6+ |
| Qt | 6.4+ |
| PostgreSQL | 14+ |

### 3.3. Тестовые данные — эталонный набор деталей

Каталог `tests/fixtures/test_details/` содержит 15 деталей:

| № | Деталь | Класс | Формат | Особенности |
|---|--------|-------|--------|-------------|
| 1 | Вал ступенчатый | shaft | STEP | 3 ступени, шпоночный паз |
| 2 | Вал гладкий | shaft | DXF | Простой контур, 2D→3D |
| 3 | Втулка | bushing | STEP | Сквозное отверстие |
| 4 | Втулка с буртом | bushing | JPG | 2D→3D, среднее качество |
| 5 | Фланец | flange | STEP | 6 отверстий по окружности |
| 6 | Фланец тонкий | flange | DXF | Отношение L/D < 0.15 |
| 7 | Корпус | body | STEP | Сложная геометрия, карманы |
| 8 | Корпус литой | body | STL | Невалидная топология (тест healing) |
| 9 | Плита | plate | STEP | Прямоугольная, 4 отверстия |
| 10 | Планка | plate | DXF | Тонкая, 2D→3D |
| 11 | Шестерня | shaft | STEP | Зубчатый контур |
| 12 | Крышка | flange | PDF | 2D→3D из PDF |
| 13 | Кронштейн | body | JPG | Среднее качество скана |
| 14 | Ось | shaft | IGES | Импорт IGES |
| 15 | Заглушка | bushing | STEP | Мелкая деталь |

Дополнительно — «плохие» файлы для crash-тестов:
- `corrupted.pdf` — обрезанный PDF;
- `empty.step` — пустой файл;
- `wrong_extension.dxf` — PNG с расширением `.dxf` (проверка сигнатуры);
- `huge_4000x4000.jpg` — большое изображение;
- `broken_topology.stl` — модель с незамкнутыми гранями.

---

## 4. Unit-тесты

### 4.1. Ядро

| Модуль | Файл теста | Покрытие | Ключевые кейсы |
|--------|-----------|----------|----------------|
| `geometry_engine` | `tests/unit/test_geometry.cpp` | ≥ 80% | loadShape (STEP/STL/IGES), boundingBox, massProperties, triangulate, isValid, heal |
| `import_2d` | `tests/unit/test_import_2d.cpp` | ≥ 75% | detectFormat, loadJpeg, loadPdf, loadDxf, vectorize (порог, аппроксимация) |
| `import_3d` | `tests/unit/test_import_3d.cpp` | ≥ 75% | loadStep/loadStl/loadIges, healing, countTopology, warnings |
| `model_builder` | `tests/unit/test_model_builder.cpp` | ≥ 80% | detectMethod, extrude, revolve, cutHoles, build |
| `process_generator` | `tests/unit/test_process_generator.cpp` | ≥ 80% | detectProductionType, chooseOutput, designOperations, buildTechDocs, buildCncProgram |
| `up_generator` | `tests/unit/test_up_generator.cpp` | ≥ 80% | calculateCutting, buildContourToolpath, buildDrillToolpath, generate |
| `postprocessor_fanuc` | `tests/unit/test_postprocessor_fanuc.cpp` | ≥ 90% | header, footer, toolChange, rapidMove, linearMove, arcMove, cannedDrill |
| `validator` | `tests/unit/test_validator.cpp` | ≥ 90% | validateFile, validateSignature, validateShape, validateProgram, validateGcode |

### 4.2. БД

| Модуль | Файл теста | Покрытие | Ключевые кейсы |
|--------|-----------|----------|----------------|
| `db_manager` | `tests/unit/test_db_manager.cpp` | ≥ 70% | loadConfig, quoteIdentifier, quoteLiteral, redactConnString |
| `detail_repo` | `tests/unit/test_detail_repo.cpp` | ≥ 75% | create, update, findById, list, registerMediaFile, createVersion |
| `tech_process_repo` | `tests/unit/test_tech_process_repo.cpp` | ≥ 75% | create, findById, createCncProgram, listOperations |

### 4.3. UI (валидация полей)

| Модуль | Файл теста | Покрытие | Ключевые кейсы |
|--------|-----------|----------|----------------|
| `input_forms` | `tests/unit/test_input_forms.cpp` | ≥ 70% | TextInput (пустое, длинное, паттерн), IntegerInput (границы), DoubleInput (NaN/Inf) |
| `wizard_controller` | `tests/unit/test_wizard.cpp` | ≥ 60% | validateCurrentStep, productionProgram, processParams, reset |

---

## 5. Интеграционные тесты

### 5.1. 2D → 3D

| ID | Сценарий | Ожидание |
|----|----------|----------|
| I-2D-1 | JPG простого вала → 3D | Валидный TopoDS_Shape, volume > 0 |
| I-2D-2 | PDF фланца → 3D | Валидный solid с отверстиями |
| I-2D-3 | DXF плиты → 3D | Правильные габариты (±0.5 мм) |
| I-2D-4 | JPG низкого качества → 3D | Warning о распознавании, но результат получен |
| I-2D-5 | Пустой JPG → 3D | success = false, errorMessage заполнен |

### 5.2. 3D → ТП / УП

| ID | Сценарий | Ожидание |
|----|----------|----------|
| I-3D-1 | STEP вала + годовая 10 шт → УП (единичное) | TechDocs отсутствует, УП сформирована |
| I-3D-2 | STEP вала + годовая 10000 шт → ТД + УП | Все карты (МК, ОК, КТП, КЭ), УП |
| I-3D-3 | STEP корпуса + годовая 500 шт → ТД + УП | Корректный маршрут обработки |
| I-3D-4 | STL с broken topology → healing → ТП | Warning, healing успешен, ТП сформирован |
| I-3D-5 | STL с broken topology, healing не удался | success = false, errorMessage |

### 5.3. БД

| ID | Сценарий | Ожидание |
|----|----------|----------|
| I-DB-1 | Создание детали → версии → ТП → УП | Все записи связаны FK |
| I-DB-2 | Повторная регистрация файла (тот же путь + sha256) | Возвращается существующий id |
| I-DB-3 | Регистрация файла: тот же путь, другой sha256 | Ошибка |
| I-DB-4 | Миграции при старте на чистой БД | Все применены, schema_version = 1 |
| I-DB-5 | Повторный запуск миграций | Идемпотентность, изменений нет |
| I-DB-6 | withTransaction с исключением | Откат, соединение возвращено в пул |

### 5.4. REST

| ID | Сценарий | Ожидание |
|----|----------|----------|
| I-REST-1 | POST /details с валидными данными | 201, id в ответе |
| I-REST-2 | POST /details без designation | 400 |
| I-REST-3 | GET /details/{id} | 200, корректный JSON |
| I-REST-4 | GET /details/{несущ. id} | 404 |
| I-REST-5 | POST /tech-processes | 201 |
| I-REST-6 | GET /cnc-programs/{id}/text | 200, Content-Type: text/plain |
| I-REST-7 | Без Bearer-токена | 401 |
| I-REST-8 | POST /validate/gcode с пустой программой | 422, report.valid = false |

### 5.5. gRPC

| ID | Сценарий | Ожидание |
|----|----------|----------|
| I-GRPC-1 | DetailService.Create | ok=true, id в ответе |
| I-GRPC-2 | DetailService.Get с несущ. id | ok=false, error.code=404 |
| I-GRPC-3 | TechProcessService.CreateCnc | ok=true |
| I-GRPC-4 | ValidationService.ValidateGCode | report заполнен |
| I-GRPC-5 | HealthService.Check | ok=true, database="ok" |
| I-GRPC-6 | Запрос без токена | UNAUTHENTICATED |
| I-GRPC-7 | Reflection через grpcurl | Список сервисов доступен |

---

## 6. E2E-тесты

### 6.1. Полный цикл «пользователь → результат»

| ID | Сценарий | Ожидание |
|----|----------|----------|
| E2E-1 | Запуск приложения → загрузка JPG → 3D → ТП → УП → экспорт | Все файлы сформированы, БД содержит запись |
| E2E-2 | Запуск → загрузка STEP → программа выпуска → ТД + УП | Открывается viewer, отображается модель и траектории |
| E2E-3 | Отмена мастера на шаге 3 | Сессия сбрасывается, файлы не созданы |
| E2E-4 | Загрузка некорректного файла | Диалог с ошибкой, сессия не повреждена |
| E2E-5 | Массовое производство (годовая 100000) | Режим «ТД + УП», все карты и УП |

### 6.2. UI/UX-проверки (ручные)

| ID | Проверка | Ожидание |
|----|----------|----------|
| UX-1 | Все горячие клавиши | Ctrl+N/O/S/E/Q работают |
| UX-2 | 3D-viewer: вращение, зум, панорама | Плавно, без задержек |
| UX-3 | Контекстное меню viewer | Все пункты работают |
| UX-4 | Разрешение 1366×768 | Интерфейс не «съезжает» |
| UX-5 | Сообщения об ошибках | Понятны, содержат код |
| UX-6 | Мастер: возврат на шаг назад | Данные сохранены |

---

## 7. Performance-тесты

| ID | Метрика | Целевое значение | Инструмент |
|----|---------|------------------|-----------|
| P-1 | Векторизация JPG 4000×4000 | ≤ 5 с | Google Benchmark |
| P-2 | Построение 3D из 2D (средняя деталь) | ≤ 10 с | Google Benchmark |
| P-3 | Импорт STEP (средний) | ≤ 3 с | Google Benchmark |
| P-4 | Генерация УП (средняя деталь) | ≤ 15 с | Google Benchmark |
| P-5 | Триангуляция модели (10 000 граней) | ≤ 2 с | Google Benchmark |
| P-6 | REST: 1000 запросов GET /details | p95 ≤ 100 мс | wrk / ab |
| P-7 | gRPC: 1000 запросов Get | p95 ≤ 50 мс | ghz |

Результаты фиксируются в `tests/performance/results/` (артефакты CI).

---

## 8. Security-тесты

| ID | Проверка | Ожидание |
|----|----------|----------|
| S-1 | SQL-инъекция в `designation` | Параметризация, инъекция невозможна |
| S-2 | Path traversal `../../etc/passwd` | Валидатор отклоняет |
| S-3 | Нулевой байт в пути | Валидатор отклоняет |
| S-4 | Подмена файла (PNG как .dxf) | Валидатор сигнатур отклоняет |
| S-5 | Слишком большой файл (600 МБ) | Валидатор отклоняет |
| S-6 | Симлинк вместо файла | Валидатор отклоняет |
| S-7 | REST без токена | 401 |
| S-8 | REST с неверным токеном | 401 |
| S-9 | gRPC без токена | UNAUTHENTICATED |
| S-10 | Управляющие символы в JSON | 400 |
| S-11 | DoS через большое тело запроса | 413 (payload too large) |
| S-12 | Пароль в логах | Маскируется (`password=***`) |

---

## 9. Crash-тесты

| ID | Сценарий | Ожидание |
|----|----------|----------|
| C-1 | Обрыв соединения с БД во время транзакции | Откат, приложение не падает |
| C-2 | Убийство PostgreSQL во время запроса | Ошибка → сообщение пользователю |
| C-3 | Обрезанный PDF | Ошибка импорта, без segfault |
| C-4 | Некорректный STEP | Ошибка импорта, без segfault |
| C-5 | Пустой STL | Ошибка, без segfault |
| C-6 | OpenCASCADE-исключение в build | Перехват, success=false |
| C-7 | Запись в readonly каталог | Ошибка с понятным сообщением |
| C-8 | Заполнение диска | Ошибка, файл не повреждён |
| C-9 | Ctrl+C в CLI / закрытие окна во время операции | Graceful shutdown |

---

## 10. Автоматизация и CI/CD

### 10.1. Конвейер
