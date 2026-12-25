#pragma once

#include "../edit/scene3d.h"

#include <QElapsedTimer>
#include <QPointF>
#include <QTimer>
#include <QWidget>

#include <functional>

class QPointerEvent;

/// A painted 3D scene up close: the model with its paint, turned and
/// painted with the mouse or a pen.
class Paint3DCanvas : public QWidget
{
public:
    enum class Tool
    {
        Paint,
        Erase,
        /// Moves the scene's models about.
        Place
    };

    std::function<void()> changed;
    /// A model was put somewhere else.
    std::function<void(size_t item, const painted3d::Placement& placement)> placed;
    /// A stroke was painted, or strokes were rubbed out: one step to undo.
    std::function<void(const char* what)> painted;
    std::function<void(const QString&)> say;
    painted3d::HandBrush brush;
    /// Shows the model under the paint, and in its own colors.
    bool guide = true;
    bool materials = false;
    /// The stage's width over its height, to mark what a camera takes in.
    double aspect = 0.0;

    Paint3DCanvas();

    /// Shows \a scene, from \a orbit and in \a air, or nothing for null.
    void show(fla::scene3d::ScenePtr scene, const painted3d::Orbit& orbit, const painted3d::RenderSettings& air);
    const fla::scene3d::ScenePtr& scene() const { return _scene; }
    void setOrbit(const painted3d::Orbit& orbit);
    void setAir(const painted3d::RenderSettings& air);
    /// The ways keyframed models go, shown while placing: a point for each
    /// frame, and which of them are keyframes.
    struct Way
    {
        std::vector<painted3d::Vec3> points;
        std::vector<size_t> keys;
    };
    void setWays(std::vector<Way> ways);
    /// The model last taken hold of.
    size_t lastPlaced() const { return _carried; }
    /// How the models stand and what moment of their clips it is.
    void setPose(const painted3d::Pose& pose);
    Tool tool() const { return _tool; }
    void setTool(Tool tool);
    const painted3d::Orbit& orbit() const { return _orbit; }

    bool busy() const { return _drag != Drag::None; }
    void setSpinning(bool on);
    bool spinning() const { return _spin.isActive(); }
    /// Looks at what is under the pointer.
    void focusOn(const QPointF& at);
    void fit();
    /// Lets go of whatever the pointer is doing.
    void end();

protected:
    void paintEvent(QPaintEvent*) override;

    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void tabletEvent(QTabletEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void leaveEvent(QEvent*) override;
    void focusOutEvent(QFocusEvent* event) override;

private:
    enum class Drag
    {
        None,
        /// Pressed with the brush, not on the model yet.
        Reach,
        Paint,
        Erase,
        Turn,
        Pan,
        Place
    };

    painted3d::Camera view() const;
    fla::BrushSample sample(const QPointF& at, double pressure, const QPointerEvent* event) const;

    void press(const QPointF& at, Qt::MouseButton button, Qt::KeyboardModifiers held, double pressure, const QPointerEvent* event);

    void move(const QPointF& at, double pressure, const QPointerEvent* event);

    void rub(const QPointF& at);

    /// The ray through a point of the window, ahead by one.
    painted3d::Vec3 rayAt(const QPointF& at) const;
    void pickUp(const QPointF& at);
    void carry(const QPointF& at, Qt::KeyboardModifiers held);

    /// The stroke in hand, as far as it has come.
    void handOverStroke() { _scene->changed(_scene->painting.strokeStart()); }
    void tell();
    void drawWays(QPainter& painter) const;

    fla::scene3d::ScenePtr _scene;
    painted3d::Orbit _orbit;
    painted3d::RenderSettings _air;
    painted3d::Pose _pose;
    std::vector<Way> _ways;

    /// The model being moved: where it stood and where it was taken hold of.
    size_t _carried = 0;
    painted3d::Placement _stood;
    painted3d::Vec3 _hold;
    QPointF _heldAt;

    Tool _tool = Tool::Paint;
    Drag _drag = Drag::None;
    Qt::MouseButton _button = Qt::NoButton;
    QPointF _at;
    QPointF _rubbedAt;
    bool _over = false;
    bool _eraserEnd = false;
    QTimer _spin;
    QElapsedTimer _spinClock;
};
