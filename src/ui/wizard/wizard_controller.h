// src/ui/wizard/wizard_controller.h
// Пошаговый мастер: программа выпуска → источник → режим → параметры → сводка.
// Контролируемые аспекты качества: UI/UX, эргономика.
//
// Принципы:
//   - мастер не работает с ядром напрямую: собирает данные и эмитит сигналы;
//   - логика оркестрации — в MainWindow;
//   - все строки — через tr() (готово к локализации);
//   - копирование запрещено (QObject-наследник).

#pragma once

#include <QWidget>
#include <QString>

#include <memory>

#include "../../core/tech_process/process_generator.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QStackedWidget;

namespace tp3d::ui {

/// Пошаговый мастер формирования ТД и УП.
///
/// Пять шагов:
///   1. Программа выпуска (деталь, материал, объёмы, заказ).
///   2. Исходные данные (тип носителя, файл).
///   3. Режим формирования (ТД / УП / оба / авто).
///   4. Параметры (каталог вывода, стойка ЧПУ, опции комплекта).
///   5. Сводка и запуск генерации.
///
/// Мастер только собирает данные; оркестрация пайплайна — в MainWindow.
class WizardController : public QWidget {
    Q_OBJECT

public:
    explicit WizardController(QWidget* parent = nullptr);
    ~WizardController() override;

    WizardController(const WizardController&)            = delete;
    WizardController& operator=(const WizardController&) = delete;

    // -----------------------------------------------------------------
    // Данные, собираемые мастером
    // -----------------------------------------------------------------

    /// Программа выпуска по данным шага 1.
    /// @return Структура с заполненными полями; batchRatio — вычисляется.
    tech_process::ProductionProgram productionProgram() const;

    /// Параметры генерации по данным шагов 3–4.
    /// @return Структура ProcessParams с output, cncPostProcessor,
    ///         outputDir, опциями комплекта.
    tech_process::ProcessParams processParams() const;

    // -----------------------------------------------------------------
    // Внешнее управление
    // -----------------------------------------------------------------

    /// Сбросить мастер в исходное состояние (шаг 1, пустые поля).
    void reset();

    /// Установить признак готовности модели.
    /// Вызывается из MainWindow при успешном импорте/построении.
    /// Влияет на доступность кнопки «Сформировать».
    void setShapeAvailable(bool available);

signals:
    /// Пользователь выбрал файл (сигнал эмитится до загрузки).
    /// @param path Путь к выбранному файлу (может быть пустым — отмена).
    void fileLoaded(const QString& path);

    /// Пользователь нажал «Сформировать» на шаге 5.
    void generateRequested();

    /// Пользователь нажал «Отмена».
    void cancelRequested();

private slots:
    // -----------------------------------------------------------------
    // Навигация
    // -----------------------------------------------------------------

    void onNextClicked();      ///< «Далее →».
    void onBackClicked();      ///< «← Назад».
    void onCancelClicked();    ///< «Отмена».

    // -----------------------------------------------------------------
    // Ввод данных
    // -----------------------------------------------------------------

    void onBrowseFileClicked();  ///< «Обзор...» на шаге 2.

    /// Смена текущего шага стека.
    void onStepChanged(int index);

private:
    // -----------------------------------------------------------------
    // Шаги мастера
    // -----------------------------------------------------------------

    enum Step {
        StepProgram = 0,   ///< Программа выпуска.
        StepSource,        ///< Тип носителя и файл.
        StepMode,          ///< Режим: ТД / УП / оба.
        StepParams,        ///< Параметры генерации.
        StepSummary,       ///< Сводка и запуск.
        StepCount          ///< Общее число шагов (5).
    };

    // -----------------------------------------------------------------
    // Настройка UI
    // -----------------------------------------------------------------

    void setupUi();
    void setupNavigation();

    void setupPageProgram();
    void setupPageSource();
    void setupPageMode();
    void setupPageParams();
    void setupPageSummary();

    // -----------------------------------------------------------------
    // Обновление UI
    // -----------------------------------------------------------------

    /// Доступность кнопок «Назад» / «Далее» / «Сформировать».
    void updateNavigationState();

    /// Перестроить HTML-сводку на шаге 5.
    void refreshSummary();

    // -----------------------------------------------------------------
    // Валидация
    // -----------------------------------------------------------------

    /// Проверка данных текущего шага.
    /// @param error Текст ошибки для QMessageBox (при false).
    /// @return true, если можно перейти на следующий шаг.
    bool validateCurrentStep(QString& error) const;

    // -----------------------------------------------------------------
    // UI-компоненты
    // -----------------------------------------------------------------

    QStackedWidget* stack_{nullptr};       ///< Стек страниц мастера.
    QLabel*         titleLabel_{nullptr};  ///< «Мастер формирования ТД и УП».
    QLabel*         stepLabel_{nullptr};   ///< «Шаг N из 5».

    QPushButton* backBtn_{nullptr};        ///< «← Назад».
    QPushButton* nextBtn_{nullptr};        ///< «Далее →».
    QPushButton* cancelBtn_{nullptr};      ///< «Отмена».
    QPushButton* generateBtn_{nullptr};    ///< «Сформировать».

    // ---- Шаг 1: программа выпуска ----
    QLineEdit*  detailNameEdit_{nullptr};   ///< Наименование детали.
    QLineEdit*  designationEdit_{nullptr};  ///< Обозначение по ЕСКД.
    QLineEdit*  materialEdit_{nullptr};     ///< Марка материала.
    QComboBox*  workpieceCombo_{nullptr};   ///< Вид заготовки.
    QSpinBox*   annualVolumeSpin_{nullptr}; ///< Годовая программа, шт/год.
    QSpinBox*   batchSizeSpin_{nullptr};    ///< Размер партии, шт.
    QLineEdit*  orderEdit_{nullptr};        ///< Номер заказа / партии.

    // ---- Шаг 2: источник ----
    QComboBox*   sourceTypeCombo_{nullptr}; ///< 2D-чертёж / 3D-модель.
    QLineEdit*   filePathEdit_{nullptr};    ///< Путь к выбранному файлу.
    QPushButton* browseBtn_{nullptr};       ///< «Обзор...».

    // ---- Шаг 3: режим ----
    QComboBox*  outputModeCombo_{nullptr};  ///< OutputKind (авто / УП / ТД / оба).

    // ---- Шаг 4: параметры ----
    QLineEdit*   outputDirEdit_{nullptr};     ///< Каталог вывода.
    QPushButton* outputDirBtn_{nullptr};      ///< «Выбрать...» каталог.
    QComboBox*   controllerCombo_{nullptr};   ///< Fanuc / Siemens / Haas.
    QCheckBox*   includeSketchesChk_{nullptr};///< Включить КЭ.
    QCheckBox*   includeControlChk_{nullptr}; ///< Включить КК.
    QCheckBox*   highSpeedChk_{nullptr};      ///< Использовать G05.

    // ---- Шаг 5: сводка ----
    QLabel* summaryLabel_{nullptr};         ///< HTML-сводка параметров.

    // -----------------------------------------------------------------
    // Состояние
    // -----------------------------------------------------------------

    int     currentStep_{StepProgram};  ///< Текущий шаг (0..4).
    bool    shapeAvailable_{false};     ///< Модель готова (установлена извне).
    QString loadedFilePath_;            ///< Путь к выбранному файлу.
};

} // namespace tp3d::ui