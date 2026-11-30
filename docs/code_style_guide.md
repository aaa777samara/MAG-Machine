# Стандарты кода проекта TP3D

**Документ:** `code_style_guide.md`  
**Версия:** 1.0  
**Статус:** утверждён  
**Область действия:** все исходники в `src/`, `tests/`, `scripts/`  
**Связанные документы:** `final_TZ.md`, `architecture.md`, `test_plan.md`, `security_audit.md`

---

## 1. Общие принципы

### 1.1. Философия

- **Читаемость важнее краткости.** Код читается в 10 раз чаще, чем пишется.
- **Явное лучше неявного.** Никаких «магических» преобразований и глобальных состояний.
- **Одна ответственность на модуль.** Каждый класс/функция делает одно.
- **Ошибки обрабатываются, а не игнорируются.** Все исключения перехватываются и обрабатываются явно.
- **Безопасность по умолчанию.** Параметризация SQL, валидация входа, минимум привилегий.

### 1.2. Обязательные инструменты

| Инструмент | Назначение | Конфигурация |
|-----------|-----------|--------------|
| `clang-format` | Форматирование | `.clang-format` в корне |
| `clang-tidy` | Статический анализ | `.clang-tidy` в корне |
| `cppcheck` | Дополнительный анализ | в CI |
| `gcovr` | Покрытие тестами | `--fail-under-line 70` |

Все три обязательны в CI. MR не мержится при падении любого из них.

---

## 2. Языковой стандарт

### 2.1. C++

- **Стандарт:** C++17.
- **Расширения компилятора:** запрещены (`-std=c++17 -pedantic-errors`).
- **Запрещённые конструкции:** `using namespace std;` в заголовках, `#include <bits/stdc++.h>`, `goto`, `register`, `volatile` без обоснования.
- **Обязательные флаги компиляции:** `-Wall -Wextra -Wpedantic -Werror` (для GCC/Clang), `/W4 /WX` (для MSVC).

### 2.2. Qt

- Qt 6 Widgets.
- Строки UI — только через `tr("...")`.
- Сигналы/слоты — новый синтаксис (`connect(obj, &Class::signal, ...)`).
- Умные указатели Qt (`QScopedPointer`, `QSharedPointer`) — только там, где есть родительский объект; в остальных случаях `std::unique_ptr`.

### 2.3. Python (для скриптов CI)

- Python 3.10+.
- Стандарт: PEP 8.
- Линтер: `ruff`.
- Типизация: `mypy --strict` для новых скриптов.

---

## 3. Именование

### 3.1. Общие правила

| Сущность | Стиль | Пример |
|----------|-------|--------|
| Namespace | `snake_case` | `tp3d::core::geometry` |
| Класс / struct | `PascalCase` | `GeometryEngine`, `ModelBuilder` |
| Функция / метод | `camelCase` | `boundingBox()`, `detectFormat()` |
| Переменная | `camelCase` | `fileSize`, `toolNumber` |
| Константа | `kPascalCase` или `UPPER_SNAKE` | `kMaxFileSize`, `MAX_RETRIES` |
| Член класса | `camelCase_` (с подчёркиванием) | `engine_`, `poolSize_` |
| Макрос | `UPPER_SNAKE` | `TP3D_VERSION` |
| Enum class | `PascalCase` | `ProductionType::Single` |
| Параметр шаблона | `PascalCase` | `template <typename ValueType>` |
| Файл (заголовок) | `snake_case.h` | `geometry_engine.h` |
| Файл (исходник) | `snake_case.cpp` | `geometry_engine.cpp` |
| Тест | `test_<module>.cpp` | `test_validator.cpp` |

### 3.2. Специальные случаи

- **Аббревиатуры:** `sql`, `api`, `url`, `id` — в нижнем регистре (`parseId`, не `parseID`; `sqlState`, не `SQLState`).
- **Булевы переменные:** префикс `is`, `has`, `can`, `should`, `enable` (`isValid`, `hasError`, `canGenerate`).
- **Методы-геттеры:** без `get` (`value()`, не `getValue()`), кроме случаев, когда имя конфликтует (`getRecvInitialMetadata` — API сторонней библиотеки).
- **Методы-сеттеры:** с `set` (`setValue()`, `setDisplayMode()`).
- **Приватные методы:** без подчёркивания в имени, но в `private:`-секции.
- **Единицы измерения в именах:** суффикс `Mm`, `Px`, `Min`, `Sec` (`depthMm`, `widthPx`, `timeoutSec`).

### 3.3. Запрещённые имена

- Однобуквенные переменные, кроме счётчиков циклов (`i`, `j`, `k`) и координат (`x`, `y`, `z`).
- Имена, конфликтующие с зарезервированными (`class`, `new`, `delete`, `template`).
- Транслит (`polzovatel`, `nazvanie`) — только английский.
- Сокращения без общепринятого смысла (`tmp1`, `data2`, `val`).

---

## 4. Форматирование

### 4.1. Базовые правила

Конфигурация — `.clang-format` в корне проекта.

```yaml
# .clang-format
BasedOnStyle: Google
Language: Cpp
Standard: c++17
IndentWidth: 4
TabWidth: 4
UseTab: Never
ColumnLimit: 100
AccessModifierOffset: -4
AlignAfterOpenBracket: Align
AllowShortFunctionsOnASingleLine: Inline
AllowShortIfStatementsOnASingleLine: Never
AllowShortLoopsOnASingleLine: false
BreakBeforeBraces: Attach
ConstructorInitializerIndentWidth: 4
ContinuationIndentWidth: 4
DerivePointerAlignment: false
PointerAlignment: Left
SortIncludes: CaseInsensitive
IncludeBlocks: Regroup
IncludeCategories:
  - Regex: '^<.*>'       # системные
    Priority: 1
  - Regex: '^<Q.*>'      # Qt
    Priority: 2
  - Regex: '^<opencv.*>'
    Priority: 3
  - Regex: '^".*"'       # локальные
    Priority: 4
NamespaceIndentation: None
ReflowComments: true
SpacesBeforeTrailingComments: 2