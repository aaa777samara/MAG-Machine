// src/ui/viewer/3d_viewer.cpp
// Встроенный 3D-viewer на базе OpenCASCADE V3d + Qt.
// Контролируемые аспекты качества: UI/UX, интеграция, эргономика.

#include "3d_viewer.h"

#include <QAction>
#include <QApplication>
#include <QColor>
#include <QContextMenuEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPixmap>
#include <QResizeEvent>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <string>

// --- OpenCASCADE: V3d, AIS, графика ---
#include <AIS_DisplayMode.hxx>
#include <AIS_InteractiveContext.hxx>
#include <AIS_InteractiveObject.hxx>
#include <AIS_Shape.hxx>
#include <Aspect_DisplayConnection.hxx>
#include <Aspect_Handle.hxx>
#include <Graphic3d_Camera.hxx>
#include <OpenGl_GraphicDriver.hxx>
#include <Prs3d_Drawer.hxx>
#include <Prs3d_LineAspect.hxx>
#include <Prs3d_ShadingAspect.hxx>
#include <Quantity_Color.hxx>
#include <Quantity_NameOfColor.hxx>
#include <Standard_Failure.hxx>
#include <V3d_AmbientLight.hxx>
#include <V3d_DirectionalLight.hxx>
#include <V3d_TypeOfOrientation.hxx>
#include <V3d_View.hxx>
#include <V3d_Viewer.hxx>
#include <WNT_Window.hxx>

// --- OpenCASCADE: построение полилиний траекторий ---
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Pnt.hxx>

#if defined(__linux__)
#  include <Xw_Window.hxx>
#endif

namespace tp3d::ui {

// =====================================================================
// Pimpl
// =====================================================================

class Viewer3D::Impl {
public:
    Handle(V3d_Viewer)             viewer;
    Handle(V3d_View)               view;
    Handle(AIS_InteractiveContext) context;
    Handle(AIS_Shape)              shape;

    // Список объектов траекторий УП.
    std::vector<Handle(AIS_InteractiveObject)> toolpathObjects;

    // Состояние мыши.
    bool   rotating{false};
    bool   panning{false};
    QPoint lastPos;
};

// =====================================================================
// Внутренние утилиты
// =====================================================================

namespace {

// Конвертация MeshData → TopoDS_Wire для отображения.
// Возвращает пустой wire при некорректных данных.
TopoDS_Wire meshToWire(const geometry::MeshData& mesh) {
    if (mesh.vertices.size() < 6) return TopoDS_Wire();

    const std::size_t pointCount = mesh.vertices.size() / 3;
    if (pointCount < 2) return TopoDS_Wire();

    try {
        BRepBuilderAPI_MakePolygon poly;
        for (std::size_t i = 0; i < pointCount; ++i) {
            poly.Add(gp_Pnt(
                static_cast<double>(mesh.vertices[i * 3 + 0]),
                static_cast<double>(mesh.vertices[i * 3 + 1]),
                static_cast<double>(mesh.vertices[i * 3 + 2])));
        }
        // Не закрываем: траектория — открытая полилиния.
        if (!poly.IsDone()) return TopoDS_Wire();
        return poly.Wire();
    } catch (const Standard_Failure&) {
        return TopoDS_Wire();
    }
}

// Цвета элементов отображения.
Quantity_Color faceColor() {
    return { 0.75, 0.78, 0.85, Quantity_TOC_RGB };
}
Quantity_Color edgeColor() {
    return { 0.15, 0.15, 0.20, Quantity_TOC_RGB };
}
Quantity_Color toolpathColor() {
    return { 1.00, 0.45, 0.00, Quantity_TOC_RGB };   // оранжевый
}
Quantity_Color rapidColor() {
    return { 0.20, 0.80, 0.20, Quantity_TOC_RGB };   // зелёный (зарезервирован)
}

} // namespace

// =====================================================================
// Конструктор / деструктор
// =====================================================================

Viewer3D::Viewer3D(QWidget* parent)
    : QWidget(parent),
      d_(std::make_unique<Impl>()) {

    setAttribute(Qt::WA_PaintOnScreen);
    setAttribute(Qt::WA_NoSystemBackground);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(320, 240);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    setupView();
}

Viewer3D::~Viewer3D() {
    disposeContext();
}

// =====================================================================
// Инициализация графического контекста
// =====================================================================

void Viewer3D::setupView() {
    try {
        Handle(Aspect_DisplayConnection) displayConnection =
            new Aspect_DisplayConnection();

        Handle(OpenGl_GraphicDriver) driver =
            new OpenGl_GraphicDriver(displayConnection, Standard_False);
        driver->ChangeOptions().buffersNoSwap = Standard_True;

        d_->viewer = new V3d_Viewer(driver);
        d_->viewer->SetDefaultLights();
        d_->viewer->SetLightOn();

        d_->context = new AIS_InteractiveContext(d_->viewer);
        d_->context->SetDisplayMode(AIS_Shaded, Standard_False);

        d_->view = d_->viewer->CreateView();

        // ---- Окно под текущий виджет ----
#if defined(_WIN32)
        Handle(WNT_Window) window =
            new WNT_Window(reinterpret_cast<Aspect_Handle>(winId()));
        d_->view->SetWindow(window);
        if (!window->IsMapped()) window->Map();
#elif defined(__linux__)
        Handle(Xw_Window) window = new Xw_Window(
            d_->view->Viewer()->Driver()->GetDisplayConnection(),
            static_cast<Aspect_Drawable>(winId()));
        d_->view->SetWindow(window);
        if (!window->IsMapped()) window->Map();
#else
#  error "Viewer3D: unsupported platform"
#endif

        // ---- Фон и триада ----
        d_->view->SetBackgroundColor(Quantity_NOC_GRAY20);
        d_->view->SetImmediateUpdate(Standard_False);
        d_->view->TriedronDisplay(Aspect_TOTP_LEFT_LOWER,
                                  Quantity_NOC_WHITE, 0.1);

        applyDisplayMode();
    } catch (const Standard_Failure& e) {
        qCritical() << "Ошибка инициализации 3D-viewer:"
                    << e.GetMessageString();
    }
}

void Viewer3D::disposeContext() {
    if (!d_) return;

    try {
        if (d_->context) {
            d_->context->RemoveAll(Standard_False);
        }
        d_->toolpathObjects.clear();
        d_->shape.Nullify();
        if (d_->view)   d_->view->Remove();
        if (d_->viewer) d_->viewer->Remove();
    } catch (const Standard_Failure&) {
        // Деструктор не должен бросать исключения.
    }
}

// =====================================================================
// События Qt
// =====================================================================

void Viewer3D::paintEvent(QPaintEvent*) {
    if (d_->view) {
        try {
            d_->view->Redraw();
        } catch (const Standard_Failure&) {
            // Игнорируем ошибки отрисовки — UI не должен падать.
        }
    }
}

void Viewer3D::resizeEvent(QResizeEvent*) {
    if (d_->view) {
        try {
            d_->view->MustBeResized();
        } catch (const Standard_Failure&) {
        }
    }
}

void Viewer3D::updateView() {
    if (d_->view) {
        try {
            d_->view->Redraw();
        } catch (const Standard_Failure&) {
        }
    }
    update();
}

// =====================================================================
// Управление мышью
// =====================================================================

void Viewer3D::mousePressEvent(QMouseEvent* event) {
    d_->lastPos = event->pos();

    if (event->button() == Qt::LeftButton) {
        if (event->modifiers() & Qt::ShiftModifier) {
            d_->panning = true;
        } else {
            d_->rotating = true;
        }
    } else if (event->button() == Qt::MiddleButton) {
        d_->panning = true;
    } else if (event->button() == Qt::RightButton) {
        // Контекстное меню обрабатывается в contextMenuEvent.
        return;
    }
}

void Viewer3D::mouseReleaseEvent(QMouseEvent*) {
    d_->rotating = false;
    d_->panning  = false;
}

void Viewer3D::mouseMoveEvent(QMouseEvent* event) {
    if (!d_->view) return;

    const QPoint delta = event->pos() - d_->lastPos;
    d_->lastPos = event->pos();

    try {
        if (d_->rotating) {
            d_->view->Rotation(delta.x(), delta.y());
            updateView();
        } else if (d_->panning) {
            d_->view->Pan(delta.x(), -delta.y());
            updateView();
        }
    } catch (const Standard_Failure&) {
        // Игнорируем: пользователь может дернуть мышь слишком быстро.
    }
}

void Viewer3D::wheelEvent(QWheelEvent* event) {
    if (!d_->view) return;

    const int steps = event->angleDelta().y() / 120;
    if (steps == 0) return;

    // Zoom: шаг 1.1 в каждую сторону.
    const double factor = (steps > 0) ? 1.1 : 1.0 / 1.1;

    try {
        d_->view->SetZoom(factor, Standard_True);
        updateView();
    } catch (const Standard_Failure&) {
    }
}

void Viewer3D::contextMenuEvent(QContextMenuEvent* event) {
    buildContextMenu(event);
}

// =====================================================================
// Контекстное меню
// =====================================================================

void Viewer3D::buildContextMenu(QContextMenuEvent* event) {
    QMenu menu(this);

    // ---- Отображение ----
    auto* dispMenu = menu.addMenu(tr("Отображение"));
    dispMenu->addAction(tr("Тонированный"), this,
        [this] { setDisplayMode(DisplayMode::Shaded); });
    dispMenu->addAction(tr("Каркасный"), this,
        [this] { setDisplayMode(DisplayMode::Wireframe); });
    dispMenu->addAction(tr("Тонированный + рёбра"), this,
        [this] { setDisplayMode(DisplayMode::ShadedEdges); });
    dispMenu->addAction(tr("Скрытые линии"), this,
        [this] { setDisplayMode(DisplayMode::Hidden); });

    // ---- Проекция ----
    auto* projMenu = menu.addMenu(tr("Проекция"));
    projMenu->addAction(tr("Ортографическая"), this,
        [this] { setProjection(ProjectionMode::Orthographic); });
    projMenu->addAction(tr("Перспективная"), this,
        [this] { setProjection(ProjectionMode::Perspective); });

    menu.addSeparator();

    // ---- Вид ----
    auto* viewMenu = menu.addMenu(tr("Вид"));
    viewMenu->addAction(tr("Спереди"),   this,
        [this] { setStandardView(static_cast<int>(V3d_Yneg)); });
    viewMenu->addAction(tr("Сзади"),     this,
        [this] { setStandardView(static_cast<int>(V3d_Ypos)); });
    viewMenu->addAction(tr("Сверху"),    this,
        [this] { setStandardView(static_cast<int>(V3d_Zpos)); });
    viewMenu->addAction(tr("Снизу"),     this,
        [this] { setStandardView(static_cast<int>(V3d_Zneg)); });
    viewMenu->addAction(tr("Слева"),     this,
        [this] { setStandardView(static_cast<int>(V3d_Xneg)); });
    viewMenu->addAction(tr("Справа"),    this,
        [this] { setStandardView(static_cast<int>(V3d_Xpos)); });
    viewMenu->addAction(tr("Изометрия"), this,
        [this] { setStandardView(static_cast<int>(V3d_XposYnegZpos)); });

    menu.addSeparator();

    // ---- Траектории ----
    auto* tpAction = menu.addAction(tr("Показать траектории УП"));
    tpAction->setCheckable(true);
    tpAction->setChecked(d_->toolpathObjects.empty() ? false
                                                      : toolpathsVisible_);
    tpAction->setEnabled(!d_->toolpathObjects.empty());
    connect(tpAction, &QAction::toggled,
            this, &Viewer3D::setToolpathsVisible);

    menu.addSeparator();

    // ---- Камера ----
    menu.addAction(tr("Вписать в окно"),   this, &Viewer3D::fitToView);
    menu.addAction(tr("Сбросить камеру"),  this, &Viewer3D::resetCamera);

    menu.addSeparator();

    // ---- Скриншот ----
    menu.addAction(tr("Сохранить скриншот..."), this, [this] {
        const QString path = QFileDialog::getSaveFileName(
            this, tr("Сохранить скриншот"),
            QString(), tr("PNG (*.png);;JPEG (*.jpg);;BMP (*.bmp)"));
        if (!path.isEmpty()) saveSnapshot(path);
    });

    menu.exec(event->globalPos());
}

// =====================================================================
// Работа с моделью
// =====================================================================

void Viewer3D::setShape(const TopoDS_Shape& shape) {
    if (!d_->context || shape.IsNull()) return;

    try {
        d_->context->RemoveAll(Standard_False);
        d_->toolpathObjects.clear();

        d_->shape = new AIS_Shape(shape);
        d_->shape->SetColor(faceColor());
        d_->shape->SetTransparency(0.0);

        const Handle(Prs3d_Drawer)& drawer = d_->shape->Attributes();
        if (!drawer.IsNull()) {
            drawer->SetFaceBoundaryDraw(Standard_True);
            drawer->FaceBoundaryAspect()->SetColor(edgeColor());
            drawer->FaceBoundaryAspect()->SetWidth(1.0);
        }

        d_->context->Display(
            d_->shape, AIS_Shaded,
            AIS_Shape::SelectionMode(TopAbs_SHAPE),
            Standard_False);

        applyDisplayMode();
        hasShape_ = true;
        fitToView();
    } catch (const Standard_Failure& e) {
        qWarning() << "Не удалось отобразить модель:"
                   << e.GetMessageString();
        hasShape_ = false;
    }
}

void Viewer3D::clear() {
    if (!d_->context) return;

    try {
        d_->context->RemoveAll(Standard_False);
    } catch (const Standard_Failure&) {
    }

    d_->shape.Nullify();
    d_->toolpathObjects.clear();
    hasShape_ = false;
    updateView();
}

// =====================================================================
// Траектории УП
// =====================================================================

void Viewer3D::setToolpaths(const std::vector<geometry::MeshData>& paths) {
    if (!d_->context) return;

    removeToolpathObjects();

    try {
        for (const auto& mesh : paths) {
            const TopoDS_Wire wire = meshToWire(mesh);
            if (wire.IsNull()) continue;

            Handle(AIS_Shape) aisWire = new AIS_Shape(wire);

            // Траектория — каркасный режим, оранжевый цвет, толщина 2.
            aisWire->SetColor(toolpathColor());
            aisWire->SetWidth(2.0);
            aisWire->SetDisplayMode(AIS_WireFrame);

            d_->context->Display(aisWire, AIS_WireFrame,
                                 AIS_Shape::SelectionMode(TopAbs_SHAPE),
                                 Standard_False);
            d_->context->Deactivate(aisWire);

            d_->toolpathObjects.push_back(aisWire);
        }
        toolpathsVisible_ = !d_->toolpathObjects.empty();
    } catch (const Standard_Failure& e) {
        qWarning() << "Не удалось отобразить траектории:"
                   << e.GetMessageString();
    }

    updateView();
}

void Viewer3D::clearToolpaths() {
    removeToolpathObjects();
    updateView();
}

void Viewer3D::removeToolpathObjects() {
    if (!d_->context) return;

    try {
        for (const auto& obj : d_->toolpathObjects) {
            if (!obj.IsNull()) {
                d_->context->Remove(obj, Standard_False);
            }
        }
    } catch (const Standard_Failure&) {
    }
    d_->toolpathObjects.clear();
}

void Viewer3D::setToolpathsVisible(bool visible) {
    if (!d_->context) return;

    toolpathsVisible_ = visible;

    try {
        for (const auto& obj : d_->toolpathObjects) {
            if (obj.IsNull()) continue;
            if (visible) {
                d_->context->Display(obj, Standard_False);
                d_->context->Deactivate(obj);
            } else {
                d_->context->Erase(obj, Standard_False);
            }
        }
    } catch (const Standard_Failure&) {
    }

    updateView();
}

// =====================================================================
// Камера
// =====================================================================

void Viewer3D::resetCamera() {
    if (!d_->view) return;

    try {
        d_->view->SetProj(V3d_XposYnegZpos);
        d_->view->Reset();
        updateView();
    } catch (const Standard_Failure&) {
    }
}

void Viewer3D::fitToView() {
    if (!d_->view) return;

    try {
        if (hasShape_ || !d_->toolpathObjects.empty()) {
            d_->view->FitAll(0.01, Standard_False);
            d_->view->ZFitAll();
        } else {
            d_->view->Reset();
        }
        updateView();
    } catch (const Standard_Failure&) {
    }
}

void Viewer3D::setProjection(ProjectionMode mode) {
    if (!d_->view) return;

    projection_ = mode;

    try {
        if (mode == ProjectionMode::Orthographic) {
            d_->view->Camera()->SetProjectionType(
                Graphic3d_Camera::Projection_Orthographic);
        } else {
            d_->view->Camera()->SetProjectionType(
                Graphic3d_Camera::Projection_Perspective);
        }
        updateView();
    } catch (const Standard_Failure&) {
    }
}

void Viewer3D::setStandardView(int v3dOrientation) {
    if (!d_->view) return;

    try {
        d_->view->SetProj(static_cast<V3d_TypeOfOrientation>(v3dOrientation));
        fitToView();
    } catch (const Standard_Failure&) {
    }
}

// =====================================================================
// Отображение
// =====================================================================

void Viewer3D::setDisplayMode(DisplayMode mode) {
    displayMode_ = mode;
    applyDisplayMode();
    updateView();
}

void Viewer3D::applyDisplayMode() {
    if (!d_->context) return;

    try {
        switch (displayMode_) {
        case DisplayMode::Shaded:
            d_->context->SetDisplayMode(AIS_Shaded, Standard_False);
            if (!d_->shape.IsNull()) {
                d_->shape->Attributes()->SetFaceBoundaryDraw(Standard_False);
            }
            break;

        case DisplayMode::Wireframe:
            d_->context->SetDisplayMode(AIS_WireFrame, Standard_False);
            break;

        case DisplayMode::ShadedEdges:
            d_->context->SetDisplayMode(AIS_Shaded, Standard_False);
            if (!d_->shape.IsNull()) {
                d_->shape->Attributes()->SetFaceBoundaryDraw(Standard_True);
            }
            break;

        case DisplayMode::Hidden:
            d_->context->SetDisplayMode(AIS_HLR, Standard_False);
            break;
        }
        d_->context->UpdateCurrentViewer();
    } catch (const Standard_Failure&) {
    }
}

void Viewer3D::setBackgroundGradient(bool enable) {
    if (!d_->view) return;

    try {
        if (enable) {
            d_->view->SetBgGradientColors(
                Quantity_NOC_GRAY30,
                Quantity_NOC_GRAY90,
                Aspect_GFM_VER,
                Standard_True);
        } else {
            d_->view->SetBackgroundColor(Quantity_NOC_GRAY20);
        }
        updateView();
    } catch (const Standard_Failure&) {
    }
}

void Viewer3D::setTriedronVisible(bool visible) {
    if (!d_->view) return;

    try {
        if (visible) {
            d_->view->TriedronDisplay(Aspect_TOTP_LEFT_LOWER,
                                      Quantity_NOC_WHITE, 0.1);
        } else {
            d_->view->TriedronErase();
        }
        updateView();
    } catch (const Standard_Failure&) {
    }
}

// =====================================================================
// Экспорт
// =====================================================================

bool Viewer3D::saveSnapshot(const QString& path) const {
    if (!d_->view || path.isEmpty()) return false;

    try {
        const std::string p = path.toStdString();
        return d_->view->Dump(p.c_str()) ? true : false;
    } catch (const Standard_Failure&) {
        return false;
    }
}

} // namespace tp3d::ui