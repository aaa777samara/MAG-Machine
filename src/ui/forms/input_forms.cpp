// src/ui/forms/input_forms.cpp
// Переиспользуемые поля ввода с едиными правилами валидации.
// Контролируемые аспекты качества: UI/UX, эргономика, тестирование.

#include "input_forms.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace tp3d::ui::forms {

// =====================================================================
// Внутренние константы
// =====================================================================

namespace {

constexpr const char* kErrorStyle   = "color: #b00020; font-size: 11px;";
constexpr const char* kHintStyle    = "color: #666; font-size: 11px;";
constexpr const char* kCounterStyle = "color: #888; font-size: 10px;";
constexpr const char* kFieldErrorStyle = "border: 1px solid #b00020;";

} // namespace

// =====================================================================
// ValidatedField
// =====================================================================

ValidatedField::ValidatedField(QWidget* parent)
    : QWidget(parent) {

    errorLabel_ = new QLabel(this);
    errorLabel_->setStyleSheet(kErrorStyle);
    errorLabel_->setWordWrap(true);
    errorLabel_->hide();

    hintLabel_ = new QLabel(this);
    hintLabel_->setStyleSheet(kHintStyle);
    hintLabel_->setWordWrap(true);
    hintLabel_->hide();
}

ValidatedField::~ValidatedField() = default;

void ValidatedField::showError(const QString& message) {
    hasError_ = true;

    errorLabel_->setText(message);
    errorLabel_->show();
    hintLabel_->hide();   // hint уступает место ошибке

    if (auto* w = inputWidget()) {
        w->setStyleSheet(kFieldErrorStyle);
    }
}

void ValidatedField::clearError() {
    hasError_ = false;

    errorLabel_->clear();
    errorLabel_->hide();

    if (auto* w = inputWidget()) {
        w->setStyleSheet(QString());
    }

    // Возвращаем hint, если он был установлен.
    if (!hintLabel_->text().isEmpty()) {
        hintLabel_->show();
    }
}

void ValidatedField::setRequired(bool required) {
    required_ = required;
}

void ValidatedField::setTooltip(const QString& tooltip) {
    if (auto* w = inputWidget()) w->setToolTip(tooltip);
    setToolTip(tooltip);
}

void ValidatedField::setLabelText(const QString& text) {
    // Наследники хранят собственную метку; чтобы не плодить виртуальный
    // интерфейс — ищем QLabel по имени объекта "fieldLabel".
    if (auto* lbl = findChild<QLabel*>("fieldLabel")) {
        lbl->setText(text);
    }
}

void ValidatedField::setHint(const QString& hint) {
    hintLabel_->setText(hint);
    if (hint.isEmpty()) {
        hintLabel_->hide();
    } else if (!hasError_) {
        hintLabel_->show();
    }
}

void ValidatedField::onInputChanged() {
    if (hasError_) {
        clearError();
    }
    emit valueChanged();
}

// =====================================================================
// TextInput
// =====================================================================

TextInput::TextInput(const QString& label, QWidget* parent)
    : ValidatedField(parent) {

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(2);

    label_ = new QLabel(label, this);
    label_->setObjectName("fieldLabel");

    edit_ = new QLineEdit(this);
    edit_->setMaxLength(maxLength_);

    counterLabel_ = new QLabel(this);
    counterLabel_->setStyleSheet(kCounterStyle);
    counterLabel_->setAlignment(Qt::AlignRight);
    counterLabel_->hide();

    connect(edit_, &QLineEdit::textChanged,
            this, &ValidatedField::onInputChanged);

    // Счётчик обновляется отдельно от onInputChanged.
    connect(edit_, &QLineEdit::textChanged, this, [this](const QString& text) {
        if (showCounter_) {
            counterLabel_->setText(
                QString("%1 / %2").arg(text.size()).arg(maxLength_));
        }
    });

    root->addWidget(label_);
    root->addWidget(edit_);
    root->addWidget(counterLabel_);
    root->addWidget(hintLabel_);
    root->addWidget(errorLabel_);
}

TextInput::~TextInput() = default;

QWidget* TextInput::inputWidget() const { return edit_; }

bool TextInput::validateValue(QString& error) const {
    const QString v = edit_->text();

    if (isRequired() && v.trimmed().isEmpty()) {
        error = tr("Поле обязательно для заполнения.");
        return false;
    }
    if (v.length() > maxLength_) {
        error = tr("Значение превышает максимальную длину (%1).")
                    .arg(maxLength_);
        return false;
    }
    if (!pattern_.isEmpty()) {
        QRegularExpression re(pattern_);
        if (!re.match(v).hasMatch()) {
            error = patternError_.isEmpty()
                        ? tr("Значение не соответствует формату.")
                        : patternError_;
            return false;
        }
    }
    return true;
}

QString TextInput::value() const { return edit_->text(); }

void TextInput::setValue(const QString& value) { edit_->setText(value); }

void TextInput::clear() { edit_->clear(); }

void TextInput::setPlaceholder(const QString& placeholder) {
    edit_->setPlaceholderText(placeholder);
}

void TextInput::setMaxLength(int length) {
    maxLength_ = std::max(1, length);
    edit_->setMaxLength(maxLength_);
    if (showCounter_) {
        counterLabel_->setText(
            QString("%1 / %2").arg(edit_->text().size()).arg(maxLength_));
    }
}

void TextInput::setPattern(const QString& regexPattern,
                           const QString& errorMessage) {
    pattern_      = regexPattern;
    patternError_ = errorMessage;
}

void TextInput::setShowCounter(bool show) {
    showCounter_ = show;
    if (show) {
        counterLabel_->setText(
            QString("%1 / %2").arg(edit_->text().size()).arg(maxLength_));
        counterLabel_->show();
    } else {
        counterLabel_->hide();
    }
}

// =====================================================================
// IntegerInput
// =====================================================================

IntegerInput::IntegerInput(const QString& label, QWidget* parent)
    : ValidatedField(parent) {

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(2);

    label_ = new QLabel(label, this);
    label_->setObjectName("fieldLabel");

    spin_ = new QSpinBox(this);
    spin_->setRange(0, 1'000'000'000);
    spin_->setGroupSeparatorShown(true);

    connect(spin_, QOverload<int>::of(&QSpinBox::valueChanged),
            this, &ValidatedField::onInputChanged);

    root->addWidget(label_);
    root->addWidget(spin_);
    root->addWidget(hintLabel_);
    root->addWidget(errorLabel_);
}

IntegerInput::~IntegerInput() = default;

QWidget* IntegerInput::inputWidget() const { return spin_; }

bool IntegerInput::validateValue(QString& error) const {
    const int v = spin_->value();

    if (v < spin_->minimum()) {
        error = tr("Значение меньше минимума (%1).").arg(spin_->minimum());
        return false;
    }
    if (v > spin_->maximum()) {
        error = tr("Значение больше максимума (%1).").arg(spin_->maximum());
        return false;
    }
    return true;
}

int  IntegerInput::value() const { return spin_->value(); }
void IntegerInput::setValue(int value) { spin_->setValue(value); }

void IntegerInput::setRange(int min, int max) {
    if (min > max) std::swap(min, max);
    spin_->setRange(min, max);
}

void IntegerInput::setSuffix(const QString& suffix) {
    spin_->setSuffix(suffix);
}

void IntegerInput::setSingleStep(int step) {
    spin_->setSingleStep(std::max(1, step));
}

void IntegerInput::setGroupSeparator(bool show) {
    spin_->setGroupSeparatorShown(show);
}

// =====================================================================
// DoubleInput
// =====================================================================

DoubleInput::DoubleInput(const QString& label, QWidget* parent)
    : ValidatedField(parent) {

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(2);

    label_ = new QLabel(label, this);
    label_->setObjectName("fieldLabel");

    spin_ = new QDoubleSpinBox(this);
    spin_->setRange(0.0, 1'000'000.0);
    spin_->setDecimals(3);
    spin_->setSingleStep(0.1);

    connect(spin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
            this, &ValidatedField::onInputChanged);

    root->addWidget(label_);
    root->addWidget(spin_);
    root->addWidget(hintLabel_);
    root->addWidget(errorLabel_);
}

DoubleInput::~DoubleInput() = default;

QWidget* DoubleInput::inputWidget() const { return spin_; }

bool DoubleInput::validateValue(QString& error) const {
    const double v = spin_->value();

    if (!std::isfinite(v)) {
        error = tr("Значение не является числом.");
        return false;
    }
    if (v < spin_->minimum()) {
        error = tr("Значение меньше минимума (%1).").arg(spin_->minimum());
        return false;
    }
    if (v > spin_->maximum()) {
        error = tr("Значение больше максимума (%1).").arg(spin_->maximum());
        return false;
    }
    return true;
}

double DoubleInput::value() const { return spin_->value(); }
void   DoubleInput::setValue(double value) { spin_->setValue(value); }

void DoubleInput::setRange(double min, double max) {
    if (min > max) std::swap(min, max);
    spin_->setRange(min, max);
}

void DoubleInput::setDecimals(int decimals) {
    spin_->setDecimals(std::clamp(decimals, 0, 10));
}

void DoubleInput::setSuffix(const QString& suffix) {
    spin_->setSuffix(suffix);
}

void DoubleInput::setSingleStep(double step) {
    spin_->setSingleStep(step > 0.0 ? step : 0.1);
}

// =====================================================================
// ComboInput
// =====================================================================

ComboInput::ComboInput(const QString& label, QWidget* parent)
    : ValidatedField(parent) {

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(2);

    label_ = new QLabel(label, this);
    label_->setObjectName("fieldLabel");

    combo_ = new QComboBox(this);

    connect(combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &ValidatedField::onInputChanged);

    root->addWidget(label_);
    root->addWidget(combo_);
    root->addWidget(hintLabel_);
    root->addWidget(errorLabel_);
}

ComboInput::~ComboInput() = default;

QWidget* ComboInput::inputWidget() const { return combo_; }

bool ComboInput::validateValue(QString& error) const {
    if (isRequired() && combo_->currentIndex() < 0) {
        error = tr("Необходимо выбрать значение.");
        return false;
    }
    return true;
}

void ComboInput::addItem(const QString& text, const QVariant& data) {
    combo_->addItem(text, data);
}

void ComboInput::clearItems() { combo_->clear(); }

int ComboInput::count() const { return combo_->count(); }

int      ComboInput::currentIndex() const { return combo_->currentIndex(); }
QString  ComboInput::currentText()  const { return combo_->currentText(); }
QVariant ComboInput::currentData()  const { return combo_->currentData(); }

void ComboInput::setCurrentIndex(int index) {
    if (index >= 0 && index < combo_->count()) {
        combo_->setCurrentIndex(index);
    }
}

int ComboInput::findByData(const QVariant& data) const {
    for (int i = 0; i < combo_->count(); ++i) {
        if (combo_->itemData(i) == data) return i;
    }
    return -1;
}

// =====================================================================
// FileInput
// =====================================================================

FileInput::FileInput(const QString& label, QWidget* parent)
    : ValidatedField(parent) {

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(2);

    label_ = new QLabel(label, this);
    label_->setObjectName("fieldLabel");

    auto* row = new QWidget(this);
    auto* h   = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);

    edit_ = new QLineEdit(row);
    edit_->setReadOnly(true);
    edit_->setPlaceholderText(tr("Файл не выбран"));

    browse_ = new QPushButton(tr("Обзор..."), row);
    connect(browse_, &QPushButton::clicked,
            this, &FileInput::onBrowseClicked);

    h->addWidget(edit_, 1);
    h->addWidget(browse_, 0);

    root->addWidget(label_);
    root->addWidget(row);
    root->addWidget(hintLabel_);
    root->addWidget(errorLabel_);

    filter_ = tr("Все файлы (*.*)");
}

FileInput::~FileInput() = default;

QWidget* FileInput::inputWidget() const { return edit_; }

bool FileInput::validateValue(QString& error) const {
    if (isRequired() && edit_->text().trimmed().isEmpty()) {
        error = tr("Необходимо выбрать файл.");
        return false;
    }
    return true;
}

QString FileInput::value() const { return edit_->text(); }

void FileInput::setValue(const QString& path) {
    edit_->setText(path);
    emit fileChosen(path);
    onInputChanged();
}

void FileInput::clear() {
    edit_->clear();
    onInputChanged();
}

void FileInput::setFilter(const QString& filter)       { filter_ = filter; }
void FileInput::setDialogTitle(const QString& title)   { dialogTitle_ = title; }

void FileInput::setReadOnly(bool readOnly) {
    edit_->setReadOnly(readOnly);
    browse_->setEnabled(!readOnly);
}

void FileInput::onBrowseClicked() {
    const QString title = dialogTitle_.isEmpty()
                              ? tr("Выбор файла")
                              : dialogTitle_;

    const QString path = QFileDialog::getOpenFileName(
        this, title, edit_->text(), filter_);

    if (path.isEmpty()) return;
    setValue(path);
}

// =====================================================================
// DirectoryInput
// =====================================================================

DirectoryInput::DirectoryInput(const QString& label, QWidget* parent)
    : ValidatedField(parent) {

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(2);

    label_ = new QLabel(label, this);
    label_->setObjectName("fieldLabel");

    auto* row = new QWidget(this);
    auto* h   = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);

    edit_ = new QLineEdit(row);
    edit_->setReadOnly(true);
    edit_->setPlaceholderText(tr("Каталог не выбран"));

    browse_ = new QPushButton(tr("Выбрать..."), row);
    connect(browse_, &QPushButton::clicked,
            this, &DirectoryInput::onBrowseClicked);

    h->addWidget(edit_, 1);
    h->addWidget(browse_, 0);

    root->addWidget(label_);
    root->addWidget(row);
    root->addWidget(hintLabel_);
    root->addWidget(errorLabel_);
}

DirectoryInput::~DirectoryInput() = default;

QWidget* DirectoryInput::inputWidget() const { return edit_; }

bool DirectoryInput::validateValue(QString& error) const {
    if (isRequired() && edit_->text().trimmed().isEmpty()) {
        error = tr("Необходимо выбрать каталог.");
        return false;
    }
    return true;
}

QString DirectoryInput::value() const { return edit_->text(); }

void DirectoryInput::setValue(const QString& path) {
    edit_->setText(path);
    emit directoryChosen(path);
    onInputChanged();
}

void DirectoryInput::clear() {
    edit_->clear();
    onInputChanged();
}

void DirectoryInput::setDialogTitle(const QString& title) {
    dialogTitle_ = title;
}

void DirectoryInput::setReadOnly(bool readOnly) {
    edit_->setReadOnly(readOnly);
    browse_->setEnabled(!readOnly);
}

void DirectoryInput::onBrowseClicked() {
    const QString title = dialogTitle_.isEmpty()
                              ? tr("Выбор каталога")
                              : dialogTitle_;

    const QString dir = QFileDialog::getExistingDirectory(
        this, title, edit_->text());

    if (dir.isEmpty()) return;
    setValue(dir);
}

} // namespace tp3d::ui::forms