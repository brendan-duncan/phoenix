#include "easel.h"
#include "gpu_painter.h"
#include "village.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QColorDialog>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLabel>
#include <QMainWindow>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QSlider>
#include <QStatusBar>
#include <QTabletEvent>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QWheelEvent>

#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>

/// A window to turn a 3D model round in and paint on it by hand:
///
///     painted3d_studio [model.glb or painting.paint3d] [--village] [--try folder]
///
/// With nothing named it opens the test village's model, and --village opens
/// it already painted. --try paints with made-up mouse and pen events, saves
/// pictures of the window in the folder and quits, to check it unseen.
namespace {

using namespace painted3d;

/// The model with its paint, turned and painted with the mouse or a pen.
class Canvas : public QWidget
{
public:
    enum class Tool
    {
        Paint,
        Erase
    };

    std::function<void()> changed;
    std::function<void(const QString&)> say;
    HandBrush brush;
    bool guide = true;

    Canvas()
    {
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        setAttribute(Qt::WA_OpaquePaintEvent);
        setMinimumSize(320, 200);
        setCursor(Qt::CrossCursor);
        _spin.setInterval(0);
        connect(&_spin, &QTimer::timeout, this, [this] {
            // By the clock, so that it turns as fast however long a frame takes.
            _orbit.rotate(std::min<qint64>(_spinClock.restart(), 100) * 0.02, 0.0);
            update();
        });
    }

    bool show(std::unique_ptr<Model> model, std::unique_ptr<Painting> painting, const Orbit& orbit, const RenderSettings& air,
        QString& error)
    {
        std::string why;
        std::unique_ptr<GpuPainter> painter = GpuPainter::make(*model, painting->strokes(), why);
        if (!painter)
        {
            error = QString::fromStdString(why);
            return false;
        }
        // The painter and the painting read the model: it goes last.
        _painter = std::move(painter);
        _painting = std::move(painting);
        _model = std::move(model);
        _orbit = orbit;
        _air = air;
        _drag = Drag::None;
        _failure.clear();
        tell();
        return true;
    }
    Painting* painting() const { return _painting.get(); }
    Tool tool() const { return _tool; }
    void setTool(Tool tool)
    {
        end();
        _tool = tool;
        update();
    }
    const Orbit& orbit() const { return _orbit; }

    void undo()
    {
        if (_painting && _drag == Drag::None)
            handOver(_painting->undo());
    }
    void redo()
    {
        if (_painting && _drag == Drag::None)
            handOver(_painting->redo());
    }
    void setSpinning(bool on)
    {
        end();
        _spinClock.restart();
        on ? _spin.start() : _spin.stop();
    }
    bool spinning() const { return _spin.isActive(); }
    /// Looks at what is under the pointer.
    void focusOn(const QPointF& at)
    {
        if (!_model)
            return;
        const Camera camera = view();
        const QPointF p = at * devicePixelRatioF();
        const CameraAxes axes = cameraAxes(camera);
        const double pixel = std::tan(camera.fov * 3.14159265358979 / 360.0) / (camera.height * 0.5);
        const Vec3 ray = axes.forward + axes.right * ((p.x() - camera.width * 0.5) * pixel)
            + axes.down * ((p.y() - camera.height * 0.5) * pixel);
        const Hit hit = _model->raycast(camera.eye, ray, camera.nearest, 1e6, -1, true);
        if (!hit.found)
            return;
        _orbit.target = camera.eye + ray * hit.distance;
        update();
    }
    void fit()
    {
        if (_model)
            _orbit.fit(_model->bounds());
        update();
    }
    /// Lets go of whatever the pointer is doing.
    void end()
    {
        if (_drag == Drag::Paint)
        {
            handOverStroke();
            _painting->finish();
            tell();
        }
        else if (_drag == Drag::Erase)
        {
            _painting->finishErase();
            tell();
        }
        _drag = Drag::None;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        if (_painter && _failure.isEmpty())
        {
            if (_drag == Drag::Paint)
                handOverStroke();
            GpuView how;
            how.guide = guide;
            GpuStats stats;
            std::string why;
            _picture = _painter->render(view(), _air, {0.93f, 0.92f, 0.89f}, how, why, &stats);
            if (_picture.rgba.empty())
                fail(why);
            else if (say)
                say(QString("Strokes: %1, %2 ms a frame").arg(_painting->strokes().size())
                        .arg(stats.prepareMs + stats.drawMs + stats.readMs, 0, 'f', 1));
        }
        if (_picture.rgba.empty() || !_failure.isEmpty())
        {
            painter.fillRect(rect(), QColor(238, 235, 227));
            painter.drawText(rect(), Qt::AlignCenter, _failure.isEmpty() ? QStringLiteral("No model") : _failure);
            return;
        }
        QImage image(_picture.rgba.data(), _picture.width, _picture.height, _picture.width * 4, QImage::Format_RGBA8888);
        image.setDevicePixelRatio(devicePixelRatioF());
        painter.drawImage(QPointF(0, 0), image);
        if (_over && _drag != Drag::Turn && _drag != Drag::Pan)
        {
            painter.setRenderHint(QPainter::Antialiasing);
            const double r = _tool == Tool::Paint ? brush.size * 0.5 : 5.0;
            for (const auto& [color, width] : {std::pair(QColor(255, 255, 255, 170), 2.5), std::pair(QColor(30, 30, 30, 220), 1.0)})
            {
                painter.setPen(QPen(color, width));
                painter.drawEllipse(_at, r, r);
            }
        }
    }

    void mousePressEvent(QMouseEvent* event) override { press(event->position(), event->button(), event->modifiers(), -1.0, event); }
    void mouseMoveEvent(QMouseEvent* event) override { move(event->position(), -1.0, event); }
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (event->button() == _button)
            end();
    }
    void tabletEvent(QTabletEvent* event) override
    {
        // Taken, so that no mouse events are made of them.
        event->accept();
        if (event->type() == QEvent::TabletPress)
        {
            _eraserEnd = event->pointerType() == QPointingDevice::PointerType::Eraser;
            press(event->position(), event->button(), event->modifiers(), event->pressure(), event);
        }
        else if (event->type() == QEvent::TabletMove)
            move(event->position(), event->pressure(), event);
        else if (event->type() == QEvent::TabletRelease && event->button() == _button)
        {
            end();
            _eraserEnd = false;
        }
    }
    void wheelEvent(QWheelEvent* event) override
    {
        // The view a stroke is painted from holds still until it is done.
        if (_drag != Drag::None)
            return;
        _orbit.zoom(std::pow(0.999, event->angleDelta().y()));
        update();
    }
    void leaveEvent(QEvent*) override
    {
        _over = false;
        update();
    }
    void focusOutEvent(QFocusEvent* event) override
    {
        end();
        QWidget::focusOutEvent(event);
    }

private:
    enum class Drag
    {
        None,
        Paint,
        Erase,
        Turn,
        Pan
    };

    Camera view() const
    {
        const double ratio = devicePixelRatioF();
        return _orbit.camera(static_cast<int>(std::lround(width() * ratio)), static_cast<int>(std::lround(height() * ratio)));
    }
    fla::BrushSample sample(const QPointF& at, double pressure, const QPointerEvent* event) const
    {
        fla::BrushSample made;
        made.x = at.x() * devicePixelRatioF();
        made.y = at.y() * devicePixelRatioF();
        // A mouse presses the same all along.
        made.pressure = pressure < 0.0 ? 1.0 : pressure;
        made.time = static_cast<double>(event->timestamp());
        return made;
    }

    void press(const QPointF& at, Qt::MouseButton button, Qt::KeyboardModifiers held, double pressure, const QPointerEvent* event)
    {
        _at = at;
        _over = true;
        if (!_painting || _drag != Drag::None)
            return;
        _button = button;
        const QPointF p = at * devicePixelRatioF();
        if (button == Qt::MiddleButton || (button == Qt::RightButton && held & Qt::ShiftModifier)
            || (button == Qt::LeftButton && held & Qt::AltModifier && held & Qt::ShiftModifier))
            _drag = Drag::Pan;
        else if (button == Qt::RightButton || (button == Qt::LeftButton && held & Qt::AltModifier))
            _drag = Drag::Turn;
        else if (button != Qt::LeftButton)
            return;
        else if (held & Qt::ControlModifier)
        {
            if (_painting->colorAt(view(), p.x(), p.y(), brush.color) && changed)
                changed();
        }
        else if (spinning())
            return;
        else if (_tool == Tool::Erase || _eraserEnd)
        {
            _drag = Drag::Erase;
            _painting->beginErase();
            _rubbedAt = at;
            rub(at);
        }
        else
        {
            HandBrush scaled = brush;
            scaled.size *= devicePixelRatioF();
            if (_painting->begin(view(), scaled, sample(at, pressure, event)))
                _drag = Drag::Paint;
        }
        update();
    }

    void move(const QPointF& at, double pressure, const QPointerEvent* event)
    {
        const QPointF by = at - _at;
        _at = at;
        _over = true;
        switch (_drag)
        {
        case Drag::Paint:
            _painting->extend(sample(at, pressure, event));
            break;
        case Drag::Erase:
        {
            // Every few pixels along the way, or a quick rub would skip some.
            const QPointF way = at - _rubbedAt;
            const double length = std::hypot(way.x(), way.y());
            const int steps = std::min(static_cast<int>(length / 5.0), 12);
            const QPointF from = _rubbedAt;
            for (int i = 1; i <= steps; ++i)
                rub(from + way * (static_cast<double>(i) / steps));
            if (steps > 0)
                _rubbedAt = at;
            break;
        }
        case Drag::Turn:
            _orbit.rotate(-by.x() * 0.4, by.y() * 0.4);
            break;
        case Drag::Pan:
            _orbit.pan(by.x(), by.y(), height());
            break;
        case Drag::None:
            break;
        }
        update();
    }

    void rub(const QPointF& at)
    {
        const QPointF p = at * devicePixelRatioF();
        const int found = _painting->erase(view(), p.x(), p.y());
        if (found >= 0)
            _painter->hide(static_cast<size_t>(found), true);
    }

    /// The stroke in hand, as far as it has come.
    void handOverStroke()
    {
        std::string why;
        if (!_painter->change(_painting->strokes(), _painting->strokeStart(), why))
            fail(why);
    }
    void handOver(size_t first)
    {
        std::string why;
        if (!_painter->change(_painting->strokes(), first, why))
            fail(why);
        tell();
    }
    void fail(const std::string& why)
    {
        _failure = QString::fromStdString(why);
        qWarning("%s", why.c_str());
    }
    void tell()
    {
        if (changed)
            changed();
        update();
    }

    std::unique_ptr<Model> _model;
    std::unique_ptr<Painting> _painting;
    std::unique_ptr<GpuPainter> _painter;
    Orbit _orbit;
    RenderSettings _air;
    Picture _picture;
    QString _failure;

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

class Studio : public QMainWindow
{
public:
    Studio()
    {
        resize(1280, 800);
        _canvas = new Canvas;
        setCentralWidget(_canvas);
        QToolBar* bar = addToolBar("Paint");
        bar->setMovable(false);
        bar->setToolButtonStyle(Qt::ToolButtonTextOnly);

        const auto act = [&](const QString& text, const QKeySequence& key, const QString& tip, const std::function<void()>& run) {
            QAction* action = bar->addAction(text);
            action->setShortcut(key);
            action->setToolTip(tip + (key.isEmpty() ? QString() : " (" + key.toString(QKeySequence::NativeText) + ")"));
            connect(action, &QAction::triggered, this, run);
            return action;
        };
        act("Open…", QKeySequence::Open, "Open a glTF model or a painting", [this] { open(); });
        act("Save", QKeySequence::Save, "Save the painting", [this] { save(); });
        bar->addSeparator();
        _paint = act("Paint", Qt::Key_B, "Paint on the model", [this] { setTool(Canvas::Tool::Paint); });
        _erase = act("Erase", Qt::Key_E, "Rub out the strokes on top", [this] { setTool(Canvas::Tool::Erase); });
        _paint->setCheckable(true);
        _erase->setCheckable(true);
        _paint->setChecked(true);
        _undo = act("Undo", QKeySequence::Undo, "Undo", [this] { _canvas->undo(); });
        _redo = act("Redo", QKeySequence(Qt::CTRL | Qt::Key_Y), "Redo", [this] { _canvas->redo(); });
        bar->addSeparator();

        _kind = new QComboBox;
        _kind->setObjectName("kind");
        _kind->addItems({"Bristles", "Flat", "Grass and fur"});
        _kind->setToolTip("The kind of brush");
        connect(_kind, &QComboBox::currentIndexChanged, this,
            [this](int index) { _canvas->brush.kind = static_cast<HandBrush::Kind>(index); });
        bar->addWidget(_kind);
        _color = new QToolButton;
        _color->setToolTip("Color. Ctrl-click in the picture takes the color there.");
        connect(_color, &QToolButton::clicked, this, [this] { chooseColor(); });
        bar->addWidget(_color);
        _size = slider(bar, "Size", "The brush's width ([ and ])", 2, 200, 28, [this](int v) {
            _canvas->brush.size = v;
            _canvas->update();
        });
        slider(bar, "Opacity", "How much of what is under it a stroke covers", 5, 100, 100,
            [this](int v) { _canvas->brush.opacity = static_cast<float>(v) / 100.0f; });
        const auto check = [&](const QString& text, const QString& tip, bool on, const std::function<void(bool)>& run) {
            auto* box = new QCheckBox(text);
            box->setToolTip(tip);
            box->setChecked(on);
            box->setFocusPolicy(Qt::NoFocus);
            connect(box, &QCheckBox::toggled, this, run);
            bar->addWidget(box);
            return box;
        };
        check("One object", "Keep each stroke to the object it begins on", true,
            [this](bool on) { _canvas->brush.keepToObject = on; });
        _guide = check("Guide", "Show the unpainted model under the paint (G)", true, [this](bool on) {
            _canvas->guide = on;
            _canvas->update();
        });
        _spin = check("Spin", "Turn the model round (Space)", false, [this](bool on) { _canvas->setSpinning(on); });

        const auto key = [&](const QKeySequence& sequence, const std::function<void()>& run) {
            auto* action = new QAction(this);
            action->setShortcut(sequence);
            connect(action, &QAction::triggered, this, run);
            addAction(action);
        };
        key(Qt::Key_BracketLeft, [this] { _size->setValue(static_cast<int>(_size->value() / 1.2)); });
        key(Qt::Key_BracketRight, [this] { _size->setValue(static_cast<int>(std::ceil(_size->value() * 1.2))); });
        key(Qt::Key_G, [this] { _guide->toggle(); });
        key(Qt::Key_Space, [this] { _spin->toggle(); });
        key(Qt::Key_F, [this] { _canvas->focusOn(_canvas->mapFromGlobal(QPointF(QCursor::pos()))); });
        key(Qt::Key_Home, [this] { _canvas->fit(); });
        key(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z), [this] { _canvas->redo(); });

        statusBar()->addWidget(
            new QLabel("Right-drag or Alt-drag turns, middle-drag moves, the wheel zooms, F looks at the pointer, Ctrl-click takes a color"));
        auto* status = new QLabel;
        statusBar()->addPermanentWidget(status);
        _canvas->say = [status](const QString& text) { status->setText(text); };
        _canvas->changed = [this] { refresh(); };
        refresh();
        _canvas->setFocus();
    }

    Canvas* canvas() const { return _canvas; }

    /// Opens a model or a painting, or says why not in \a error.
    bool load(const QString& path, bool village, QString& error)
    {
        std::string why;
        std::string modelPath = QDir::fromNativeSeparators(path).toStdString();
        const bool painted = path.endsWith(".paint3d", Qt::CaseInsensitive);
        if (painted)
        {
            if (!Painting::modelOf(path.toStdString(), modelPath, why))
            {
                error = QString::fromStdString(why);
                return false;
            }
            modelPath = QDir::cleanPath(QFileInfo(path).absoluteDir().filePath(QString::fromStdString(modelPath))).toStdString();
        }
        auto model = std::make_unique<Model>();
        if (!loadGltf(modelPath, *model, why) || model->triangles.empty())
        {
            error = why.empty() ? QStringLiteral("The model has nothing to paint on.") : QString::fromStdString(why);
            if (painted)
                error += "\n" + QString::fromStdString(modelPath);
            return false;
        }
        settleSize(*model);
        auto painting = std::make_unique<Painting>(*model, village ? paintVillage(*model) : std::vector<SurfaceStroke>());
        if (painted && !painting->open(path.toStdString(), why))
        {
            error = QString::fromStdString(why);
            return false;
        }
        Orbit orbit;
        orbit.fit(model->bounds());
        RenderSettings air;
        if (QFileInfo(QString::fromStdString(modelPath)).fileName() == "village.glb")
        {
            // From among the houses, not from outside its painted sky.
            orbit.target = {0.0, 2.0, -4.0};
            orbit.distance = 42.0;
            air = villageAir();
        }
        if (!_canvas->show(std::move(model), std::move(painting), orbit, air, error))
            return false;
        _modelPath = QFileInfo(QString::fromStdString(modelPath)).absoluteFilePath();
        _path = painted ? QFileInfo(path).absoluteFilePath() : QString();
        refresh();
        return true;
    }
    bool saveTo(const QString& path)
    {
        std::string why;
        const QString beside = QFileInfo(path).absoluteDir().relativeFilePath(_modelPath);
        if (!_canvas->painting()->save(path.toStdString(), beside.toStdString(), why))
        {
            QMessageBox::warning(this, "Save", QString::fromStdString(why));
            return false;
        }
        _path = path;
        refresh();
        return true;
    }

protected:
    void closeEvent(QCloseEvent* event) override
    {
        if (!leave())
            event->ignore();
    }

private:
    QSlider* slider(QToolBar* bar, const QString& name, const QString& tip, int least, int most, int value,
        const std::function<void(int)>& run)
    {
        bar->addWidget(new QLabel(" " + name + " "));
        auto* made = new QSlider(Qt::Horizontal);
        made->setRange(least, most);
        made->setValue(value);
        made->setFixedWidth(90);
        made->setToolTip(tip);
        made->setFocusPolicy(Qt::NoFocus);
        connect(made, &QSlider::valueChanged, this, run);
        bar->addWidget(made);
        return made;
    }
    void setTool(Canvas::Tool tool)
    {
        _canvas->setTool(tool);
        refresh();
    }
    void chooseColor()
    {
        const Color& c = _canvas->brush.color;
        const QColor chosen = QColorDialog::getColor(QColor::fromRgbF(c.r, c.g, c.b), this, "Color");
        if (chosen.isValid())
            _canvas->brush.color = {chosen.redF(), chosen.greenF(), chosen.blueF()};
        refresh();
    }
    void refresh()
    {
        const Painting* painting = _canvas->painting();
        _undo->setEnabled(painting && painting->canUndo());
        _redo->setEnabled(painting && painting->canRedo());
        _paint->setChecked(_canvas->tool() == Canvas::Tool::Paint);
        _erase->setChecked(_canvas->tool() == Canvas::Tool::Erase);
        QPixmap swatch(28, 16);
        const Color& c = _canvas->brush.color;
        swatch.fill(QColor::fromRgbF(c.r, c.g, c.b));
        _color->setIcon(swatch);
        _color->setIconSize(swatch.size());
        const QString name = _path.isEmpty() ? QFileInfo(_modelPath).fileName() : QFileInfo(_path).fileName();
        setWindowTitle(name + "[*] - Painted 3D");
        setWindowModified(painting && painting->changed());
    }
    bool save()
    {
        _canvas->end();
        if (!_canvas->painting())
            return false;
        QString path = _path;
        if (path.isEmpty())
            path = QFileDialog::getSaveFileName(this, "Save the painting", QFileInfo(_modelPath).completeBaseName() + ".paint3d",
                "Paintings (*.paint3d)");
        return !path.isEmpty() && saveTo(path);
    }
    /// Whether what is open may be left: saved, or not wanted.
    bool leave()
    {
        _canvas->end();
        if (!_canvas->painting() || !_canvas->painting()->changed())
            return true;
        const auto answer = QMessageBox::question(this, "Painted 3D", "Save the painting first?",
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
        return answer == QMessageBox::Discard || (answer == QMessageBox::Save && save());
    }
    void open()
    {
        if (!leave())
            return;
        const QString path = QFileDialog::getOpenFileName(this, "Open", QString(), "Models and paintings (*.glb *.gltf *.paint3d)");
        QString error;
        if (!path.isEmpty() && !load(path, false, error))
            QMessageBox::warning(this, "Open", error);
    }

    Canvas* _canvas = nullptr;
    QAction* _paint = nullptr;
    QAction* _erase = nullptr;
    QAction* _undo = nullptr;
    QAction* _redo = nullptr;
    QComboBox* _kind = nullptr;
    QToolButton* _color = nullptr;
    QSlider* _size = nullptr;
    QCheckBox* _guide = nullptr;
    QCheckBox* _spin = nullptr;
    QString _modelPath;
    QString _path;
};

/// Paints a little with made-up events, as a hand would, and checks that each
/// thing did what it should.
int tryOut(Studio& studio, const QString& folder)
{
    QDir().mkpath(folder);
    Canvas* canvas = studio.canvas();
    int failed = 0;
    const auto check = [&](const char* what, bool good) {
        std::printf("%s: %s\n", good ? "ok" : "FAILED", what);
        std::fflush(stdout);
        failed += !good;
    };
    const auto shot = [&](const char* name) {
        // With the pointer gone, so that only the painting can differ.
        QEvent gone(QEvent::Leave);
        QApplication::sendEvent(canvas, &gone);
        QApplication::processEvents();
        studio.grab().save(folder + "/" + name + ".png");
        return canvas->grab().toImage();
    };
    const auto count = [&] { return canvas->painting()->strokes().size(); };
    quint64 clock = 1000;
    QElapsedTimer timer;
    double slowest = 0.0;
    const auto drag = [&](const std::vector<QPointF>& way, Qt::MouseButton button, Qt::KeyboardModifiers held = {}) {
        const auto send = [&](QEvent::Type type, const QPointF& at, Qt::MouseButtons down) {
            QMouseEvent event(type, at, canvas->mapToGlobal(at), type == QEvent::MouseMove ? Qt::NoButton : button, down, held);
            event.setTimestamp(clock += 8);
            QApplication::sendEvent(canvas, &event);
        };
        send(QEvent::MouseButtonPress, way.front(), button);
        for (size_t i = 0; i + 1 < way.size(); ++i)
            for (int k = 1; k <= 12; ++k)
            {
                timer.restart();
                send(QEvent::MouseMove, way[i] + (way[i + 1] - way[i]) * (k / 12.0), button);
                canvas->repaint();
                slowest = std::max(slowest, timer.nsecsElapsed() / 1e6);
            }
        send(QEvent::MouseButtonRelease, way.back(), Qt::NoButton);
    };
    const QPointF middle(canvas->width() * 0.5, canvas->height() * 0.5);
    const auto near = [&](double x, double y) { return middle + QPointF(x, y); };

    const size_t base = count();
    const QImage bare = shot("1-guide");
    canvas->brush.color = {0.80f, 0.25f, 0.15f};
    drag({near(-260, 60), near(-80, 90), near(120, 70)}, Qt::LeftButton);
    canvas->brush.color = {0.20f, 0.45f, 0.75f};
    drag({near(-200, 130), near(0, 100), near(200, 140)}, Qt::LeftButton);
    canvas->brush.kind = HandBrush::Kind::Tuft;
    canvas->brush.color = {0.25f, 0.55f, 0.15f};
    for (int i = 0; i < 24; ++i)
        drag({near(-240 + i * 20, 200), near(-236 + i * 20, 160)}, Qt::LeftButton);
    canvas->brush.kind = HandBrush::Kind::Flat;
    canvas->brush.opacity = 0.5f;
    canvas->brush.color = {0.95f, 0.85f, 0.30f};
    drag({near(-100, 40), near(-60, 180)}, Qt::LeftButton);
    canvas->brush.opacity = 1.0f;
    const size_t painted = count();
    check("drags paint strokes", painted >= base + 27);
    const QImage first = shot("2-painted");
    check("the paint shows", first != bare);

    drag({middle, near(150, -20)}, Qt::RightButton);
    check("a right-drag turns the view", std::fabs(canvas->orbit().turn - 30.0) > 10.0 && count() == painted);
    shot("3-turned");
    drag({near(150, -20), middle}, Qt::RightButton);
    check("and back again", shot("4-back") == first);

    canvas->setTool(Canvas::Tool::Erase);
    drag({near(-30, 60), near(-30, 130)}, Qt::LeftButton);
    size_t hidden = 0;
    for (const SurfaceStroke& stroke : canvas->painting()->strokes())
        hidden += stroke.hidden;
    check("rubbing takes strokes away", hidden > 0 && shot("5-erased") != first);
    canvas->undo();
    check("undo brings them back", shot("6-undone") == first);
    canvas->setTool(Canvas::Tool::Paint);

    const Color before = canvas->brush.color;
    drag({near(-200, 130), near(-200, 130)}, Qt::LeftButton, Qt::ControlModifier);
    check("a Ctrl-click takes a color", canvas->brush.color.b != before.b && count() == painted);

    // A pen that presses harder as it goes.
    {
        static const QPointingDevice pen("pen", 7, QInputDevice::DeviceType::Stylus, QPointingDevice::PointerType::Pen,
            QInputDevice::Capability::Position | QInputDevice::Capability::Pressure, 1, 1);
        canvas->brush.kind = HandBrush::Kind::Bristle;
        for (int i = 0; i <= 20; ++i)
        {
            const QPointF at = near(-200 + i * 20, 230);
            const QEvent::Type type = i == 0 ? QEvent::TabletPress : i == 20 ? QEvent::TabletRelease : QEvent::TabletMove;
            QTabletEvent event(type, &pen, at, canvas->mapToGlobal(at), i == 20 ? 0.0 : 0.1 + i * 0.045, 0, 0, 0, 0, 0, {},
                type == QEvent::TabletMove ? Qt::NoButton : Qt::LeftButton, i == 20 ? Qt::NoButton : Qt::LeftButton);
            event.setTimestamp(clock += 8);
            QApplication::sendEvent(canvas, &event);
        }
        const SurfaceStroke& last = canvas->painting()->strokes().back();
        check("a pen's pressure widens the stroke",
            count() > painted && last.dabs.size() > 4 && last.dabs[last.dabs.size() - 2].width > 1.5f * last.dabs[1].width);
    }

    const QImage whole = shot("7-whole");
    const QString file = folder + "/try.paint3d";
    QString error;
    check("it saves", studio.saveTo(file) && !canvas->painting()->changed());
    check("and opens", studio.load(file, false, error));
    check("the same", shot("8-opened") == whole);
    canvas->guide = false;
    canvas->update();
    shot("9-no-guide");
    std::printf("the slowest step while painting took %.0f ms\n", slowest);
    return failed;
}

} // namespace

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    QApplication::setApplicationName("Painted 3D");
    QString path;
    QString tryFolder;
    bool village = false;
    const QStringList arguments = QApplication::arguments();
    for (int i = 1; i < arguments.size(); ++i)
    {
        if (arguments[i] == "--village")
            village = true;
        else if (arguments[i] == "--try" && i + 1 < arguments.size())
            tryFolder = arguments[++i];
        else
            path = arguments[i];
    }
    if (path.isEmpty() || village)
        path = QStringLiteral(PHOENIX_PAINTED3D_DATA "/village.glb");
    Studio studio;
    QString error;
    if (!studio.load(path, village, error))
    {
        if (tryFolder.isEmpty())
            QMessageBox::critical(nullptr, "Painted 3D", error);
        else
            std::printf("%s\n", qPrintable(error));
        return 1;
    }
    studio.show();
    if (!tryFolder.isEmpty())
        return tryOut(studio, tryFolder) ? 1 : 0;
    return app.exec();
}
