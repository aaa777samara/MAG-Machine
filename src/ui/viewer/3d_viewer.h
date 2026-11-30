// src/ui/viewer/3d_viewer.h
// Встроенный 3D-viewer на базе OpenCASCADE V3d + Qt.
// Контролируемые аспекты качества: UI/UX, интеграция, эргономика.
//
// Принципы:
//   - единственная точка работы с V3d_View / AIS_InteractiveContext;
//   - все внешние зависимости (OpenCASCADE V3d, AIS) скрыты в .cpp;
//   - приём модели — через TopoDS_Shape; траектории — через MeshData;
//   - копирование запрещено (QWidget + pimpl).

#pragma once

#include <QWidget>
#include <QString>

#include <memory>
#include <vector>

#include <TopoDS_Shape.hxx>

#include "../core/geometry/geometry_engine.h"

class QContextMenuEvent;
class QMouseEvent;
class QPaintEvent;
class QResizeEvent;
class QWheelEvent;

namespace tp3d::ui {

/// Встроенный 3D-viewer для отображения модели и траекторий УП.
///
/// Возможности:
///   - отображение TopoDS_Shape в режимах Shaded / Wireframe / HLR;
///   - встроенная триада осей, настройка проекции (ортографическая / перспективная);
///   - управление камерой: вращение (ЛКМ), панорама (СКМ / Shift+ЛКМ),
///     зум (колесо), стандартные виды (спереди, сверху, изометрия);
///   - отображение траекторий УП поверх модели (полилинии из MeshData);
///   - контекстное меню с режимами отображения, проекциями и видами;
///   - сохранение скриншота в файл (.png/.jpg/.bmp).
///
/// Viewer не читает файлы и не работает с БД — он получает уже
/// провалидированные данные (TopoDS_Shape, MeshData).
class Viewer3D : public QWidget {
    Q_OBJECT

public:
    /// Режим отображения модели.
    enum class DisplayMode {
        Shaded,        ///< Тонированный (без рёбер).
        Wireframe,     ///< Каркасный.
        ShadedEdges,   ///< Тонированный + рёбра (по умолчанию).
        Hidden         ///< Удаление невидимых линий (HLR).
    };

    /// Тип проекции камеры.
    enum class ProjectionMode {
        Orthographic,  ///< Ортографическая (по умолчанию).
        Perspective    ///< Перспективная.
    };

    explicit Viewer3D(QWidget* parent = nullptr);
    ~Viewer3D() override;

    // Копирование запрещено — QWidget + внутренний графический контекст.
    Viewer3D(const Viewer3D&)            = delete;
    Viewer3D& operator=(const Viewer3D&) = delete;

    // -----------------------------------------------------------------
    // Работа с моделью
    // -----------------------------------------------------------------

    /// Установить 3D-модель для отображения.
    /// Предыдущая модель и траектории удаляются.
    /// Автоматически выполняется fitToView().
    void setShape(const TopoDS_Shape& shape);

    /// Очистить viewer (удалить модель и траектории).
    void clear();

    /// Есть ли в viewer модель.
    bool hasShape() const noexcept { return hasShape_; }

    // -----------------------------------------------------------------
    // Траектории УП
    // -----------------------------------------------------------------

    /// Установить траектории УП (полилинии из UpGenerator).
    /// Предыдущие траектории удаляются.
    void setToolpaths(const std::vector<geometry::MeshData>& paths);

    /// Удалить все траектории.
    void clearToolpaths();

    /// Показать / скрыть траектории УП.
    void setToolpathsVisible(bool visible);

    /// Видимы ли траектории.
    bool toolpathsVisible() const noexcept { return toolpathsVisible_; }

    // -----------------------------------------------------------------
    // Камера
    // -----------------------------------------------------------------

    /// Сбросить камеру к изометрическому виду и сбросить масштаб.
    void resetCamera();

    /// Вписать модель в окно (FitAll) с небольшим отступом.
    void fitToView();

    /// Установить тип проекции.
    void setProjection(ProjectionMode mode);

    /// Текущая проекция.
    ProjectionMode projection() const noexcept { return projection_; }

    /// Установить стандартный вид (спереди, сзади, сверху, снизу, слева,
    /// справа, изометрия). Использует enum OpenCASCADE V3d_TypeOfOrientation.
    void setStandardView(int v3dOrientation);

    // -----------------------------------------------------------------
    // Отображение
    // -----------------------------------------------------------------

    /// Установить режим отображения модели.
    void setDisplayMode(DisplayMode mode);

    /// Текущий режим отображения.
    DisplayMode displayMode() const noexcept { return displayMode_; }

    /// Включить / выключить градиентный фон.
    void setBackgroundGradient(bool enable);

    /// Показать / скрыть триаду осей в левом нижнем углу.
    void setTriedronVisible(bool visible);

    // -----------------------------------------------------------------
    // Экспорт
    // -----------------------------------------------------------------

    /// Сохранить скриншот текущего вида.
    /// Формат определяется расширением (.png, .jpg, .bmp).
    /// @return true при успешной записи.
    bool saveSnapshot(const QString& path) const;

public slots:
    /// Перерисовать сцену (вызывается после изменений).
    void updateView();

protected:
    // ---- События Qt ----
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    /// Инициализация графического контекста OpenCASCADE.
    void setupView();

    /// Освобождение ресурсов (вызывается из деструктора).
    void disposeContext();

    /// Применить текущий displayMode_ к контексту.
    void applyDisplayMode();

    /// Удалить все объекты траекторий из контекста.
    void removeToolpathObjects();

    /// Построить контекстное меню.
    void buildContextMenu(QContextMenuEvent* event);

    class Impl;
    std::unique_ptr<Impl> d_;

    // -----------------------------------------------------------------
    // Состояние
    // -----------------------------------------------------------------

    bool                hasShape_{false};         ///< Модель загружена.
    bool                toolpathsVisible_{true};  ///< Видимость траекторий.
    DisplayMode         displayMode_{DisplayMode::ShadedEdges};
    ProjectionMode      projection_{ProjectionMode::Orthographic};
};

} // namespace tp3d::ui