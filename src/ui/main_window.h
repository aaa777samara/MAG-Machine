// src/ui/main_window.h
// Главное окно приложения TP3D.
// Контролируемые аспекты качества: UI/UX, интеграция, эргономика.
//
// Принципы:
//   - связка UI и ядра: сигналы мастера → вызовы ядра → обновление viewer;
//   - длительные операции — через QProgressDialog (не блокируем UI);
//   - вся валидация — через Validator (единая точка, ADR-6);
//   - ошибки пользователю показываются с кодом и понятным текстом.

#pragma once

#include <QMainWindow>
#include <QString>

#include <memory>
#include <optional>

#include <TopoDS_Shape.hxx>

class QAction;
class QLabel;

namespace tp3d::db {
class DbManager;
class DetailRepo;
class TechProcessRepo;
}

namespace tp3d::validation {
struct ValidationReport;
}

namespace tp3d::ui {

class WizardController;
class Viewer3D;

/// Главное окно приложения TP3D.
///
/// Отвечает за:
///   - меню, статус-бар, горячие клавиши;
///   - оркестрацию пайплайна (файл → 3D → ТП/УП → экспорт);
///   - отображение модели и траекторий в 3D-viewer;
///   - показ отчётов валидации и ошибок;
///   - взаимодействие с БД через репозитории (сохранение результатов).
///
/// Мастер (WizardController) собирает данные и эмитит сигналы;
/// MainWindow на них реагирует. Прямых вызовов ядра из UI-компонентов нет.
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    /// @param db              Менеджер БД (для сохранения результатов).
    /// @param detailRepo      Репозиторий деталей и версий.
    /// @param techProcessRepo Репозиторий ТП и УП.
    /// @param parent          Родительский виджет Qt.
    explicit MainWindow(db::DbManager&        db,
                        db::DetailRepo&       detailRepo,
                        db::TechProcessRepo&  techProcessRepo,
                        QWidget* parent = nullptr);
    ~MainWindow() override;

    MainWindow(const MainWindow&)            = delete;
    MainWindow& operator=(const MainWindow&) = delete;

private slots:
    // -----------------------------------------------------------------
    // Меню «Файл»
    // -----------------------------------------------------------------

    void onNewProject();
    void onOpenFile();
    void onSaveProject();
    void onExportResults();

    // -----------------------------------------------------------------
    // Меню «Вид» / «Справка»
    // -----------------------------------------------------------------

    void onResetCamera();
    void onFitToView();
    void onToggleTheme();
    void onShowLogs();
    void onShowAbout();

    // -----------------------------------------------------------------
    // Реакции мастера
    // -----------------------------------------------------------------

    /// Пользователь выбрал файл — запускаем импорт/построение.
    void onFileLoaded(const QString& path);

    /// Модель готова (после импорта или построения) — обновляем viewer.
    void onShapeReady(const TopoDS_Shape& shape);

    /// Пользователь нажал «Сформировать» — генерируем ТД/УП и сохраняем.
    void onGenerateRequested();

    /// Пользователь нажал «Отмена» — сбрасываем сессию.
    void onCancelRequested();

private:
    // -----------------------------------------------------------------
    // Настройка UI
    // -----------------------------------------------------------------

    void setupUi();
    void setupMenu();
    void setupStatusBar();
    void setupConnections();
    void setupShortcuts();

    // -----------------------------------------------------------------
    // Пайплайн обработки
    // -----------------------------------------------------------------

    /// Загрузка и обработка входного файла.
    /// Определяет формат, вызывает Import2D + ModelBuilder или Import3D.
    /// @return true, если модель получена.
    bool loadAndBuildShape(const QString& path);

    /// Генерация ТД и/или УП, сохранение в БД.
    /// @return true при успехе.
    bool generateAndPersist();

    /// Сохранение модели и метаданных в БД (detail_versions).
    /// @return ID созданной версии или 0 при ошибке.
    std::int64_t persistDetailVersion(const TopoDS_Shape& shape);

    /// Сохранение ТД и УП в БД (tech_processes, cnc_programs).
    bool persistResults(const class tech_process::ProcessResult& procResult,
                        const class cnc::UpResult& upResult,
                        std::int64_t detailVersionId);

    // -----------------------------------------------------------------
    // Состояние и обновление UI
    // -----------------------------------------------------------------

    /// Обновление доступности действий в меню и кнопок навигации.
    void updateActionsForState();

    /// Отображение отчёта валидации в диалоге.
    void showValidationReport(const validation::ValidationReport& report,
                              const QString& title);

    /// Показ критической ошибки с понятным текстом.
    void showError(const QString& title, const QString& message);

    /// Обновление заголовка окна (имя файла, режим).
    void updateWindowTitle();

    // -----------------------------------------------------------------
    // Состояние сессии
    // -----------------------------------------------------------------

    /// Данные текущей сессии.
    struct SessionState {
        QString                     sourcePath;         ///< Путь к входному файлу.
        std::optional<TopoDS_Shape> shape;              ///< Построенная модель.
        std::int64_t                detailId{0};        ///< ID детали в БД.
        std::int64_t                detailVersionId{0}; ///< ID версии в БД.
        std::int64_t                mediaFileId{0};     ///< ID файла-носителя.
        bool                        hasTechDocs{false}; ///< Сформированы ТД.
        bool                        hasCncProgram{false};///< Сформирована УП.
        QString                     outputDir;          ///< Каталог вывода.

        // Метаданные для сохранения в БД (простые типы).
        std::string                 buildMethod;        ///< extrude / revolve / imported.
        bool                        isValid{false};     ///< BRepCheck пройден.
        bool                        healed{false};      ///< Healing применялся.
        double                      volumeMm3{0.0};     ///< Объём, мм³.
        double                      areaMm2{0.0};       ///< Площадь, мм².
        std::string                 boundingBoxJson;    ///< {xMin,yMin,zMin,xMax,yMax,zMax}.
        std::vector<std::string>    warnings;           ///< Замечания импорта/построения.
    };


    // -----------------------------------------------------------------
    // Ссылки на сервисы ядра
    // -----------------------------------------------------------------

    db::DbManager&       db_;
    db::DetailRepo&      detailRepo_;
    db::TechProcessRepo& techProcessRepo_;

    // -----------------------------------------------------------------
    // UI-компоненты
    // -----------------------------------------------------------------

    std::unique_ptr<WizardController> wizard_;   ///< Пошаговый мастер.
    Viewer3D*                         viewer_{nullptr};  ///< 3D-viewer.

    // -----------------------------------------------------------------
    // Действия меню
    // -----------------------------------------------------------------

    QAction* actNew_{nullptr};      ///< Новый проект (Ctrl+N).
    QAction* actOpen_{nullptr};     ///< Открыть файл (Ctrl+O).
    QAction* actSave_{nullptr};     ///< Сохранить проект (Ctrl+S).
    QAction* actExport_{nullptr};   ///< Экспорт результатов (Ctrl+E).
    QAction* actExit_{nullptr};     ///< Выход (Ctrl+Q).
    QAction* actResetView_{nullptr};///< Сбросить камеру (Home).
    QAction* actFitView_{nullptr};  ///< Вписать в окно (F).
    QAction* actToggleTheme_{nullptr}; ///< Переключить тему.
    QAction* actShowLogs_{nullptr}; ///< Показать логи.
    QAction* actAbout_{nullptr};    ///< О программе.
};

} // namespace tp3d::ui