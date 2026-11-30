// src/ui/forms/input_forms.h
// Переиспользуемые поля ввода с единой валидацией.
// Контролируемые аспекты качества: UI/UX, эргономика, тестирование.
//
// Принципы:
//   - единый вид всех полей: метка, поле, подсказка, строка ошибки;
//   - валидация — на уровне UI (не заменяет Validator ядра);
//   - все строки — через tr() (готово к локализации);
//   - копирование запрещено (QWidget-наследники).

#pragma once

#include <QWidget>
#include <QString>
#include <QVariant>

class QLabel;
class QLineEdit;
class QSpinBox;
class QDoubleSpinBox;
class QComboBox;
class QPushButton;

namespace tp3d::ui::forms {

// =====================================================================
// Базовый класс валидируемого поля
// =====================================================================

/// Базовый класс поля ввода с меткой, подсказкой и строкой ошибки.
///
/// Обеспечивает:
///   - единое визуальное оформление (метка сверху, поле, ошибка снизу);
///   - признак обязательности (`setRequired`);
///   - показ / скрытие сообщения об ошибке (`showError` / `clearError`);
///   - сигнал `valueChanged` — эмитится при любом изменении значения.
///
/// Наследники реализуют:
///   - `inputWidget()` — возвращает указатель на виджет поля (для QSS);
///   - `validateValue()` — правило валидации значения.
class ValidatedField : public QWidget {
    Q_OBJECT

public:
    explicit ValidatedField(QWidget* parent = nullptr);
    ~ValidatedField() override;

    ValidatedField(const ValidatedField&)            = delete;
    ValidatedField& operator=(const ValidatedField&) = delete;

    // -----------------------------------------------------------------
    // Ошибки
    // -----------------------------------------------------------------

    /// Показать сообщение об ошибке под полем.
    /// Подсвечивает рамку поля красным (#b00020).
    void showError(const QString& message);

    /// Скрыть сообщение об ошибке и снять подсветку.
    void clearError();

    /// Есть ли активная ошибка.
    bool hasError() const noexcept { return hasError_; }

    // -----------------------------------------------------------------
    // Обязательность и подсказки
    // -----------------------------------------------------------------

    /// Установить признак обязательности поля.
    /// Обязательные поля помечаются символом '*' в метке.
    void setRequired(bool required);

    /// Обязательно ли поле.
    bool isRequired() const noexcept { return required_; }

    /// Установить всплывающую подсказку (QToolTip).
    void setTooltip(const QString& tooltip);

    /// Установить текст метки (по умолчанию — из конструктора).
    void setLabelText(const QString& text);

    /// Установить постоянную подсказку под полем (hint).
    /// Отображается серым, скрывается при появлении ошибки.
    void setHint(const QString& hint);

signals:
    /// Значение поля изменилось (любое).
    void valueChanged();

protected:
    /// Указатель на виджет поля (для QSS-подсветки ошибок).
    virtual QWidget* inputWidget() const = 0;

    /// Правило валидации значения.
    /// @param error Текст ошибки (заполняется при false).
    /// @return true, если значение валидно.
    virtual bool validateValue(QString& error) const = 0;

    /// Вызывается при изменении значения в наследниках.
    /// Сбрасывает ошибку и эмитит valueChanged.
    void onInputChanged();

    // ---- UI-компоненты, доступные наследникам ----
    QLabel* errorLabel_{nullptr};   ///< Строка ошибки (красная).
    QLabel* hintLabel_{nullptr};    ///< Постоянная подсказка (серая).

private:
    bool hasError_{false};
    bool required_{false};
};

// =====================================================================
// Текстовое поле
// =====================================================================

/// Текстовое поле ввода.
///
/// Поддерживает:
///   - ограничение максимальной длины;
///   - валидацию по регулярному выражению (`setPattern`).
class TextInput : public ValidatedField {
    Q_OBJECT

public:
    explicit TextInput(const QString& label,
                       QWidget* parent = nullptr);
    ~TextInput() override;

    TextInput(const TextInput&)            = delete;
    TextInput& operator=(const TextInput&) = delete;

    // ---- Значение ----

    QString value() const;
    void    setValue(const QString& value);
    void    clear();

    // ---- Настройка ----

    void setPlaceholder(const QString& placeholder);
    void setMaxLength(int length);

    /// Установить шаблон валидации по регулярному выражению.
    /// @param regexPattern Строка QRegularExpression.
    /// @param errorMessage Текст ошибки при несоответствии.
    void setPattern(const QString& regexPattern,
                    const QString& errorMessage);

    /// Показать ли счётчик символов (справа под полем).
    void setShowCounter(bool show);

protected:
    QWidget* inputWidget() const override;
    bool     validateValue(QString& error) const override;

private:
    QLabel*    label_{nullptr};
    QLineEdit* edit_{nullptr};
    QLabel*    counterLabel_{nullptr};
    int        maxLength_{256};
    QString    pattern_;
    QString    patternError_;
    bool       showCounter_{false};
};

// =====================================================================
// Целочисленное поле
// =====================================================================

/// Поле ввода целого числа.
/// Использует QSpinBox с настраиваемым диапазоном и суффиксом.
class IntegerInput : public ValidatedField {
    Q_OBJECT

public:
    explicit IntegerInput(const QString& label,
                          QWidget* parent = nullptr);
    ~IntegerInput() override;

    IntegerInput(const IntegerInput&)            = delete;
    IntegerInput& operator=(const IntegerInput&) = delete;

    int  value() const;
    void setValue(int value);

    void setRange(int min, int max);
    void setSuffix(const QString& suffix);
    void setSingleStep(int step);
    void setGroupSeparator(bool show);

protected:
    QWidget* inputWidget() const override;
    bool     validateValue(QString& error) const override;

private:
    QLabel*   label_{nullptr};
    QSpinBox* spin_{nullptr};
};

// =====================================================================
// Вещественное поле
// =====================================================================

/// Поле ввода вещественного числа.
/// Использует QDoubleSpinBox с настраиваемой точностью.
class DoubleInput : public ValidatedField {
    Q_OBJECT

public:
    explicit DoubleInput(const QString& label,
                         QWidget* parent = nullptr);
    ~DoubleInput() override;

    DoubleInput(const DoubleInput&)            = delete;
    DoubleInput& operator=(const DoubleInput&) = delete;

    double value() const;
    void   setValue(double value);

    void setRange(double min, double max);
    void setDecimals(int decimals);
    void setSuffix(const QString& suffix);
    void setSingleStep(double step);

protected:
    QWidget* inputWidget() const override;
    bool     validateValue(QString& error) const override;

private:
    QLabel*         label_{nullptr};
    QDoubleSpinBox* spin_{nullptr};
};

// =====================================================================
// Выпадающий список
// =====================================================================

/// Поле выбора из выпадающего списка.
/// Позволяет связать с каждым элементом произвольные данные (QVariant).
class ComboInput : public ValidatedField {
    Q_OBJECT

public:
    explicit ComboInput(const QString& label,
                        QWidget* parent = nullptr);
    ~ComboInput() override;

    ComboInput(const ComboInput&)            = delete;
    ComboInput& operator=(const ComboInput&) = delete;

    // ---- Управление элементами ----

    void    addItem(const QString& text,
                    const QVariant& data = QVariant());
    void    clearItems();
    int     count() const;

    // ---- Значение ----

    int      currentIndex() const;
    QString  currentText()  const;
    QVariant currentData()  const;

    void setCurrentIndex(int index);

    /// Найти индекс по данным. Возвращает -1, если не найдено.
    int findByData(const QVariant& data) const;

protected:
    QWidget* inputWidget() const override;
    bool     validateValue(QString& error) const override;

private:
    QLabel*    label_{nullptr};
    QComboBox* combo_{nullptr};
};

// =====================================================================
// Поле выбора файла
// =====================================================================

/// Поле ввода пути к файлу с кнопкой «Обзор...».
///
/// Валидация ограничивается проверкой «выбран ли файл»; полная
/// проверка (сигнатура, размер, симлинк) выполняется Validator ядра.
class FileInput : public ValidatedField {
    Q_OBJECT

public:
    explicit FileInput(const QString& label,
                       QWidget* parent = nullptr);
    ~FileInput() override;

    FileInput(const FileInput&)            = delete;
    FileInput& operator=(const FileInput&) = delete;

    QString value() const;
    void    setValue(const QString& path);
    void    clear();

    /// Установить фильтр файлов (для QFileDialog).
    /// Пример: "2D-чертежи (*.jpg *.pdf *.dxf);;Все файлы (*.*)".
    void setFilter(const QString& filter);

    /// Установить заголовок диалога выбора файла.
    void setDialogTitle(const QString& title);

    /// Сделать поле только для чтения (без кнопки «Обзор...»).
    void setReadOnly(bool readOnly);

signals:
    /// Пользователь выбрал файл (эмитится после setValue).
    void fileChosen(const QString& path);

protected:
    QWidget* inputWidget() const override;
    bool     validateValue(QString& error) const override;

private slots:
    void onBrowseClicked();

private:
    QLabel*      label_{nullptr};
    QLineEdit*   edit_{nullptr};
    QPushButton* browse_{nullptr};
    QString      filter_;
    QString      dialogTitle_;
};

// =====================================================================
// Поле выбора каталога
// =====================================================================

/// Поле ввода пути к каталогу с кнопкой «Выбрать...».
class DirectoryInput : public ValidatedField {
    Q_OBJECT

public:
    explicit DirectoryInput(const QString& label,
                            QWidget* parent = nullptr);
    ~DirectoryInput() override;

    DirectoryInput(const DirectoryInput&)            = delete;
    DirectoryInput& operator=(const DirectoryInput&) = delete;

    QString value() const;
    void    setValue(const QString& path);
    void    clear();

    /// Установить заголовок диалога выбора каталога.
    void setDialogTitle(const QString& title);

    /// Сделать поле только для чтения (без кнопки «Выбрать...»).
    void setReadOnly(bool readOnly);

signals:
    /// Пользователь выбрал каталог (эмитится после setValue).
    void directoryChosen(const QString& path);

protected:
    QWidget* inputWidget() const override;
    bool     validateValue(QString& error) const override;

private slots:
    void onBrowseClicked();

private:
    QLabel*      label_{nullptr};
    QLineEdit*   edit_{nullptr};
    QPushButton* browse_{nullptr};
    QString      dialogTitle_;
};

} // namespace tp3d::ui::forms