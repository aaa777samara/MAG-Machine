// src/ui/wizard/wizard_controller.cpp
// Пошаговый мастер: программа выпуска → источник → режим → параметры → сводка.
// Контролируемые аспекты качества: UI/UX, эргономика.

#include "wizard_controller.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QVBoxLayout>

namespace tp3d::ui {

using tech_process::ProductionProgram;
using tech_process::ProcessParams;
using tech_process::OutputKind;

// =====================================================================
// Внутренние утилиты
// =====================================================================

namespace {

// Каталог вывода по умолчанию: <Документы>/TP3D/output.
QString defaultOutputDir() {
    const QString docs = QStandardPaths::writableLocation(
        QStandardPaths::DocumentsLocation);
    return QDir(docs).filePath("TP3D/output");
}

// Строка-описание шага (для индикатора «Шаг N из 5»).
const char* stepTitle(int index) {
    switch (index) {
    case 0: return QT_TR_NOOP("Шаг 1 из 5 — Программа выпуска");
    case 1: return QT_TR_NOOP("Шаг 2 из 5 — Исходные данные");
    case 2: return QT_TR_NOOP("Шаг 3 из 5 — Режим формирования");
    case 3: return QT_TR_NOOP("Шаг 4 из 5 — Параметры");
    case 4: return QT_TR_NOOP("Шаг 5 из 5 — Проверка и запуск");
    default: return "";
    }
}

} // namespace

// =====================================================================
// Конструктор / деструктор
// =====================================================================

WizardController::WizardController(QWidget* parent)
    : QWidget(parent) {
    setupUi();
    updateNavigationState();
    refreshSummary();
}

WizardController::~WizardController() = default;

// =====================================================================
// Настройка UI
// =====================================================================

void WizardController::setupUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    // ---- Верхняя строка: заголовок + индикатор шага ----
    auto* topBar = new QHBoxLayout;

    titleLabel_ = new QLabel(tr("Мастер формирования ТД и УП"), this);
    QFont titleFont = titleLabel_->font();
    titleFont.setBold(true);
    titleFont.setPointSize(titleFont.pointSize() + 1);
    titleLabel_->setFont(titleFont);

    stepLabel_ = new QLabel(this);
    stepLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    stepLabel_->setStyleSheet("color: #666;");

    topBar->addWidget(titleLabel_);
    topBar->addStretch();
    topBar->addWidget(stepLabel_);
    root->addLayout(topBar);

    // ---- Стек страниц ----
    stack_ = new QStackedWidget(this);
    stack_->setFrameShape(QFrame::StyledPanel);

    setupPageProgram();
    setupPageSource();
    setupPageMode();
    setupPageParams();
    setupPageSummary();

    connect(stack_, &QStackedWidget::currentChanged,
            this, &WizardController::onStepChanged);

    root->addWidget(stack_, /*stretch*/ 1);

    // ---- Панель навигации ----
    setupNavigation();
}

void WizardController::setupNavigation() {
    auto* navBar = new QHBoxLayout;

    cancelBtn_   = new QPushButton(tr("Отмена"), this);
    backBtn_     = new QPushButton(tr("← Назад"), this);
    nextBtn_     = new QPushButton(tr("Далее →"), this);
    generateBtn_ = new QPushButton(tr("Сформировать"), this);

    generateBtn_->setDefault(true);
    generateBtn_->setStyleSheet(
        "QPushButton { background-color: #2d7a2d; color: white; "
        "font-weight: bold; padding: 6px 16px; }"
        "QPushButton:disabled { background-color: #888; }");

    connect(cancelBtn_,   &QPushButton::clicked, this,
            &WizardController::onCancelClicked);
    connect(backBtn_,     &QPushButton::clicked, this,
            &WizardController::onBackClicked);
    connect(nextBtn_,     &QPushButton::clicked, this,
            &WizardController::onNextClicked);
    connect(generateBtn_, &QPushButton::clicked, this,
            &WizardController::generateRequested);

    navBar->addWidget(cancelBtn_);
    navBar->addStretch();
    navBar->addWidget(backBtn_);
    navBar->addWidget(nextBtn_);
    navBar->addWidget(generateBtn_);

    auto* root = qobject_cast<QVBoxLayout*>(layout());
    if (root) root->addLayout(navBar);
}

// =====================================================================
// Страница 1 — программа выпуска
// =====================================================================

void WizardController::setupPageProgram() {
    auto* page   = new QWidget(this);
    auto* layout = new QVBoxLayout(page);

    auto* hint = new QLabel(
        tr("Укажите программу выпуска деталей. От неё зависит выбор режима: "
           "единичное и мелкосерийное производство — УП, "
           "серийное и массовое — ТД по ГОСТ 3.1404 + УП."), page);
    hint->setWordWrap(true);
    hint->setStyleSheet("color: #444;");
    layout->addWidget(hint);

    auto* group = new QGroupBox(tr("Программа выпуска"), page);
    auto* form  = new QFormLayout(group);

    detailNameEdit_ = new QLineEdit(group);
    detailNameEdit_->setPlaceholderText(tr("Например: Вал привода"));
    detailNameEdit_->setMaxLength(256);

    designationEdit_ = new QLineEdit(group);
    designationEdit_->setPlaceholderText(tr("Например: АБВГ.301234.001"));
    designationEdit_->setMaxLength(128);

    materialEdit_ = new QLineEdit(group);
    materialEdit_->setPlaceholderText(tr("Например: Сталь 45 ГОСТ 1050-2013"));
    materialEdit_->setMaxLength(128);

    workpieceCombo_ = new QComboBox(group);
    workpieceCombo_->addItems({
        tr("Прокат"), tr("Поковка"), tr("Отливка"),
        tr("Штамповка"), tr("Заготовка из листа")
    });

    annualVolumeSpin_ = new QSpinBox(group);
    annualVolumeSpin_->setRange(0, 10'000'000);
    annualVolumeSpin_->setValue(100);
    annualVolumeSpin_->setSuffix(tr(" шт/год"));
    annualVolumeSpin_->setGroupSeparatorShown(true);

    batchSizeSpin_ = new QSpinBox(group);
    batchSizeSpin_->setRange(0, 1'000'000);
    batchSizeSpin_->setValue(20);
    batchSizeSpin_->setSuffix(tr(" шт"));
    batchSizeSpin_->setGroupSeparatorShown(true);

    orderEdit_ = new QLineEdit(group);
    orderEdit_->setPlaceholderText(tr("Номер заказа / партии"));
    orderEdit_->setMaxLength(64);

    form->addRow(tr("Наименование детали:"), detailNameEdit_);
    form->addRow(tr("Обозначение по ЕСКД:"), designationEdit_);
    form->addRow(tr("Материал:"),            materialEdit_);
    form->addRow(tr("Вид заготовки:"),       workpieceCombo_);
    form->addRow(tr("Годовая программа:"),   annualVolumeSpin_);
    form->addRow(tr("Размер партии:"),       batchSizeSpin_);
    form->addRow(tr("Номер заказа:"),        orderEdit_);

    layout->addWidget(group);
    layout->addStretch();

    stack_->addWidget(page);
}

// =====================================================================
// Страница 2 — источник
// =====================================================================

void WizardController::setupPageSource() {
    auto* page   = new QWidget(this);
    auto* layout = new QVBoxLayout(page);

    auto* hint = new QLabel(
        tr("Укажите тип носителя информации о детали. "
           "Для 2D-чертежа (.jpg, .pdf, .dxf) комплекс автоматически "
           "сформирует 3D-модель. Для 3D-модели (.step, .stl, .iges) "
           "модель загружается напрямую."), page);
    hint->setWordWrap(true);
    hint->setStyleSheet("color: #444;");
    layout->addWidget(hint);

    auto* group = new QGroupBox(tr("Исходные данные о детали"), page);
    auto* form  = new QFormLayout(group);

    sourceTypeCombo_ = new QComboBox(group);
    sourceTypeCombo_->addItems({
        tr("2D-чертёж (.jpg, .pdf, .dxf)"),
        tr("3D-модель (.step, .stl, .iges)")
    });

    auto* fileRow = new QWidget(group);
    auto* fileLay = new QHBoxLayout(fileRow);
    fileLay->setContentsMargins(0, 0, 0, 0);

    filePathEdit_ = new QLineEdit(fileRow);
    filePathEdit_->setReadOnly(true);
    filePathEdit_->setPlaceholderText(tr("Файл не выбран"));

    browseBtn_ = new QPushButton(tr("Обзор..."), fileRow);
    connect(browseBtn_, &QPushButton::clicked,
            this, &WizardController::onBrowseFileClicked);

    fileLay->addWidget(filePathEdit_, 1);
    fileLay->addWidget(browseBtn_, 0);

    form->addRow(tr("Тип носителя:"), sourceTypeCombo_);
    form->addRow(tr("Файл:"),         fileRow);

    layout->addWidget(group);
    layout->addStretch();

    stack_->addWidget(page);
}

// =====================================================================
// Страница 3 — режим
// =====================================================================

void WizardController::setupPageMode() {
    auto* page   = new QWidget(this);
    auto* layout = new QVBoxLayout(page);

    auto* hint = new QLabel(
        tr("Выберите, что требуется сформировать. "
           "Автоматический режим сам определит это по годовой программе "
           "выпуска (см. шаг 1)."), page);
    hint->setWordWrap(true);
    hint->setStyleSheet("color: #444;");
    layout->addWidget(hint);

    auto* group = new QGroupBox(tr("Режим работы"), page);
    auto* form  = new QFormLayout(group);

    outputModeCombo_ = new QComboBox(group);
    outputModeCombo_->addItem(
        tr("Автоматически (по программе выпуска)"),
        QVariant::fromValue(static_cast<int>(OutputKind::TechDocsAndCNC)));
    outputModeCombo_->addItem(
        tr("Только УП для станка с ЧПУ"),
        QVariant::fromValue(static_cast<int>(OutputKind::CNCProgramOnly)));
    outputModeCombo_->addItem(
        tr("Только ТД по ГОСТ 3.1404"),
        QVariant::fromValue(static_cast<int>(OutputKind::TechDocsOnly)));
    outputModeCombo_->addItem(
        tr("ТД по ГОСТ 3.1404 + УП"),
        QVariant::fromValue(static_cast<int>(OutputKind::TechDocsAndCNC)));

    form->addRow(tr("Формировать:"), outputModeCombo_);

    layout->addWidget(group);
    layout->addStretch();

    stack_->addWidget(page);
}

// =====================================================================
// Страница 4 — параметры
// =====================================================================

void WizardController::setupPageParams() {
    auto* page   = new QWidget(this);
    auto* layout = new QVBoxLayout(page);

    auto* hint = new QLabel(
        tr("Параметры генерации. При необходимости измените каталог вывода, "
           "выберите стойку ЧПУ и состав комплекта документов."), page);
    hint->setWordWrap(true);
    hint->setStyleSheet("color: #444;");
    layout->addWidget(hint);

    auto* group = new QGroupBox(tr("Параметры формирования"), page);
    auto* form  = new QFormLayout(group);

    // ---- Каталог вывода ----
    auto* dirRow = new QWidget(group);
    auto* dirLay = new QHBoxLayout(dirRow);
    dirLay->setContentsMargins(0, 0, 0, 0);

    outputDirEdit_ = new QLineEdit(dirRow);
    outputDirEdit_->setReadOnly(true);
    outputDirEdit_->setText(defaultOutputDir());
    outputDirEdit_->setPlaceholderText(tr("По умолчанию — рабочий каталог"));

    outputDirBtn_ = new QPushButton(tr("Выбрать..."), dirRow);
    connect(outputDirBtn_, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(
            this, tr("Каталог вывода"), outputDirEdit_->text());
        if (!dir.isEmpty()) outputDirEdit_->setText(dir);
    });

    dirLay->addWidget(outputDirEdit_, 1);
    dirLay->addWidget(outputDirBtn_, 0);

    form->addRow(tr("Каталог вывода:"), dirRow);

    // ---- Стойка ЧПУ ----
    controllerCombo_ = new QComboBox(group);
    controllerCombo_->addItems({ "Fanuc", "Siemens", "Haas" });
    form->addRow(tr("Стойка ЧПУ:"), controllerCombo_);

    // ---- Опции комплекта ----
    includeSketchesChk_ = new QCheckBox(
        tr("Включить карты эскизов (КЭ)"), group);
    includeSketchesChk_->setChecked(true);
    form->addRow(QString(), includeSketchesChk_);

    includeControlChk_ = new QCheckBox(
        tr("Включить карты контроля (КК)"), group);
    includeControlChk_->setChecked(false);
    form->addRow(QString(), includeControlChk_);

    highSpeedChk_ = new QCheckBox(
        tr("Использовать высокоскоростную обработку (G05)"), group);
    highSpeedChk_->setChecked(false);
    form->addRow(QString(), highSpeedChk_);

    layout->addWidget(group);
    layout->addStretch();

    stack_->addWidget(page);
}

// =====================================================================
// Страница 5 — сводка
// =====================================================================

void WizardController::setupPageSummary() {
    auto* page   = new QWidget(this);
    auto* layout = new QVBoxLayout(page);

    auto* hint = new QLabel(
        tr("Проверьте параметры перед формированием. "
           "Нажмите «Сформировать» для запуска."), page);
    hint->setWordWrap(true);
    hint->setStyleSheet("color: #444;");
    layout->addWidget(hint);

    summaryLabel_ = new QLabel(page);
    summaryLabel_->setWordWrap(true);
    summaryLabel_->setTextFormat(Qt::RichText);
    summaryLabel_->setStyleSheet(
        "background: #f7f7f7; border: 1px solid #ccc; padding: 12px;");
    summaryLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);

    layout->addWidget(summaryLabel_, 1);

    stack_->addWidget(page);
}

// =====================================================================
// Навигация
// =====================================================================

void WizardController::onNextClicked() {
    QString error;
    if (!validateCurrentStep(error)) {
        QMessageBox::warning(this, tr("Проверьте данные"), error);
        return;
    }
    if (currentStep_ < StepCount - 1) {
        stack_->setCurrentIndex(currentStep_ + 1);
    }
}

void WizardController::onBackClicked() {
    if (currentStep_ > 0) {
        stack_->setCurrentIndex(currentStep_ - 1);
    }
}

void WizardController::onCancelClicked() {
    emit cancelRequested();
}

void WizardController::onStepChanged(int index) {
    currentStep_ = index;

    stepLabel_->setText(tr(stepTitle(index)));

    if (index == StepSummary) {
        refreshSummary();
    }
    updateNavigationState();
}

void WizardController::updateNavigationState() {
    backBtn_->setEnabled(currentStep_ > StepProgram);
    nextBtn_->setEnabled(currentStep_ < StepSummary);

    const bool canGenerate =
        (currentStep_ == StepSummary) &&
        shapeAvailable_ &&
        !filePathEdit_->text().isEmpty();

    generateBtn_->setEnabled(canGenerate);
}

// =====================================================================
// Валидация шага
// =====================================================================

bool WizardController::validateCurrentStep(QString& error) const {
    switch (currentStep_) {
    case StepProgram: {
        if (designationEdit_->text().trimmed().isEmpty()) {
            error = tr("Укажите обозначение детали по ЕСКД.");
            return false;
        }
        if (annualVolumeSpin_->value() <= 0 &&
            batchSizeSpin_->value()    <= 0) {
            error = tr("Укажите хотя бы годовую программу или размер партии.");
            return false;
        }
        if (annualVolumeSpin_->value() > 0 &&
            batchSizeSpin_->value() > annualVolumeSpin_->value()) {
            error = tr("Размер партии не может превышать годовую программу.");
            return false;
        }
        return true;
    }
    case StepSource: {
        if (filePathEdit_->text().isEmpty()) {
            error = tr("Выберите файл с исходными данными о детали.");
            return false;
        }
        return true;
    }
    case StepMode:
    case StepParams:
    case StepSummary:
        return true;
    }
    return true;
}

// =====================================================================
// Выбор файла
// =====================================================================

void WizardController::onBrowseFileClicked() {
    const bool is2D = (sourceTypeCombo_->currentIndex() == 0);

    const QString filter = is2D
        ? tr("2D-чертежи (*.jpg *.jpeg *.pdf *.dxf);;Все файлы (*.*)")
        : tr("3D-модели (*.step *.stp *.stl *.iges *.igs);;Все файлы (*.*)");

    const QString path = QFileDialog::getOpenFileName(
        this, tr("Выбор файла детали"),
        filePathEdit_->text(), filter);

    if (path.isEmpty()) return;

    filePathEdit_->setText(path);
    loadedFilePath_ = path;

    // Сброс состояния готовности: модель ещё не загружена.
    shapeAvailable_ = false;
    updateNavigationState();

    emit fileLoaded(path);
}

// =====================================================================
// Публичные данные мастера
// =====================================================================

ProductionProgram WizardController::productionProgram() const {
    ProductionProgram p;
    p.detailName        = detailNameEdit_->text().trimmed().toStdString();
    p.detailDesignation = designationEdit_->text().trimmed().toStdString();
    p.materialGrade     = materialEdit_->text().trimmed().toStdString();
    p.workpieceType     = workpieceCombo_->currentText().toStdString();
    p.annualVolume      = static_cast<std::uint32_t>(annualVolumeSpin_->value());
    p.batchSize         = static_cast<std::uint32_t>(batchSizeSpin_->value());
    p.orderNumber       = orderEdit_->text().trimmed().toStdString();

    if (p.annualVolume > 0 && p.batchSize > 0) {
        p.batchRatio = static_cast<double>(p.batchSize) /
                       static_cast<double>(p.annualVolume);
    }
    return p;
}

ProcessParams WizardController::processParams() const {
    ProcessParams params;

    // Режим вывода: если выбран «Автоматически», ставим TechDocsAndCNC —
    // окончательное решение примет ProcessGenerator::chooseOutput().
    const int mode = outputModeCombo_->currentData().toInt();
    params.output = static_cast<OutputKind>(mode);

    params.includeSketches    = includeSketchesChk_->isChecked();
    params.includeControlCard = includeControlChk_->isChecked();

    // Стойка ЧПУ.
    switch (controllerCombo_->currentIndex()) {
    case 1:  params.cncPostProcessor = "siemens";    break;
    case 2:  params.cncPostProcessor = "haas";       break;
    default: params.cncPostProcessor = "fanuc";      break;
    }

    params.gostVersion      = "3.1404-86";
    params.toleranceMm      = 0.05;
    params.stockAllowanceMm = 0.3;
    params.outputDir        = outputDirEdit_->text().toStdString();

    return params;
}

// =====================================================================
// Сброс / внешнее управление
// =====================================================================

void WizardController::reset() {
    stack_->setCurrentIndex(StepProgram);

    detailNameEdit_->clear();
    designationEdit_->clear();
    materialEdit_->clear();
    orderEdit_->clear();
    annualVolumeSpin_->setValue(100);
    batchSizeSpin_->setValue(20);
    workpieceCombo_->setCurrentIndex(0);

    filePathEdit_->clear();
    loadedFilePath_.clear();
    sourceTypeCombo_->setCurrentIndex(0);

    outputModeCombo_->setCurrentIndex(0);
    outputDirEdit_->setText(defaultOutputDir());
    controllerCombo_->setCurrentIndex(0);
    includeSketchesChk_->setChecked(true);
    includeControlChk_->setChecked(false);
    highSpeedChk_->setChecked(false);

    shapeAvailable_ = false;
    updateNavigationState();
}

void WizardController::setShapeAvailable(bool available) {
    shapeAvailable_ = available;
    updateNavigationState();
}

// =====================================================================
// Сводка
// =====================================================================

void WizardController::refreshSummary() {
    const auto p   = productionProgram();
    const auto par = processParams();

    // ---- Режим ----
    QString mode;
    switch (par.output) {
    case OutputKind::CNCProgramOnly:
        mode = tr("Только УП для станка с ЧПУ");
        break;
    case OutputKind::TechDocsOnly:
        mode = tr("Только ТД по ГОСТ 3.1404");
        break;
    case OutputKind::TechDocsAndCNC:
        mode = tr("ТД по ГОСТ 3.1404 + УП");
        break;
    }

    // ---- Тип производства (предварительная оценка) ----
    QString production;
    if (p.annualVolume <= 10)          production = tr("Единичное");
    else if (p.annualVolume <= 100)    production = tr("Мелкосерийное");
    else if (p.annualVolume <= 1000)   production = tr("Среднесерийное");
    else if (p.annualVolume <= 100000) production = tr("Крупносерийное");
    else                                production = tr("Массовое");

    QString html;
    html += tr("<p><b>Деталь:</b> %1 (%2)</p>")
                .arg(QString::fromStdString(p.detailName),
                     QString::fromStdString(p.detailDesignation));
    html += tr("<p><b>Материал:</b> %1</p>")
                .arg(QString::fromStdString(p.materialGrade));
    html += tr("<p><b>Заготовка:</b> %1</p>")
                .arg(QString::fromStdString(p.workpieceType));
    html += tr("<p><b>Программа выпуска:</b> %1 шт/год, партия %2 шт. "
               "(<i>%3</i>)</p>")
                .arg(p.annualVolume)
                .arg(p.batchSize)
                .arg(production);
    html += tr("<p><b>Источник:</b> %1</p>")
                .arg(loadedFilePath_.isEmpty()
                         ? tr("<i>файл не выбран</i>")
                         : loadedFilePath_);
    html += tr("<p><b>Режим:</b> %1</p>").arg(mode);
    html += tr("<p><b>Стойка ЧПУ:</b> %1</p>")
                .arg(controllerCombo_->currentText());
    html += tr("<p><b>Каталог вывода:</b> %1</p>")
                .arg(outputDirEdit_->text().isEmpty()
                         ? tr("<i>по умолчанию</i>")
                         : outputDirEdit_->text());
    html += tr("<p><b>Карты эскизов:</b> %1, "
               "<b>карты контроля:</b> %2</p>")
                .arg(includeSketchesChk_->isChecked() ? tr("да") : tr("нет"),
                     includeControlChk_->isChecked()  ? tr("да") : tr("нет"));

    if (!shapeAvailable_) {
        html += tr("<p style='color:#b00020;'><b>Внимание:</b> "
                   "модель ещё не загружена — нажмите «Назад» "
                   "и выберите корректный файл.</p>");
    }

    summaryLabel_->setText(html);
}

} // namespace tp3d::ui