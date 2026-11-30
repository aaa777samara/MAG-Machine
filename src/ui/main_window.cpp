// src/ui/main_window.cpp
// Главное окно TP3D: пошаговый мастер, связка модулей ядра, работа с БД.
// Контролируемые аспекты качества: UI/UX, интеграция, эргономика.

#include "main_window.h"
#include "wizard/wizard_controller.h"
#include "viewer/3d_viewer.h"

#include <QAction>
#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QProgressDialog>
#include <QSettings>
#include <QStatusBar>
#include <QTextStream>
#include <QVBoxLayout>
#include <QWidget>

#include <exception>
#include <filesystem>
#include <fstream>
#include <sstream>

// Модули ядра.
#include "../core/import/import_2d.h"
#include "../core/import/import_3d.h"
#include "../core/modeling/model_builder.h"
#include "../core/tech_process/process_generator.h"
#include "../core/cnc/up_generator.h"
#include "../core/validation/validator.h"

// Слой БД.
#include "../db/db_manager.h"
#include "../db/repositories/detail_repo.h"
#include "../db/repositories/tech_process_repo.h"

namespace tp3d::ui {

using validation::ValidationReport;
using validation::Severity;
using tech_process::ProductionProgram;
using tech_process::ProcessParams;
using tech_process::ProcessResult;
using tech_process::OutputKind;
using cnc::UpParams;
using cnc::UpResult;

// =====================================================================
// Внутренние утилиты
// =====================================================================

namespace {

// Вычисление SHA-256 файла через QCryptographicHash.
// Файл читается блоками по 1 МБ.
std::string sha256OfFile(const QString& path, std::string& error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        error = "Не удалось открыть файл для чтения.";
        return {};
    }

    QCryptographicHash hasher(QCryptographicHash::Sha256);
    constexpr qint64 kChunk = 1024 * 1024;
    while (!f.atEnd()) {
        const QByteArray chunk = f.read(kChunk);
        if (chunk.isEmpty() && !f.atEnd()) {
            error = "Ошибка чтения файла.";
            return {};
        }
        hasher.addData(chunk);
    }
    f.close();

    return hasher.result().toHex().toStdString();
}

// Формат размера файла — для диалогов.
QString humanSize(std::uintmax_t bytes) {
    const double kb = static_cast<double>(bytes) / 1024.0;
    if (kb < 1024.0) return QString::number(kb, 'f', 1) + " КБ";
    const double mb = kb / 1024.0;
    if (mb < 1024.0) return QString::number(mb, 'f', 2) + " МБ";
    return QString::number(mb / 1024.0, 'f', 2) + " ГБ";
}

// Сериализация bbox в JSON.
std::string bboxToJson(const geometry::BoundingBox& b) {
    std::ostringstream oss;
    oss << "{"
        << "\"xMin\":" << b.xMin << ","
        << "\"yMin\":" << b.yMin << ","
        << "\"zMin\":" << b.zMin << ","
        << "\"xMax\":" << b.xMax << ","
        << "\"yMax\":" << b.yMax << ","
        << "\"zMax\":" << b.zMax
        << "}";
    return oss.str();
}

// Сериализация списка операций в JSON.
std::string operationsToJson(const std::vector<tech_process::Operation>& ops) {
    std::ostringstream oss;
    oss << "[";
    for (std::size_t i = 0; i < ops.size(); ++i) {
        if (i) oss << ",";
        const auto& op = ops[i];
        oss << "{"
            << "\"number\":" << op.number << ","
            << "\"code\":\"" << op.code << "\","
            << "\"name\":\"" << op.name << "\","
            << "\"equipment\":\"" << op.equipment << "\","
            << "\"tooling\":\"" << op.tooling << "\""
            << "}";
    }
    oss << "]";
    return oss.str();
}

// Сериализация операций УП в JSON.
std::string upOperationsToJson(const std::vector<cnc::MachiningOperation>& ops) {
    std::ostringstream oss;
    oss << "[";
    for (std::size_t i = 0; i < ops.size(); ++i) {
        if (i) oss << ",";
        const auto& op = ops[i];
        oss << "{"
            << "\"index\":"     << op.index << ","
            << "\"toolNumber\":" << op.tool.number << ","
            << "\"toolName\":\"" << op.tool.name << "\","
            << "\"spindleRpm\":" << op.cutting.spindleRpm << ","
            << "\"feedMmPerMin\":" << op.cutting.feedMmPerMin
            << "}";
    }
    oss << "]";
    return oss.str();
}

// Сериализация warnings в JSON-массив.
std::string warningsToJson(const std::vector<std::string>& warnings) {
    std::string out = "[";
    for (std::size_t i = 0; i < warnings.size(); ++i) {
        if (i) out += ",";
        out += "\"";
        for (char c : warnings[i]) {
            if (c == '"'  || c == '\\') out += '\\';
            if (c == '\n') { out += "\\n"; continue; }
            if (c == '\r') { out += "\\r"; continue; }
            if (c == '\t') { out += "\\t"; continue; }
            out += c;
        }
        out += "\"";
    }
    out += "]";
    return out;
}

// Проверка: относится ли расширение к 2D-форматам.
bool is2DFormat(const std::string& ext) {
    return ext == ".jpg"  || ext == ".jpeg" ||
           ext == ".pdf"  || ext == ".dxf";
}

// Проверка: относится ли расширение к 3D-форматам.
bool is3DFormat(const std::string& ext) {
    return ext == ".step" || ext == ".stp" || ext == ".stl" ||
           ext == ".iges" || ext == ".igs";
}

} // namespace

// =====================================================================
// Конструктор / деструктор
// =====================================================================

MainWindow::MainWindow(db::DbManager&        db,
                       db::DetailRepo&       detailRepo,
                       db::TechProcessRepo&  techProcessRepo,
                       QWidget* parent)
    : QMainWindow(parent),
      db_(db),
      detailRepo_(detailRepo),
      techProcessRepo_(techProcessRepo) {

    setWindowTitle(tr("TP3D — Технология изготовления объемных деталей"));
    resize(1400, 900);

    setupUi();
    setupMenu();
    setupStatusBar();
    setupConnections();
    setupShortcuts();
    updateActionsForState();
    updateWindowTitle();

    qInfo() << "MainWindow создан.";
}

MainWindow::~MainWindow() = default;

// =====================================================================
// Настройка UI
// =====================================================================

void MainWindow::setupUi() {
    auto* central = new QWidget(this);
    auto* layout  = new QVBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);

    viewer_ = new Viewer3D(central);
    viewer_->setMinimumHeight(400);
    layout->addWidget(viewer_, /*stretch*/ 1);

    wizard_ = std::make_unique<WizardController>(central);
    layout->addWidget(wizard_.get(), /*stretch*/ 0);

    setCentralWidget(central);
}

void MainWindow::setupMenu() {
    // ---- Файл ----
    auto* fileMenu = menuBar()->addMenu(tr("&Файл"));

    actNew_ = fileMenu->addAction(tr("&Новый проект"));
    actNew_->setShortcut(QKeySequence::New);

    actOpen_ = fileMenu->addAction(tr("&Открыть файл..."));
    actOpen_->setShortcut(QKeySequence::Open);

    fileMenu->addSeparator();

    actSave_ = fileMenu->addAction(tr("&Сохранить проект..."));
    actSave_->setShortcut(QKeySequence::Save);

    actExport_ = fileMenu->addAction(tr("&Экспорт результатов..."));
    actExport_->setShortcut(QKeySequence("Ctrl+E"));

    fileMenu->addSeparator();

    actExit_ = fileMenu->addAction(tr("В&ыход"));
    actExit_->setShortcut(QKeySequence::Quit);

    // ---- Вид ----
    auto* viewMenu = menuBar()->addMenu(tr("&Вид"));

    actResetView_ = viewMenu->addAction(tr("Сбросить камеру"));
    actResetView_->setShortcut(QKeySequence(Qt::Key_Home));

    actFitView_ = viewMenu->addAction(tr("Вписать в окно"));
    actFitView_->setShortcut(QKeySequence(Qt::Key_F));

    viewMenu->addSeparator();

    actToggleTheme_ = viewMenu->addAction(tr("Переключить тему"));

    // ---- Справка ----
    auto* helpMenu = menuBar()->addMenu(tr("&Справка"));

    actShowLogs_ = helpMenu->addAction(tr("Показать &логи..."));

    actAbout_ = helpMenu->addAction(tr("О &программе"));

    // ---- Связи ----
    connect(actNew_,        &QAction::triggered, this, &MainWindow::onNewProject);
    connect(actOpen_,       &QAction::triggered, this, &MainWindow::onOpenFile);
    connect(actSave_,       &QAction::triggered, this, &MainWindow::onSaveProject);
    connect(actExport_,     &QAction::triggered, this, &MainWindow::onExportResults);
    connect(actExit_,       &QAction::triggered, this, &QWidget::close);

    connect(actResetView_,  &QAction::triggered, this, &MainWindow::onResetCamera);
    connect(actFitView_,    &QAction::triggered, this, &MainWindow::onFitToView);
    connect(actToggleTheme_,&QAction::triggered, this, &MainWindow::onToggleTheme);

    connect(actShowLogs_,   &QAction::triggered, this, &MainWindow::onShowLogs);
    connect(actAbout_,      &QAction::triggered, this, &MainWindow::onShowAbout);
}

void MainWindow::setupStatusBar() {
    statusBar()->showMessage(
        tr("Готов. Загрузите файл или создайте новый проект."));
}

void MainWindow::setupConnections() {
    connect(wizard_.get(), &WizardController::fileLoaded,
            this, &MainWindow::onFileLoaded);
    connect(wizard_.get(), &WizardController::generateRequested,
            this, &MainWindow::onGenerateRequested);
    connect(wizard_.get(), &WizardController::cancelRequested,
            this, &MainWindow::onCancelRequested);
    // shapeReady сейчас не эмитится мастером, но сигнал оставлен
    // для будущего расширения (например, для предпросмотра из UI).
}

void MainWindow::setupShortcuts() {
    // Горячие клавиши заданы через QAction::setShortcut
    // в setupMenu() — здесь только те, что не привязаны к меню.
    // (Пусто — при необходимости добавляем.)
}

// =====================================================================
// Обновление UI
// =====================================================================

void MainWindow::updateActionsForState() {
    const bool hasShape = state_.shape.has_value();

    actSave_  ->setEnabled(hasShape);
    actExport_->setEnabled(state_.hasTechDocs || state_.hasCncProgram);
    actResetView_->setEnabled(hasShape);
    actFitView_  ->setEnabled(hasShape);

    if (wizard_) wizard_->setShapeAvailable(hasShape);
}

void MainWindow::updateWindowTitle() {
    QString title = tr("TP3D — Технология изготовления объемных деталей");

    if (!state_.sourcePath.isEmpty()) {
        const QFileInfo fi(state_.sourcePath);
        title = tr("%1 — %2").arg(fi.fileName(), title);
    }
    if (state_.hasTechDocs)   title += tr(" [ТД]");
    if (state_.hasCncProgram) title += tr(" [УП]");

    setWindowTitle(title);
}

// =====================================================================
// Слоты меню «Файл»
// =====================================================================

void MainWindow::onNewProject() {
    state_ = SessionState{};

    if (viewer_) viewer_->clear();
    if (wizard_) wizard_->reset();

    statusBar()->showMessage(tr("Новый проект создан."));
    updateActionsForState();
    updateWindowTitle();
}

void MainWindow::onOpenFile() {
    const QString path = QFileDialog::getOpenFileName(
        this,
        tr("Открыть файл детали"),
        QString(),
        tr("Все поддерживаемые (*.jpg *.jpeg *.pdf *.dxf "
           "*.step *.stp *.stl *.iges *.igs);;"
           "2D-чертежи (*.jpg *.jpeg *.pdf *.dxf);;"
           "3D-модели (*.step *.stp *.stl *.iges *.igs);;"
           "Все файлы (*.*)"));

    if (path.isEmpty()) return;
    onFileLoaded(path);
}

void MainWindow::onSaveProject() {
    if (!state_.shape.has_value()) {
        QMessageBox::information(this, tr("Сохранение проекта"),
                                 tr("Нет данных для сохранения."));
        return;
    }

    const QString path = QFileDialog::getSaveFileName(
        this, tr("Сохранить проект"), QString(),
        tr("Проект TP3D (*.tp3d)"));
    if (path.isEmpty()) return;

    std::ofstream f(path.toStdString(), std::ios::trunc);
    if (!f) {
        showError(tr("Ошибка сохранения"),
                  tr("Не удалось открыть файл для записи."));
        return;
    }

    f << "TP3D-PROJECT 1\n";
    f << "source=" << state_.sourcePath.toStdString() << "\n";
    f << "output=" << state_.outputDir.toStdString()  << "\n";
    f << "detailId="        << state_.detailId        << "\n";
    f << "detailVersionId=" << state_.detailVersionId << "\n";
    f << "hasTechDocs="   << (state_.hasTechDocs   ? "1" : "0") << "\n";
    f << "hasCncProgram=" << (state_.hasCncProgram ? "1" : "0") << "\n";
    f << "buildMethod=" << state_.buildMethod << "\n";
    f << "isValid="     << (state_.isValid  ? "1" : "0") << "\n";
    f << "healed="      << (state_.healed   ? "1" : "0") << "\n";
    f << "volumeMm3="   << state_.volumeMm3 << "\n";
    f << "areaMm2="     << state_.areaMm2   << "\n";

    statusBar()->showMessage(tr("Проект сохранён: %1").arg(path), 5000);
}

void MainWindow::onExportResults() {
    if (!state_.hasTechDocs && !state_.hasCncProgram) {
        QMessageBox::information(this, tr("Экспорт"),
                                 tr("Нет сформированных результатов."));
        return;
    }

    const QString dir = QFileDialog::getExistingDirectory(
        this, tr("Каталог для экспорта"), state_.outputDir);
    if (dir.isEmpty()) return;

    state_.outputDir = dir;
    statusBar()->showMessage(tr("Каталог экспорта: %1").arg(dir), 5000);
}

// =====================================================================
// Слоты меню «Вид» / «Справка»
// =====================================================================

void MainWindow::onResetCamera() {
    if (viewer_) viewer_->resetCamera();
}

void MainWindow::onFitToView() {
    if (viewer_) viewer_->fitToView();
}

void MainWindow::onToggleTheme() {
    QSettings settings;
    const bool dark = settings.value("ui/darkTheme", false).toBool();
    const bool next = !dark;
    settings.setValue("ui/darkTheme", next);

    if (next) {
        qApp->setStyleSheet(
            "QMainWindow { background: #1e1e1e; color: #e0e0e0; }"
            "QWidget { background: #1e1e1e; color: #e0e0e0; }"
            "QLineEdit, QSpinBox, QComboBox, QDoubleSpinBox {"
            "  background: #252526; color: #e0e0e0;"
            "  border: 1px solid #3c3c3c;"
            "}");
    } else {
        qApp->setStyleSheet(QString());
    }
    statusBar()->showMessage(next ? tr("Тёмная тема включена.")
                                  : tr("Светлая тема включена."), 3000);
}

void MainWindow::onShowLogs() {
    const QString logPath = QDir(
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation))
        .filePath("tp3d.log");

    QMessageBox::information(
        this, tr("Логи"),
        tr("Файл логов:\n%1").arg(logPath));
}

void MainWindow::onShowAbout() {
    QMessageBox::about(
        this,
        tr("О программе TP3D"),
        tr("<b>TP3D</b> — программно-технологический комплекс<br>"
           "«Разработка технологии изготовления объемных деталей "
           "механической обработкой».<br><br>"
           "Версия 0.1.0 (MVP)<br>"
           "Сборка: Qt 6 / OpenCASCADE / PostgreSQL."));
}

// =====================================================================
// Загрузка и построение модели
// =====================================================================

void MainWindow::onFileLoaded(const QString& path) {
    if (path.isEmpty()) return;

    state_.sourcePath = path;
    statusBar()->showMessage(tr("Загрузка: %1").arg(path));

    // 1. Валидация файла.
    validation::Validator validator;
    const auto fileReport = validator.validateFile(path.toStdString());
    if (fileReport.hasErrors()) {
        showValidationReport(fileReport, tr("Ошибка входного файла"));
        statusBar()->showMessage(tr("Файл не прошёл валидацию."), 5000);
        return;
    }
    if (!fileReport.issues.empty()) {
        showValidationReport(fileReport, tr("Замечания к файлу"));
    }

    // 2. Загрузка и построение.
    QProgressDialog progress(tr("Обработка файла..."), tr("Отмена"),
                             0, 0, this);
    progress.setWindowModality(Qt::WindowModal);
    progress.show();
    QApplication::processEvents();

    const bool ok = loadAndBuildShape(path);
    progress.close();

    if (!ok) {
        statusBar()->showMessage(tr("Не удалось построить модель."), 5000);
        return;
    }

    onShapeReady(*state_.shape);
}

bool MainWindow::loadAndBuildShape(const QString& path) {
    namespace fs = std::filesystem;

    std::string ext = fs::path(path.toStdString()).extension().string();
    for (auto& c : ext) c = static_cast<char>(std::tolower(c));

    try {
        if (is2DFormat(ext)) {
            // ---- 2D → 3D ----
            import2d::Import2D importer;
            auto r = importer.load(path.toStdString());
            if (!r.success) {
                showError(tr("Ошибка импорта 2D"),
                          QString::fromStdString(r.errorMessage));
                return false;
            }
            for (const auto& w : r.drawing.warnings) {
                qWarning() << "2D warning:" << QString::fromStdString(w);
            }

            modeling::ModelBuilder builder;
            auto buildResult = builder.build(r.drawing);
            if (!buildResult.success) {
                showError(tr("Ошибка построения 3D"),
                          QString::fromStdString(buildResult.errorMessage));
                return false;
            }

            state_.shape       = buildResult.shape;
            state_.buildMethod = modeling::BuildMethod::Revolve ==
                                 buildResult.metadata.methodUsed
                                     ? "revolve" : "extrude";
            state_.isValid     = buildResult.metadata.valid;
            state_.healed      = buildResult.metadata.healed;
            state_.volumeMm3   = buildResult.metadata.massProperties.volume;
            state_.areaMm2     = buildResult.metadata.massProperties.surfaceArea;
            state_.boundingBoxJson = bboxToJson(buildResult.metadata.boundingBox);
            state_.warnings    = buildResult.metadata.warnings;

            return true;

        } else if (is3DFormat(ext)) {
            // ---- 3D ----
            import3d::Import3D importer;
            auto r = importer.load(path.toStdString());
            if (!r.success) {
                showError(tr("Ошибка импорта 3D"),
                          QString::fromStdString(r.errorMessage));
                return false;
            }

            state_.shape       = r.shape;
            state_.buildMethod = "imported";
            state_.isValid     = r.metadata.isValid;
            state_.healed      = r.metadata.wasHealed;
            state_.volumeMm3   = r.metadata.massProperties.volume;
            state_.areaMm2     = r.metadata.massProperties.surfaceArea;
            state_.boundingBoxJson = bboxToJson(r.metadata.boundingBox);
            state_.warnings    = r.metadata.warnings;

            return true;

        } else {
            showError(tr("Неподдерживаемый формат"),
                      tr("Файл с расширением %1 не поддерживается.")
                          .arg(QString::fromStdString(ext)));
            return false;
        }
    } catch (const std::exception& e) {
        showError(tr("Исключение"),
                  QString::fromStdString(e.what()));
        return false;
    }
}

// =====================================================================
// Готовность модели
// =====================================================================

void MainWindow::onShapeReady(const TopoDS_Shape& shape) {
    state_.shape = shape;

    validation::Validator validator;
    const auto shapeReport = validator.validateShape(shape);
    if (shapeReport.hasErrors()) {
        showValidationReport(shapeReport, tr("Ошибка геометрии"));
        state_.shape.reset();
        updateActionsForState();
        return;
    }
    if (!shapeReport.issues.empty()) {
        showValidationReport(shapeReport, tr("Замечания к геометрии"));
    }

    if (viewer_) viewer_->setShape(shape);

    statusBar()->showMessage(
        tr("Модель загружена. Укажите параметры и нажмите «Сформировать»."));
    updateActionsForState();
    updateWindowTitle();
}

// =====================================================================
// Генерация ТД / УП
// =====================================================================

void MainWindow::onGenerateRequested() {
    if (!state_.shape.has_value()) {
        QMessageBox::information(this, tr("Генерация"),
                                 tr("Сначала загрузите файл детали."));
        return;
    }

    const auto program = wizard_->productionProgram();
    const auto params  = wizard_->processParams();

    // Валидация программы выпуска.
    validation::Validator validator;
    const auto progReport = validator.validateProgram(
        program.detailName,
        program.detailDesignation,
        program.materialGrade,
        program.workpieceType,
        program.annualVolume,
        program.batchSize);

    if (progReport.hasErrors()) {
        showValidationReport(progReport, tr("Ошибка программы выпуска"));
        return;
    }
    if (!progReport.issues.empty()) {
        showValidationReport(progReport, tr("Замечания к программе выпуска"));
    }

    QProgressDialog progress(tr("Формирование ТД и УП..."), tr("Отмена"),
                             0, 0, this);
    progress.setWindowModality(Qt::WindowModal);
    progress.show();
    QApplication::processEvents();

    const bool ok = generateAndPersist();
    progress.close();

    if (!ok) {
        statusBar()->showMessage(tr("Генерация не удалась."), 5000);
        return;
    }

    QString summary = tr("Готово.");
    if (state_.hasTechDocs)   summary += tr(" ТД по ГОСТ 3.1404 сформирована.");
    if (state_.hasCncProgram) summary += tr(" УП сформирована.");

    QMessageBox::information(this, tr("Готово"), summary);
    statusBar()->showMessage(summary, 8000);
    updateActionsForState();
    updateWindowTitle();
}

bool MainWindow::generateAndPersist() {
    const auto program = wizard_->productionProgram();
    const auto params  = wizard_->processParams();

    try {
        // ---- 1. Сохранение версии детали ----
        state_.detailVersionId = persistDetailVersion(*state_.shape);
        if (state_.detailVersionId <= 0) {
            // Не ошибка: работаем без БД (например, если пользователь
            // не зарегистрирован). Предупреждаем, но продолжаем.
            qWarning() << "Не удалось сохранить версию детали в БД.";
        }

        // ---- 2. Генерация ТД и УП ----
        tech_process::ProcessGenerator procGen;
        const auto procResult =
            procGen.generate(*state_.shape, program, params);

        if (!procResult.success) {
            showError(tr("Ошибка генерации ТП"),
                      QString::fromStdString(procResult.errorMessage));
            return false;
        }

        state_.hasTechDocs = procResult.techDocs.has_value();

        // ---- 3. Полноценная УП через UpGenerator ----
        UpResult upResult;
        if (procResult.output == OutputKind::CNCProgramOnly ||
            procResult.output == OutputKind::TechDocsAndCNC) {

            cnc::UpGenerator upGen;
            UpParams upParams;
            upParams.programNumber = program.orderNumber;
            upParams.programName   = program.detailName;
            upParams.author        = "TP3D";
            upParams.machineName   = "CNC-Machine";

            if (params.cncPostProcessor == "siemens") {
                upParams.controller = cnc::Controller::Siemens;
            } else if (params.cncPostProcessor == "heidenhain") {
                upParams.controller = cnc::Controller::Heidenhain;
            } else if (params.cncPostProcessor == "haas") {
                upParams.controller = cnc::Controller::Haas;
            } else {
                upParams.controller = cnc::Controller::Fanuc;
            }

            upResult = upGen.generate(*state_.shape, upParams);
            if (upResult.success) {
                const auto gcReport = validator::Validator{}.validateGcode(
                    upResult.program);
                if (gcReport.hasErrors()) {
                    showValidationReport(gcReport, tr("Замечания к УП"));
                }
                state_.hasCncProgram = true;
                qInfo() << "УП сформирована, оценка времени:"
                        << upResult.estimatedMachiningTimeMin << "мин.";
            } else {
                qWarning() << "УП не сформирована:"
                           << QString::fromStdString(upResult.errorMessage);
            }
        }

        // ---- 4. Сохранение результатов в БД ----
        if (state_.detailVersionId > 0) {
            if (!persistResults(procResult, upResult,
                                state_.detailVersionId)) {
                qWarning() << "Не удалось сохранить ТП/УП в БД.";
            }
        }

        return true;

    } catch (const std::exception& e) {
        showError(tr("Исключение"),
                  QString::fromStdString(e.what()));
        return false;
    }
}

// =====================================================================
// Сохранение в БД
// =====================================================================

std::int64_t
MainWindow::persistDetailVersion(const TopoDS_Shape& /*shape*/) {
    if (state_.sourcePath.isEmpty()) return 0;

    // ---- 1. SHA-256 файла ----
    std::string err;
    const std::string sha = sha256OfFile(state_.sourcePath, err);
    if (sha.empty()) {
        qWarning() << "SHA-256:" << QString::fromStdString(err);
        return 0;
    }

    // ---- 2. Регистрация файла-носителя ----
    const QFileInfo fi(state_.sourcePath);
    const std::string ext = fi.suffix().toLower().toStdString();

    db::NewMediaFileParams mfp;
    mfp.fileName      = fi.fileName().toStdString();
    mfp.filePath      = state_.sourcePath.toStdString();
    mfp.fileSize      = fi.size();
    mfp.sha256        = sha;
    mfp.mediaTypeCode = ext;
    mfp.uploadedBy    = 0;   // TODO: текущий пользователь из сессии

    const auto mediaResult = detailRepo_.registerMediaFile(mfp);
    if (!mediaResult.success) {
        qWarning() << "Media registration failed:"
                   << QString::fromStdString(mediaResult.errorMessage);
        return 0;
    }
    state_.mediaFileId = mediaResult.id;

    // ---- 3. Поиск или создание детали ----
    db::Detail detail;
    const std::string designation =
        wizard_->productionProgram().detailDesignation;

    if (!designation.empty()) {
        const auto existing = detailRepo_.findByDesignation(designation);
        if (existing.has_value()) {
            detail = *existing;
        }
    }

    if (detail.id == 0) {
        db::NewDetailParams dp;
        dp.designation     = designation.empty() ? "UNNAMED" : designation;
        dp.name            = wizard_->productionProgram().detailName;
        dp.materialGrade   = wizard_->productionProgram().materialGrade;
        dp.workpieceType   = wizard_->productionProgram().workpieceType;
        dp.detailClassCode = "unknown";
        dp.notes           = "Создано автоматически из UI";
        dp.createdBy       = 0;

        const auto detailResult = detailRepo_.create(dp);
        if (!detailResult.success) {
            qWarning() << "Detail create failed:"
                       << QString::fromStdString(detailResult.errorMessage);
            return 0;
        }
        state_.detailId = detailResult.id;
    } else {
        state_.detailId = detail.id;
    }

    // ---- 4. Создание версии ----
    db::NewVersionParams vp;
    vp.detailId    = state_.detailId;
    vp.mediaFileId = state_.mediaFileId;
    vp.buildMethod = state_.buildMethod;
    vp.isValid     = state_.isValid;
    vp.healed      = state_.healed;
    if (state_.volumeMm3 > 0.0) vp.volumeMm3 = state_.volumeMm3;
    if (state_.areaMm2   > 0.0) vp.areaMm2   = state_.areaMm2;
    vp.warningsJson = warningsToJson(state_.warnings);
    vp.createdBy    = 0;

    const auto versionResult = detailRepo_.createVersion(vp);
    if (!versionResult.success) {
        qWarning() << "Version create failed:"
                   << QString::fromStdString(versionResult.errorMessage);
        return 0;
    }

    return versionResult.id;
}

bool MainWindow::persistResults(const ProcessResult& procResult,
                                const UpResult& upResult,
                                std::int64_t detailVersionId) {
    if (detailVersionId <= 0) return false;

    const auto program = wizard_->productionProgram();

    // ---- 1. ТП ----
    if (procResult.techDocs.has_value()) {
        const auto& docs = *procResult.techDocs;

        db::NewTechProcessParams tp;
        tp.detailVersionId = detailVersionId;
        // Программа выпуска: в MVP используем заглушку productionProgramId=1.
        // В M3+ — создаём запись в production_programs и берём её id.
        tp.productionProgramId = 1;
        tp.gostVersion     = docs.gostVersion;
        tp.routeCard       = docs.routeCard;
        tp.operationalCards = docs.operationalCards;
        tp.techProcessCard = docs.techProcessCard;
        tp.sketchCards     = docs.sketchCards;
        tp.controlCard     = docs.controlCard;
        tp.operationsJson  = operationsToJson(docs.operations);
        tp.operations      = docs.operations;
        tp.createdBy       = 0;

        const auto r = techProcessRepo_.create(tp);
        if (!r.success) {
            qWarning() << "TechProcess create failed:"
                       << QString::fromStdString(r.errorMessage);
        }
    }

    // ---- 2. УП ----
    if (upResult.success && !upResult.program.empty()) {
        db::NewCncProgramParams cp;
        cp.detailVersionId = detailVersionId;
        cp.controllerCode  = wizard_->processParams().cncPostProcessor.empty()
                                 ? "fanuc"
                                 : wizard_->processParams().cncPostProcessor;
        cp.programNumber   = program.orderNumber;
        cp.programName     = program.detailName;
        cp.programText     = upResult.program;
        cp.estimatedTimeMin = upResult.estimatedMachiningTimeMin;
        cp.operationsJson  = upOperationsToJson(upResult.operations);
        cp.generatedBy     = 0;

        const auto r = techProcessRepo_.createCncProgram(cp);
        if (!r.success) {
            qWarning() << "CncProgram create failed:"
                       << QString::fromStdString(r.errorMessage);
            return false;
        }
    }

    return true;
}

// =====================================================================
// Отмена
// =====================================================================

void MainWindow::onCancelRequested() {
    if (state_.shape.has_value()) {
        const auto reply = QMessageBox::question(
            this, tr("Отмена"),
            tr("Отменить текущую операцию? Данные модели будут потеряны."),
            QMessageBox::Yes | QMessageBox::No);
        if (reply != QMessageBox::Yes) return;
    }
    onNewProject();
}

// =====================================================================
// Показ отчётов
// =====================================================================

void MainWindow::showValidationReport(const ValidationReport& report,
                                       const QString& title) {
    QString text;
    text += tr("<p><b>%1</b></p>").arg(
        QString::fromStdString(report.summary()));
    text += "<ul>";

    for (const auto& i : report.issues) {
        QString prefix;
        switch (i.severity) {
        case Severity::Error:   prefix = "❌ "; break;
        case Severity::Warning: prefix = "⚠️ "; break;
        case Severity::Info:    prefix = "ℹ️ "; break;
        }
        text += QString("<li>%1[%2] %3 <i>(%4)</i></li>")
                    .arg(prefix,
                         QString::fromStdString(i.code),
                         QString::fromStdString(i.message),
                         QString::fromStdString(i.field));
    }
    text += "</ul>";

    if (report.hasErrors()) {
        QMessageBox::critical(this, title, text);
    } else {
        QMessageBox::warning(this, title, text);
    }
}

void MainWindow::showError(const QString& title, const QString& message) {
    qCritical() << title << ":" << message;
    QMessageBox::critical(this, title, message);
}

} // namespace tp3d::ui