#include "../../src/gui/paint3d_window.h"
#include "../../src/gpu/gpu_painter.h"
#include "../../src/gui/scene3d_picture.h"
#include "../../src/util/png_writer.h"
#include "village.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QMouseEvent>
#include <QTabletEvent>
#include <QToolBar>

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

/// The app's painting window on files of its own, without a document.
class Studio : public Paint3DWindow
{
public:
    Studio()
        : Paint3DWindow(nullptr)
    {
        toolBar()->addSeparator();
        act("studioOpen", paint3dicons::Icon::None, "Open\u2026", QKeySequence::Open, "Open a glTF model or a painting", [this] { open(); });
        act("studioSave", paint3dicons::Icon::None, "Save", QKeySequence::Save, "Save the painting", [this] { save(); });
        undoing = [this] { scene()->changed(scene()->painting.undo()); };
        redoing = [this] { scene()->changed(scene()->painting.redo()); };
        canUndo = [this] { return scene() && scene()->painting.canUndo(); };
        canRedo = [this] { return scene() && scene()->painting.canRedo(); };
        refreshed = [this] {
            const QString name = _path.isEmpty() ? QFileInfo(_modelPath).fileName() : QFileInfo(_path).fileName();
            setWindowTitle(name + "[*] - Painted 3D");
            setWindowModified(scene() && scene()->painting.changed());
        };
        refresh();
    }
    const fla::scene3d::ScenePtr& scene() const { return canvas()->scene(); }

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
        auto model = std::make_shared<Model>();
        if (!loadGltf(modelPath, *model, why) || model->triangles.empty())
        {
            error = why.empty() ? QStringLiteral("The model has nothing to paint on.") : QString::fromStdString(why);
            if (painted)
                error += "\n" + QString::fromStdString(modelPath);
            return false;
        }
        settleSize(*model);
        std::vector<SurfaceStroke> strokes = village ? paintVillage(*model) : std::vector<SurfaceStroke>();
        auto made = std::make_shared<fla::scene3d::Scene>("studio", model, std::move(strokes));
        if (painted && !made->painting.open(path.toStdString(), why))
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
        _modelPath = QFileInfo(QString::fromStdString(modelPath)).absoluteFilePath();
        _path = painted ? QFileInfo(path).absoluteFilePath() : QString();
        canvas()->show(std::move(made), orbit, air);
        refresh();
        return true;
    }
    bool saveTo(const QString& path)
    {
        std::string why;
        const QString beside = QFileInfo(path).absoluteDir().relativeFilePath(_modelPath);
        if (!scene()->painting.save(path.toStdString(), beside.toStdString(), why))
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
    bool save()
    {
        canvas()->end();
        if (!scene())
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
        canvas()->end();
        if (!scene() || !scene()->painting.changed())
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

    QString _modelPath;
    QString _path;
};

/// Paints a little with made-up events, as a hand would, and checks that each
/// thing did what it should.
int tryOut(Studio& studio, const QString& folder)
{
    QDir().mkpath(folder);
    Paint3DCanvas* canvas = studio.canvas();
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
    const auto count = [&] { return canvas->scene()->painting.strokes().size(); };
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

    canvas->setTool(Paint3DCanvas::Tool::Erase);
    drag({near(-30, 60), near(-30, 130)}, Qt::LeftButton);
    size_t hidden = 0;
    for (const SurfaceStroke& stroke : canvas->scene()->painting.strokes())
        hidden += stroke.hidden;
    check("rubbing takes strokes away", hidden > 0 && shot("5-erased") != first);
    studio.undo();
    check("undo brings them back", shot("6-undone") == first);
    canvas->setTool(Paint3DCanvas::Tool::Paint);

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
        const SurfaceStroke& last = canvas->scene()->painting.strokes().back();
        check("a pen's pressure widens the stroke",
            count() > painted && last.dabs.size() > 4 && last.dabs[last.dabs.size() - 2].width > 1.5f * last.dabs[1].width);
    }

    const QImage whole = shot("7-whole");
    const QString file = folder + "/try.paint3d";
    QString error;
    check("it saves", studio.saveTo(file) && !canvas->scene()->painting.changed());
    check("and opens", studio.load(file, false, error));
    check("the same", shot("8-opened") == whole);
    canvas->guide = false;
    canvas->update();
    shot("9-no-guide");
    std::printf("the slowest step while painting took %.0f ms\n", slowest);
    return failed;
}

/// Lays shapes out with made-up events: moved onto each other's edges and
/// strewn over a slope.
int tryLayingOut(Studio& studio, const QString& folder)
{
    int failed = 0;
    const auto check = [&](const char* what, bool good) {
        std::printf("%s: %s\n", good ? "ok" : "FAILED", what);
        std::fflush(stdout);
        failed += !good;
    };
    Placement home;
    Model model = joined(shapeModel(Shape::Ramp, 12.0), shapeModel(Shape::Box, 2.0), (home.at = {0.0, 0.0, 9.0}, home));
    model = joined(model, shapeModel(Shape::Box, 2.0), (home.at = {3.13, 0.0, 10.4}, home));
    model = joined(model, shapeModel(Shape::Cone, 0.5), (home.at = {-6.0, 0.0, 10.0}, home));
    Paint3DCanvas* canvas = studio.canvas();
    Orbit orbit;
    orbit.target = {0.0, 1.0, 5.0};
    orbit.distance = 26.0;
    orbit.rise = 40.0;
    orbit.turn = 20.0;
    auto scene = std::make_shared<fla::scene3d::Scene>("layout", std::make_shared<Model>(std::move(model)), std::vector<SurfaceStroke>());
    canvas->show(scene, orbit, {});
    Pose pose;
    for (const Item& item : scene->model->items)
        pose.push_back({item.home});
    canvas->setPose(pose);
    canvas->guide = true;
    canvas->setTool(Paint3DCanvas::Tool::Place);
    studio.repaint();
    const auto at = [&](const Vec3& p) {
        const Camera view = orbit.camera(canvas->width(), canvas->height());
        const CameraAxes axes = cameraAxes(view);
        const double focal = view.height * 0.5 / std::tan(view.fov * 3.14159265358979 / 360.0);
        const Vec3 d = p - view.eye;
        const double depth = dot(d, axes.forward);
        return QPointF(view.width * 0.5 + dot(d, axes.right) * focal / depth, view.height * 0.5 + dot(d, axes.down) * focal / depth);
    };
    const auto send = [&](QEvent::Type type, const QPointF& to) {
        QMouseEvent event(type, to, canvas->mapToGlobal(to), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
            type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(canvas, &event);
    };
    const auto drag = [&](const QPointF& from, const QPointF& to) {
        send(QEvent::MouseButtonPress, from);
        for (int i = 1; i <= 8; ++i)
            send(QEvent::MouseMove, from + (to - from) * (i / 8.0));
    };
    // The second box to beside the first, a little short of it.
    const Vec3 top{3.13, 2.0, 10.4};
    canvas->toEdges = true;
    drag(at(top), at({2.1, 2.0, 9.12}));
    studio.grab().save(folder + "/10-edges.png");
    send(QEvent::MouseButtonRelease, at({2.1, 2.0, 9.12}));
    const Vec3 there = canvas->pose()[2].place.at;
    check("a model snaps to the corners of another", length(there - Vec3{2.0, 0.0, 9.0}) < 1e-6);
    canvas->toEdges = false;
    pose = canvas->pose();
    pose[2].place.at = {3.13, 0.0, 10.4};
    canvas->setPose(pose);

    // Cones over the ramp, leaning as it does.
    std::vector<fla::scene3d::Copy> made;
    canvas->stamped = [&](const std::vector<fla::scene3d::Copy>& copies) { made = copies; };
    canvas->setPicked({3});
    canvas->setTool(Paint3DCanvas::Tool::Stamp);
    canvas->vary = false;
    canvas->lean = true;
    canvas->area = 120.0;
    const Bounds slope = scene->model->bounds(scene->model->items[0]);
    const Vec3 middle = mix(slope.low, slope.high, 0.5);
    drag(at(middle), at(middle + Vec3{1.0, 0.0, 0.0}));
    studio.grab().save(folder + "/11-strewn.png");
    send(QEvent::MouseButtonRelease, at(middle));
    const Vec3 up = scene->model->normal(scene->model->raycast({middle.x, 50.0, middle.z}, {0.0, -1.0, 0.0}, 0.0, 100.0, -1, true).triangle);
    size_t leaning = 0;
    for (const fla::scene3d::Copy& copy : made)
        leaning += length(copy.up - up) < 1e-6;
    check("copies are strewn over an area", made.size() > 12);
    check("and lean with its slope", up.y < 0.99 && leaning * 10 > made.size() * 9);
    canvas->area = 0.0;
    canvas->stamped = nullptr;

#ifdef PHOENIX_GPU
    // The guide's edges as the processor draws them.
    std::string error;
    const auto card = GpuPainter::make(*scene->model, {}, error);
    if (card)
    {
        PictureOptions how;
        how.wire = true;
        const auto mind = makeCpuPainter(*scene->model, {});
        for (const Guide guide : {Guide::None, Guide::Clay, Guide::Materials})
        {
            how.guide = guide;
            const Picture a = card->render(orbit.camera(800, 500), {}, nullptr, how, error);
            const Picture b = mind->render(orbit.camera(800, 500), {}, nullptr, how, error);
            size_t shown = 0;
            double off = 0.0;
            for (size_t i = 0; i < a.rgba.size() && i < b.rgba.size(); ++i)
            {
                shown += b.rgba[i] > 0;
                off += std::abs(a.rgba[i] - b.rgba[i]);
            }
            const double mean = off / std::max<size_t>(shown, 1);
            std::printf("  %.1f of 255 apart\n", mean);
            check("the wireframe is the same on the graphics card", shown > 1000 && mean < (guide == Guide::None ? 25.0 : 6.0));
        }
    }
#endif
    return failed;
}

#ifdef PHOENIX_GPU
/// A cone, with a clip in which it leans over or without.
Model coneTree(bool animated)
{
    Model tree = shapeModel(Shape::Cone, 4.0);
    if (animated)
    {
        auto rig = std::make_shared<Rig>();
        rig->nodes.emplace_back();
        rig->nodes[0].fixed = false;
        Rig::Body body;
        body.count = static_cast<uint32_t>(tree.atRest().size());
        rig->bodies.push_back(body);
        for (const Vec3& p : tree.atRest())
            for (const double v : {p.x, p.y, p.z})
                rig->points.push_back(static_cast<float>(v));
        Rig::Clip clip;
        clip.name = "lean";
        clip.length = 1.0;
        Rig::Track track;
        track.path = Rig::Track::Path::Move;
        track.times = {0.0f, 1.0f};
        track.values = {0.5f, 0.7f, 0.0f, 1.0f, 0.0f, 0.0f};
        clip.tracks.push_back(track);
        rig->clips.push_back(clip);
        tree.items[0].rig = rig;
    }
    return tree;
}

/// Says how long a forest of 400 copies takes to draw, some of them out of
/// view and all of them in it, or on the move.
void timeCopies(bool animated)
{
    const Model tree = coneTree(animated);
    Orbit orbit;
    orbit.target = {0.0, 1.0, 0.0};
    orbit.distance = 7.0;
    std::string error;
    Painting first(tree);
    HandBrush brush;
    brush.size = 14.0;
    for (int i = 0; first.strokes().size() < 1200 && i < 6000; ++i)
    {
        orbit.turn = i * 7.0;
        const Camera view = orbit.camera(640, 360);
        const double x = 270.0 + i * 37 % 100;
        const double y = 110.0 + i * 53 % 160;
        brush.color = {static_cast<float>(i % 7) / 7.0f, 0.5f, 0.2f};
        if (!first.begin(view, brush, {x, y}))
            continue;
        for (int k = 1; k <= 12; ++k)
            first.extend({x + k * 2.0, y + k});
        first.finish();
    }
    std::vector<NewItem> made(399);
    for (size_t i = 0; i < made.size(); ++i)
    {
        made[i].home.at = {static_cast<double>((i + 1) % 20) * 5.0, 0.0, static_cast<double>((i + 1) / 20) * 5.0};
        made[i].home.turn = 40.0 * static_cast<double>(i);
        made[i].home.clip = animated ? 0 : -1;
        made[i].home.start = static_cast<double>(i);
        made[i].shares = true;
    }
    Model forest = arranged(tree, first.strokes(), made, {}).model;
    const auto painter = GpuPainter::make(forest, first.strokes(), error);
    if (!painter)
    {
        std::printf("%s\n", error.c_str());
        return;
    }
    size_t dabs = 0;
    for (const SurfaceStroke& stroke : first.strokes())
        dabs += stroke.dabs.size();
    std::printf("%s: %zu strokes of %zu dabs on each\n", animated ? "animated" : "still", first.strokes().size(), dabs);
    orbit.target = {47.0, 0.0, 47.0};
    orbit.rise = 25.0;
    const auto time = [&](const char* what, double distance, bool moving, size_t atOnce) {
        painter->drawAtOnce(atOnce);
        orbit.distance = distance;
        std::vector<double> all[4];
        for (int i = 0; i < 24; ++i)
        {
            orbit.turn = 30.0 + i * 0.5;
            const auto began = std::chrono::steady_clock::now();
            if (moving)
            {
                Pose pose;
                for (const Item& item : forest.items)
                    pose.push_back({item.home, std::fmod(0.01 * (item.home.start + i), 1.0)});
                forest.pose(pose);
                painter->posed(first.strokes());
            }
            const double posed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
            PictureStats stats;
            painter->render(orbit.camera(1920, 1080), {}, nullptr, {}, error, &stats);
            if (i < 4)
                continue;
            const double parts[4] = {posed, stats.prepareMs, stats.drawMs, stats.readMs};
            for (int k = 0; k < 4; ++k)
                all[k].push_back(parts[k]);
        }
        for (std::vector<double>& one : all)
            std::sort(one.begin(), one.end());
        std::printf("  %-22s posing %5.1f  preparing %5.1f  drawing %5.1f  reading %5.1f ms, %zu MB %s\n", what, all[0][10], all[1][10], all[2][10],
            all[3][10], painter->megabytes(), error.c_str());
        std::fflush(stdout);
    };
    time("all in view", 130.0, false, 1u << 20);
    time("among them", 30.0, false, 1u << 20);
    if (animated)
        time("all moving", 130.0, true, 1u << 20);
    // Turn about, as a graphics card is not always as quick, with paint of its
    // own on each.
    std::vector<size_t> all;
    for (size_t i = 0; i < forest.items.size(); ++i)
        all.push_back(i);
    Arranged apart = arranged(forest, first.strokes(), {}, {}, all);
    std::vector<SurfaceStroke> strokes = first.strokes();
    strokes.insert(strokes.end(), apart.paint.begin(), apart.paint.end());
    const auto other = GpuPainter::make(apart.model, strokes, error);
    if (!other)
        return;
    painter->drawAtOnce(1u << 20);
    orbit.distance = 130.0;
    std::vector<double> took[2];
    for (int i = 0; i < 160; ++i)
    {
        orbit.turn = 30.0 + i / 2 * 0.2;
        PictureStats stats;
        (i % 2 ? *other : *painter).render(orbit.camera(1920, 1080), {}, nullptr, {}, error, &stats);
        if (i >= 20)
            took[i % 2].push_back(stats.prepareMs + stats.drawMs);
    }
    for (int k = 0; k < 2; ++k)
    {
        std::sort(took[k].begin(), took[k].end());
        std::printf("  %-22s least %5.1f  middle %5.1f ms a frame, %zu MB\n", k ? "paint of their own" : "shared paint", took[k][0],
            took[k][took[k].size() / 2], (k ? *other : *painter).megabytes());
    }
}

/// How many of the bytes of two pictures are off by more than a little, as a
/// share of those that are painted.
double unlike(const Picture& a, const Picture& b, int by = 40)
{
    size_t off = 0;
    size_t shown = 1;
    for (size_t i = 0; i < a.rgba.size() && i < b.rgba.size(); ++i)
    {
        off += std::abs(a.rgba[i] - b.rgba[i]) > by;
        shown += i % 4 == 3 && (a.rgba[i] > 0 || b.rgba[i] > 0);
    }
    return a.rgba.size() == b.rgba.size() ? static_cast<double>(off) / shown : 1.0;
}

/// A wall, and before it a card whose picture is a round leaf with nothing
/// around it.
Model leafy()
{
    std::vector<uint8_t> rgba;
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x)
            for (const int v : {60, 160, 50, std::hypot(x - 31.5, y - 31.5) < 24.0 ? 255 : 0})
                rgba.push_back(static_cast<uint8_t>(v));
    Model model;
    model.images.push_back(readImage(png::encodeRgba(64, 64, rgba)));
    model.materials.push_back({"wall", {0.7f, 0.6f, 0.5f}});
    model.materials.push_back({"leaf", {1.0f, 1.0f, 1.0f}, 0, Wrap::Clamp, Wrap::Clamp, 0.5f});
    for (uint32_t part = 0; part < 2; ++part)
    {
        const uint32_t base = part * 4;
        const double half = part ? 1.0 : 3.0;
        for (const auto& [x, y] : {std::pair(-1, -1), std::pair(1, -1), std::pair(1, 1), std::pair(-1, 1)})
        {
            model.positions.push_back({x * half, y * half, part ? 1.0 : 0.0});
            model.spots.push_back((x + 1) * 0.5f);
            model.spots.push_back((1 - y) * 0.5f);
        }
        model.parts.push_back({part ? "leaf" : "wall", part * 2, 2, {}});
        model.triangles.push_back({base, base + 1, base + 2, part, part});
        model.triangles.push_back({base, base + 2, base + 3, part, part});
    }
    model.prepare();
    return model;
}

/// Checks that the graphics card and the processor draw the same.
int tryBoth()
{
    int failed = 0;
    std::string error;
    const Model model = leafy();
    Orbit orbit;
    orbit.distance = 7.0;
    orbit.turn = 12.0;
    orbit.rise = 8.0;
    const Camera view = orbit.camera(640, 360);
    Painting painting(model);
    HandBrush brush;
    brush.size = 14.0;
    for (int i = 0; i < 22; ++i)
    {
        brush.color = {static_cast<float>(i) / 22.0f, 0.4f, 0.7f};
        painting.begin(view, brush, {160.0, 60.0 + i * 11.0});
        for (int k = 1; k <= 40; ++k)
            painting.extend({160.0 + k * 8.0, 60.0 + i * 11.0});
        painting.finish();
    }
    // And above the leaf and in the air beside it.
    for (const HandBrush::On on : {HandBrush::On::Above, HandBrush::On::Air})
    {
        brush.on = on;
        const double y = on == HandBrush::On::Air ? 150.0 : 210.0;
        painting.begin(view, brush, {300.0, y});
        for (int k = 1; k <= 60; ++k)
            painting.extend({300.0 + k * 5.0, y + k});
        painting.finish();
    }
    const auto card = GpuPainter::make(model, painting.strokes(), error);
    if (!card)
    {
        const bool none = error.rfind("No ", 0) == 0;
        std::printf("%s: nothing is drawn: %s\n", none ? "skipped" : "FAILED", error.c_str());
        return none ? 0 : 1;
    }
    const auto plain = makeCpuPainter(model, painting.strokes());
    const auto check = [&](const char* what, const RenderSettings& air, const PictureOptions& how, double most) {
        const Picture a = plain->render(view, air, nullptr, how, error);
        const Picture b = card->render(view, air, nullptr, how, error);
        const double off = unlike(a, b);
        const bool good = !a.rgba.empty() && off < most;
        failed += !good;
        std::printf("%s: %s (%.2f%% off) %s\n", good ? "ok" : "FAILED", what, off * 100.0, error.c_str());
        return std::pair(a, b);
    };
    check("a cut out leaf is drawn the same", {}, {false, Guide::Materials}, 0.03);
    check("and as clay", {}, {false, Guide::Clay}, 0.03);
    check("and hides as much of the paint", {}, {}, 0.03);
    // Everything that is done to strokes as they are drawn.
    std::vector<SurfaceStroke> mixed = painting.strokes();
    for (size_t i = 0; i < mixed.size(); ++i)
    {
        mixed[i].light = static_cast<SurfaceStroke::Light>(i % 3);
        mixed[i].drawing = static_cast<uint32_t>(i % 4 == 3 ? 1 + i % 2 : 0);
    }
    if (!card->change(mixed, 0, error))
    {
        std::printf("FAILED: the strokes were not taken: %s\n", error.c_str());
        return failed + 1;
    }
    const auto same = [&](const char* what, const RenderSettings& air) {
        const auto cpu = makeCpuPainter(model, mixed);
        const Picture a = cpu->render(view, air, nullptr, {}, error);
        const Picture b = card->render(view, air, nullptr, {}, error);
        // By more than a smooth edge is: there is little else here.
        const double off = unlike(a, b, 130);
        size_t covered = 0;
        for (size_t i = 3; i < a.rgba.size(); i += 4)
            covered += a.rgba[i] > 0;
        const bool good = covered > 500 && off < 0.03;
        failed += !good;
        std::printf("%s: %s (%.2f%% off, %zu pixels)\n", good ? "ok" : "FAILED", what, off * 100.0, covered);
    };
    RenderSettings settings;
    settings.light = {0.6, 0.6, 0.1};
    same("a part: as it is", {});
    same("a part: light from the side", settings);
    settings.light = {0.2, 0.3, 0.9};
    settings.thickness = 0.5;
    same("a part: thin strokes", settings);
    settings.thickness = 1.6;
    settings.wobble = 0.8;
    settings.boil = 3;
    same("a part: strokes that wobble", settings);
    settings = {};
    settings.drawn = 0.43;
    same("a part: half drawn", settings);
    settings.each = 1.0;
    same("a part: half of each drawn", settings);
    settings = {};
    settings.drawing = 2;
    same("a part: a drawing", settings);
    settings.alone = true;
    same("a part: a drawing alone", settings);
    settings = {};
    settings.nearer = 6.4;
    same("a part: only what is near", settings);
    settings = {};
    settings.nearer = 6.4;
    settings.objects = {RenderSettings::Object::Whole, RenderSettings::Object::Nearer};
    same("a part: all of an object", settings);
    settings.objects = {RenderSettings::Object::Whole, RenderSettings::Object::None};
    same("a part: without an object", settings);
    settings.nearer = 8.0;
    settings.objects = {RenderSettings::Object::Nearer, RenderSettings::Object::Whole};
    const Picture front = makeCpuPainter(model, mixed)->render(view, settings, nullptr, {false, Guide::Materials}, error);
    const double left = unlike(front, card->render(view, settings, nullptr, {false, Guide::Materials}, error), 130);
    std::printf("%s: a part: and its materials (%.2f%% off)\n", left < 0.03 ? "ok" : "FAILED", left * 100.0);
    failed += left >= 0.03;
    if (!card->change(painting.strokes(), 0, error))
        return failed + 1;
    // The middle of a picture four times as large, and all of that.
    const Camera large = orbit.camera(2560, 1440);
    const Picture all = card->render(large, {}, nullptr, {false, Guide::Materials}, error);
    const Picture part = card->render(large.part(900, 500, 640, 360), {}, nullptr, {false, Guide::Materials}, error);
    Picture cut{640, 360, {}};
    for (int y = 0; y < 360 && !all.rgba.empty(); ++y)
        cut.rgba.insert(cut.rgba.end(), all.rgba.begin() + ((y + 500) * 2560 + 900) * 4, all.rgba.begin() + ((y + 500) * 2560 + 1540) * 4);
    const double off = unlike(part, cut);
    std::printf("%s: a part is what is there in the whole (%.2f%% off)\n", off < 0.02 ? "ok" : "FAILED", off * 100.0);
    failed += off >= 0.02;
    return failed;
}

/// Checks that the graphics card draws copies that share their paint as it
/// draws copies that each have their own, while they are painted, rubbed out
/// and moved. With \a animated, on a model that has a clip to play.
int tryCopies(bool animated)
{
    const Model tree = coneTree(animated);
    Orbit orbit;
    orbit.target = {5.0, 1.0, 0.0};
    orbit.distance = 22.0;
    Camera view = orbit.camera(640, 360);
    int failed = 0;
    std::string error;
    HandBrush brush;
    const auto stroke = [&](Painting& painting, double x, double y) {
        brush.color = {static_cast<float>(x / 640.0), 0.4f, static_cast<float>(y / 360.0)};
        painting.begin(view, brush, {x, y});
        for (int i = 1; i <= 12; ++i)
            painting.extend({x + i * 3.0, y + i});
        painting.finish();
    };
    Painting first(tree);
    for (int i = 0; i < 8; ++i)
        stroke(first, 205.0 + i * 3.0, 165.0 + i * 5.0);
    std::vector<NewItem> made(6);
    for (size_t i = 0; i < made.size(); ++i)
    {
        made[i].home.at = {2.5 * static_cast<double>(i + 1), 0.0, i % 2 ? 2.0 : -2.0};
        made[i].home.turn = 40.0 * static_cast<double>(i);
        made[i].shares = true;
    }
    Model shared = arranged(tree, first.strokes(), made, {}).model;
    Painting painting(shared, first.strokes());
    const auto painter = GpuPainter::make(shared, painting.strokes(), error);
    if (!painter)
    {
        // Anything else is wrong with what it was given.
        const bool none = error.rfind("No ", 0) == 0;
        std::printf("%s: copies are not drawn: %s\n", none ? "skipped" : "FAILED", error.c_str());
        return none ? 0 : 1;
    }
    const auto check = [&](const std::string& what) {
        // The same scene with nothing shared, made anew.
        std::vector<size_t> all;
        for (size_t i = 0; i < shared.items.size(); ++i)
            all.push_back(i);
        Arranged apart = arranged(shared, painting.strokes(), {}, {}, all);
        std::vector<SurfaceStroke> strokes = painting.strokes();
        strokes.insert(strokes.end(), apart.paint.begin(), apart.paint.end());
        const auto other = GpuPainter::make(apart.model, strokes, error);
        painter->posed(painting.strokes());
        PictureStats stats;
        const Picture a = painter->render(view, {}, nullptr, {}, error, &stats);
        const Picture b = other ? other->render(view, {}, nullptr, {}, error) : Picture();
        int off = 0;
        int painted = 0;
        for (size_t i = 0; i < a.rgba.size() && i < b.rgba.size(); ++i)
        {
            off += std::abs(a.rgba[i] - b.rgba[i]) > 2;
            painted += i % 4 == 3 && a.rgba[i] > 0;
        }
        // A corner of a dab may fall the other side of a sample's middle.
        const int wrong = off;
        off = off > painted / 500 ? off : 0;
        const bool good = !a.rgba.empty() && a.rgba.size() == b.rgba.size() && painted > 500 && off == 0 && stats.dropped == 0;
        failed += !good;
        std::printf("%s: %scopies %s (%d of %d painted pixels off)\n", good ? "ok" : "FAILED", animated ? "animated " : "", what.c_str(), wrong, painted);
    };
    check("show the paint");
    for (int i = 0; i < 4; ++i)
    {
        const size_t from = painting.strokes().size();
        stroke(painting, 260.0 + i * 50.0, 190.0);
        painter->change(painting.strokes(), from, error);
    }
    check("take on new strokes");
    // Strokes that show what is under them, and only a little at a time.
    brush.opacity = 0.5f;
    for (int i = 0; i < 6; ++i)
    {
        const size_t from = painting.strokes().size();
        stroke(painting, 225.0 + i * 45.0, 180.0 + i % 2 * 12.0);
        painter->change(painting.strokes(), from, error);
        // Once more, as while it is drawn out.
        painter->change(painting.strokes(), from, error);
    }
    brush.opacity = 1.0f;
    check("show what is under thin paint");
    for (const size_t few : {1, 150, 700})
    {
        painter->drawAtOnce(few);
        check("are drawn " + std::to_string(few) + " dabs at a time");
    }
    painter->drawAtOnce(1u << 20);
    for (int i = 0; i < 6; ++i)
        painter->change(painting.strokes(), painting.undo(), error);
    painter->change(painting.strokes(), painting.undo(), error);
    painter->change(painting.strokes(), painting.undo(), error);
    check("lose them again");
    painting.beginErase();
    for (double x = 225.0; x < 232.0; x += 3.0)
    {
        const int rubbed = painting.erase(view, x, 195.0);
        if (rubbed >= 0)
            painter->hide(static_cast<size_t>(rubbed), true);
    }
    painting.finishErase();
    check("are rubbed out together");
    painter->change(painting.strokes(), painting.undo(), error);
    check("come back");
    painter->change(painting.strokes(), 3, error);
    check("are the same handed over again");
    Pose pose;
    for (const Item& item : shared.items)
        pose.push_back({item.home});
    pose[3].place.at.z += 1.5;
    pose[3].place.stretch.y = 1.5;
    pose[5].place.shown = false;
    pose[2].place.clip = animated ? 0 : -1;
    shared.pose(pose);
    // Where they stand is kept as their home, for the other one to be there.
    for (size_t i = 0; i < pose.size(); ++i)
        shared.items[i].home = pose[i].place;
    check("move and hide");
    // From close by, most of them are out of the picture or cut by its edge.
    orbit.distance = 4.0;
    orbit.rise = 8.0;
    orbit.target = {2.0, 1.0, 1.0};
    view = orbit.camera(640, 360);
    check("are seen from among them");
    return failed;
}
#endif

} // namespace

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    QApplication::setApplicationName("Painted 3D");
    scene3d_picture::readImages();
    QString path;
    QString tryFolder;
    bool village = false;
    const QStringList arguments = QApplication::arguments();
    for (int i = 1; i < arguments.size(); ++i)
    {
        if (arguments[i] == "--village")
            village = true;
#ifdef PHOENIX_GPU
        else if (arguments[i] == "--time")
        {
            timeCopies(false);
            timeCopies(true);
            return 0;
        }
#endif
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
    // Checked unseen, where the real pointer can't cross it.
    studio.setAttribute(Qt::WA_DontShowOnScreen, !tryFolder.isEmpty());
    studio.show();
    if (!tryFolder.isEmpty())
    {
        int failed = tryOut(studio, tryFolder);
        failed += tryLayingOut(studio, tryFolder);
#ifdef PHOENIX_GPU
        failed += tryBoth() + tryCopies(false) + tryCopies(true);
#endif
        return failed ? 1 : 0;
    }
    return app.exec();
}
