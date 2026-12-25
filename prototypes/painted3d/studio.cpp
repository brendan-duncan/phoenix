#include "../../src/gui/paint3d_window.h"
#include "../../src/gui/scene3d_picture.h"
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
        QAction* first = toolBar()->actions().value(0);
        act("Open\u2026", QKeySequence::Open, "Open a glTF model or a painting", [this] { open(); }, first);
        act("Save", QKeySequence::Save, "Save the painting", [this] { save(); }, first);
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
        return tryOut(studio, tryFolder) ? 1 : 0;
    return app.exec();
}
