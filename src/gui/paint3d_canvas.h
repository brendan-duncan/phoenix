#pragma once

#include "../edit/scene3d.h"
#include "../paint3d/edges.h"

#include <QElapsedTimer>
#include <QPointF>
#include <QTimer>
#include <QWidget>

#include <functional>
#include <optional>
#include <random>
#include <vector>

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
        /// Picks the scene's models and moves, turns and resizes them.
        Place,
        /// Puts copies of those picked where it goes.
        Stamp,
        /// Picks strokes and bends, moves and recolors them.
        Strokes
    };
    /// What the handles on the models picked do.
    enum class Handles
    {
        Move,
        Turn,
        Size
    };

    std::function<void()> changed;
    /// Models were put somewhere else: one step to undo.
    std::function<void(const fla::scene3d::Placements& to)> placed;
    /// Copies of models are to be made.
    std::function<void(const std::vector<fla::scene3d::Copy>& copies)> stamped;
    /// A stroke was painted, or strokes were rubbed out: one step to undo.
    std::function<void(const char* what)> painted;
    std::function<void(const QString&)> say;
    painted3d::HandBrush brush;
    /// Shows the model under the paint, and in its own colors.
    bool guide = true;
    bool materials = false;
    /// And the edges of its triangles.
    bool wire = false;
    /// The drawings to show faintly besides the one there is, and whether
    /// strokes are painted on all of them.
    std::vector<uint32_t> skins;
    bool onAllDrawings = false;
    /// The stage's width over its height, to mark what a camera takes in.
    double aspect = 0.0;
    Handles handles = Handles::Move;
    /// The handles go along the model's own axes and not the scene's.
    bool ownAxes = false;
    /// Moves go by whole steps of \a step, turns by 15 degrees and sizes by
    /// whole steps or tenths. Ctrl on a handle turns that round.
    bool snap = false;
    double step = 1.0;
    /// A model that is dragged stands on whatever is under it.
    bool onSurfaces = false;
    /// Models that are moved come to rest corner to corner with others, or
    /// with a corner on another's edge.
    bool toEdges = false;
    /// Copies share the paint of what they are copies of.
    bool share = true;
    /// Stamped copies are turned and sized at random.
    bool vary = true;
    /// How far apart they are, against how wide they are.
    double spacing = 1.0;
    /// They stand square to the slope they are on and not upright.
    bool lean = false;
    /// They are strewn over a circle about the pointer so many pixels wide,
    /// or with 0 go where it points.
    double area = 0.0;

    Paint3DCanvas();

    /// Shows \a scene, from \a orbit and in \a air, or nothing for null.
    void show(fla::scene3d::ScenePtr scene, const painted3d::Orbit& orbit, const painted3d::RenderSettings& air);
    const fla::scene3d::ScenePtr& scene() const { return _scene; }
    void setOrbit(const painted3d::Orbit& orbit);
    void setAir(const painted3d::RenderSettings& air);
    const painted3d::RenderSettings& air() const { return _air; }
    /// The ways keyframed models and the camera go, shown while placing: a
    /// point for each frame, and the keyframes, where they are seen.
    struct Way
    {
        std::vector<painted3d::Vec3> points;
        std::vector<fla::scene3d::Knot> knots;
        /// The model, or -1 for the camera, and what that looks at on each
        /// of its keyframes.
        int item = -1;
        std::vector<painted3d::Vec3> targets;
    };
    void setWays(std::vector<Way> ways);
    /// What a hand does to a way: moves one of its keyframes or what the
    /// camera looks at there, or has it go through as \a way says, or by
    /// itself again.
    struct Bend
    {
        int item = -1;
        int frame = 0;
        painted3d::Vec3 by;
        painted3d::Vec3 targetBy;
        std::optional<painted3d::Vec3> way;
        bool straight = false;
    };
    /// Called again and again, from where it was at first, and at last with
    /// \a done.
    std::function<void(const Bend& bend, bool done)> bending;
    /// A keyframe was clicked: the playhead goes there.
    std::function<void(int frame)> goTo;
    /// The camera at the playhead, drawn along with its way.
    std::optional<painted3d::Camera> filming;
    /// The models picked, the one last taken hold of at the end.
    const std::vector<size_t>& picked() const { return _picked; }
    void setPicked(std::vector<size_t> items);
    void pickAll();
    /// Those that can't be picked in the window.
    void setLocked(std::vector<size_t> items);
    const std::vector<size_t>& locked() const { return _locked; }
    /// Where one stands, and the box around those given.
    const painted3d::Pose& pose() const { return _pose; }
    painted3d::Bounds boundsOf(const std::vector<size_t>& items) const;
    /// Lets each model picked down, or up, onto what is under it. False when
    /// there is nothing under any of them.
    bool drop();
    /// Moves them by so many steps along the scene's axes.
    void nudge(double x, double y, double z);
    /// The steps to begin with in a scene of this size.
    double fittingStep() const;
    /// How the models stand and what moment of their clips it is.
    void setPose(const painted3d::Pose& pose);
    Tool tool() const { return _tool; }
    void setTool(Tool tool);
    const painted3d::Orbit& orbit() const { return _orbit; }

    /// The strokes picked, the one last taken hold of at the end, each on the
    /// object it was picked on: its own, or a copy's.
    struct Chosen
    {
        size_t stroke = 0;
        uint32_t part = 0;
    };
    const std::vector<Chosen>& chosen();
    void chooseNone();
    /// Gives them the brush's color and opacity, makes them so many times as
    /// wide, or takes them away.
    void recolorChosen();
    void thickenChosen(double by);
    void eraseChosen();
    /// Has them show in that light, or paints their object full of strokes
    /// like them and says how many that was.
    void lightChosen(painted3d::SurfaceStroke::Light light);
    size_t fillLikeChosen();

    /// Whether a keyframe on a way is picked.
    bool shaping() const { return _tool == Tool::Place && pickedKnot(); }
    bool busy() const { return _drag != Drag::None; }
    void setSpinning(bool on);
    bool spinning() const { return _spin.isActive(); }
    /// Looks at what is under the pointer.
    void focusOn(const QPointF& at);
    void focusOnPicked();
    void fit();
    /// Finds what is bare to the camera over the whole shot, marks to show on
    /// the model; and whether they are shown.
    std::function<std::vector<painted3d::SurfaceStroke>()> findBare;
    void showBare(bool on);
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
        /// Pressed on a model, not moved yet; then moving it.
        Hold,
        Place,
        Handle,
        /// Pressed beside the models: a frame around some.
        Frame,
        Stamp,
        /// Pressed on a stroke, and then pulling it.
        Bend,
        /// On a way: a keyframe, what the camera looks at, or a handle that
        /// bends it.
        Knot
    };
    /// One of the handles: an axis (0 to 2) it goes along or about.
    struct Grip
    {
        enum class Kind
        {
            None,
            Axis,
            /// Over the two axes that are not its own.
            Level,
            Ring,
            Stretch,
            /// The size as a whole.
            Whole
        };
        Kind kind = Kind::None;
        int axis = 0;
        bool operator==(const Grip& o) const { return kind == o.kind && axis == o.axis; }
    };
    struct Lever
    {
        painted3d::Vec3 at;
        painted3d::Vec3 axes[3];
        /// How long they are, and how many units a pixel is there.
        double reach = 1.0;
        double pixel = 1.0;
    };

    painted3d::Camera view() const;
    fla::BrushSample sample(const QPointF& at, double pressure, const QPointerEvent* event) const;

    void press(const QPointF& at, Qt::MouseButton button, Qt::KeyboardModifiers held, double pressure, const QPointerEvent* event);

    void move(const QPointF& at, double pressure, const QPointerEvent* event);

    void rub(const QPointF& at);

    // In paint3d_strokes.cpp.
    void pickStroke(const QPointF& at, Qt::KeyboardModifiers held);
    void bendStrokes(const QPointF& at, Qt::KeyboardModifiers held);
    void letGoOfStrokes();
    void frameStrokes(const QPointF& at, bool add);
    void replaceStrokes(std::vector<std::pair<size_t, painted3d::SurfaceStroke>> with, const char* what);
    void drawChosen(QPainter& painter);

    /// The ray through a point of the window, ahead by one.
    painted3d::Vec3 rayAt(const QPointF& at) const;
    void pickUp(const QPointF& at, Qt::KeyboardModifiers held);
    void carry(const QPointF& at, Qt::KeyboardModifiers held);
    void pull(const QPointF& at, Qt::KeyboardModifiers held);
    /// Where a point is in the window; false when it is behind the eye.
    bool onScreen(const painted3d::Vec3& p, QPointF& at) const;
    /// The nearest place along a ray that isn't on a model picked, or when
    /// copies are stamped on one like it.
    painted3d::Hit under(const painted3d::Vec3& from, const painted3d::Vec3& ray, double least) const;
    bool isLikePicked(size_t item) const;
    bool isLocked(size_t item) const;
    bool isPicked(size_t item) const;
    /// The foot of the models picked, that they are turned and sized about.
    painted3d::Vec3 footOfPicked() const;
    bool lever(Lever& out) const;
    Grip gripAt(const QPointF& at) const;
    double toStep(double value) const;
    void stampAt(const QPointF& at);
    /// Whether one was put there.
    bool stampOne(const QPointF& at);
    /// The corners of the models picked, and those and the edges of the
    /// others, as they stand now.
    void gatherEdges();
    /// \a by, or the move near it that brings a corner to one of them. Only
    /// along \a ways, when there are any.
    painted3d::Vec3 ontoEdges(const painted3d::Vec3& by, const std::vector<painted3d::Vec3>& ways);
    void drawSnap(QPainter& painter) const;
    void frame(const QPointF& at, bool add);
    void hand(const std::vector<painted3d::Placement>& before);
    void drawPicked(QPainter& painter) const;
    void drawLever(QPainter& painter) const;
    void drawGrid(QPainter& painter) const;
    void drawStamps(QPainter& painter) const;
    void line(QPainter& painter, const painted3d::Vec3& a, const painted3d::Vec3& b) const;

    /// The stroke in hand, as far as it has come.
    void handOverStroke() { _scene->changed(_scene->painting.strokeStart()); }
    void tell();
    void drawWays(QPainter& painter) const;
    /// What of a way is under the pointer.
    struct Reach
    {
        enum class Kind
        {
            None,
            Knot,
            Target,
            /// The handles after it and before it.
            Ahead,
            Behind
        };
        Kind kind = Kind::None;
        int item = -1;
        int frame = 0;
    };
    Reach reachAt(const QPointF& at) const;
    const Way* wayOf(int item) const;
    /// The knot picked, and where its handles are: false for one there is no
    /// way to or from.
    const fla::scene3d::Knot* pickedKnot() const;
    bool handleOf(const fla::scene3d::Knot& knot, bool ahead, painted3d::Vec3& at) const;
    void bend(const QPointF& at, Qt::KeyboardModifiers held, bool done);

    fla::scene3d::ScenePtr _scene;
    painted3d::Orbit _orbit;
    painted3d::RenderSettings _air;
    painted3d::Pose _pose;
    std::vector<Way> _ways;
    /// The keyframe picked on one: with no item, none.
    static constexpr int kNoWay = -2;
    int _knotItem = kNoWay;
    int _knotFrame = 0;
    Reach _reach;
    fla::scene3d::Knot _knot;
    Bend _bend;

    std::vector<size_t> _picked;
    std::vector<size_t> _locked;
    std::vector<Chosen> _chosen;
    /// The marks where it is bare, as a scene on the same model.
    fla::scene3d::ScenePtr _bare;
    /// Those being pulled, as they are by now.
    std::vector<std::pair<size_t, painted3d::SurfaceStroke>> _bent;
    /// While they are moved: where they stood and where they were taken hold
    /// of, by the surface, by the foot or by a handle.
    std::vector<painted3d::Placement> _stood;
    painted3d::Vec3 _hold;
    painted3d::Vec3 _foot;
    QPointF _heldAt;
    size_t _touched = 0;
    bool _adding = false;
    Grip _grip;
    Grip _hot;
    Lever _lever;
    double _along = 0.0;
    double _turnedBy = 0.0;
    /// What it comes to so far, to read beside the pointer.
    QString _saying;
    struct Stamp
    {
        fla::scene3d::Copy copy;
        painted3d::Vec3 at;
        double radius = 0.0;
    };
    std::vector<Stamp> _stamps;
    std::vector<painted3d::Vec3> _ownCorners;
    std::vector<painted3d::Vec3> _corners;
    std::vector<std::pair<painted3d::Vec3, painted3d::Vec3>> _edges;
    /// The edges of each model, by the model they were looked for in.
    std::shared_ptr<const painted3d::Model> _edgesOf;
    std::vector<std::unique_ptr<painted3d::ModelEdges>> _edgesIn;
    /// Where one came to rest on another.
    bool _snapped = false;
    painted3d::Vec3 _snappedAt;
    std::mt19937 _chance{std::random_device{}()};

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
