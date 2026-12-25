#include "main_window.h"

#include "file_pick.h"
#include "modal.h"
#include "paint3d_window.h"
#include "phoenix_view.h"
#include "player.h"
#include "properties_panel.h"
#include "timeline_view.h"

#include "../data/document.h"
#include "../data/fla_document.h"
#include "../data/frame.h"
#include "../data/layer.h"
#include "../data/timeline.h"
#include "../edit/command_stack.h"
#include "../edit/layer_commands.h"
#include "../edit/property_command.h"
#include "../edit/scene3d.h"
#include "../edit/timeline_edit.h"

#include <QFileInfo>
#include <QSettings>
#include <QStatusBar>
#include <QToolBar>

#include <algorithm>
#include <cmath>
#include <memory>

// Painted 3D scenes: bringing a model in, and the window to paint it in.

bool MainWindow::is3DModel(const QString& path)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    return suffix == "glb" || suffix == "gltf";
}

fla::Layer* MainWindow::currentScene3DLayer() const
{
    fla::Timeline* timeline = nullptr;
    int index = 0;
    if (!_timelineView || !_timelineView->currentLayer(timeline, index) || !timeline || index < 0 ||
        index >= static_cast<int>(timeline->layers.size()))
    {
        // Just opened, no layer has been picked: the one the stage takes.
        fla::Layer* layer = _phoenixView ? const_cast<fla::Layer*>(_phoenixView->activeLayer()) : nullptr;
        return layer && fla::scene3d::isScene(*layer) ? layer : nullptr;
    }
    fla::Layer* layer = timeline->layers[static_cast<size_t>(index)];
    return layer && fla::scene3d::isScene(*layer) ? layer : nullptr;
}

void MainWindow::add3DScene()
{
    if (!_flaDocument || !_flaDocument->document)
        return;
    const fla::FLADocument* asked = _flaDocument;
    file_pick::open(this, "Add 3D Scene", QSettings().value("importFolder").toString(), "3D Models (*.glb *.gltf)",
        [this, asked](const QString& path) {
            if (_flaDocument != asked)
                return;
            QSettings().setValue("importFolder", QFileInfo(path).absolutePath());
            QString error;
            if (!import3DScene(path, error))
                modal::warning(this, "Add 3D Scene", error);
        });
}

void MainWindow::add3DModel()
{
    if (!_flaDocument || !_flaDocument->document)
        return;
    if (!currentScene3DLayer())
    {
        statusBar()->showMessage("Pick a 3D scene's layer first: the model goes into its scene.", 5000);
        return;
    }
    const fla::FLADocument* asked = _flaDocument;
    file_pick::open(this, "Add Model to Scene", QSettings().value("importFolder").toString(), "3D Models (*.glb *.gltf)",
        [this, asked](const QString& path) {
            if (_flaDocument != asked)
                return;
            QSettings().setValue("importFolder", QFileInfo(path).absolutePath());
            QString error;
            if (!import3DModel(path, error))
                modal::warning(this, "Add Model to Scene", error);
        });
}

bool MainWindow::import3DModel(const QString& path, QString& error)
{
    fla::Document* document = _flaDocument ? _flaDocument->document : nullptr;
    fla::Layer* layer = currentScene3DLayer();
    const fla::scene3d::ScenePtr scene = document && layer ? fla::scene3d::find(*document, *layer) : nullptr;
    if (!scene)
        return import3DScene(path, error);
    painted3d::Model added;
    std::string why;
    if (!painted3d::loadGltf(path.toStdString(), added, why))
    {
        error = QFileInfo(path).fileName() + " could not be read. " + QString::fromStdString(why);
        return false;
    }
    if (_paint3D)
        _paint3D->canvas()->end();
    // On the ground in the middle of what the camera sees.
    const int frame = _phoenixView ? _phoenixView->playheadFrame() : 0;
    scene->model->pose(fla::scene3d::poseAt(*layer, *scene->model, frame, document->frameRate));
    const painted3d::Orbit orbit = fla::scene3d::shotAt(fla::scene3d::cameraLayer(*layer), frame).orbit();
    const painted3d::Camera camera = orbit.camera(1, 1);
    const painted3d::Vec3 ahead = painted3d::cameraAxes(camera).forward;
    const painted3d::Hit seen = scene->model->raycast(camera.eye, ahead, camera.nearest, 1e6, -1, true);
    painted3d::Vec3 at = seen.found ? camera.eye + ahead * (seen.distance * 0.98) : orbit.target;
    const painted3d::Hit ground = scene->model->raycast(at, {0.0, -1.0, 0.0}, 0.0, 1e6, -1, true);
    if (ground.found)
        at.y -= ground.distance;
    const double view = 2.0 * painted3d::length(at - camera.eye) * std::tan(camera.fov * 3.14159265358979 / 360.0);
    const std::shared_ptr<painted3d::Model> joined = fla::scene3d::withModel(*scene, added, at, view, why);
    if (!joined)
    {
        error = QString::fromStdString(why);
        return false;
    }
    fla::CommandStack& stack = _editContext.commandStack();
    stack.push(fla::CommandPtr(new fla::scene3d::AddModelCommand(document, scene, joined)));
    stack.breakMergeChain();
    if (_phoenixView)
    {
        _phoenixView->clearCaches();
        _phoenixView->update();
    }
    if (_propertiesPanel)
        _propertiesPanel->showModel3D(static_cast<int>(joined->items.size()) - 1);
    statusBar()->showMessage("The model is in the scene. Move it under 3D Models on the Frame tab, or with Place in the Paint window.",
        10000);
    return true;
}

void MainWindow::pose3DPainting()
{
    const fla::Document* document = _flaDocument ? _flaDocument->document : nullptr;
    if (!document || !_paint3D || !_paint3DLayer || !_paint3D->canvas()->scene())
        return;
    const fla::scene3d::ScenePtr& scene = _paint3D->canvas()->scene();
    _paint3D->canvas()->setPose(fla::scene3d::poseAt(*_paint3DLayer, *scene->model,
        _phoenixView ? _phoenixView->playheadFrame() : 0, document->frameRate, &scene->held));
    std::vector<Paint3DCanvas::Way> ways;
    for (size_t item = 0; item < scene->model->items.size(); ++item)
    {
        std::vector<int> keys;
        fla::scene3d::ModelKey key;
        for (const fla::Frame* frame : _paint3DLayer->frames)
            if (frame && fla::scene3d::modelKeyOf(*frame, item, key))
                keys.push_back(frame->index);
        if (keys.empty())
            continue;
        std::sort(keys.begin(), keys.end());
        Paint3DCanvas::Way way;
        // Enough of them to look smooth, however long it is.
        const int step = std::max(1, (keys.back() - keys.front()) / 400);
        size_t next = 0;
        for (int at = keys.front(); at <= keys.back(); at += step)
        {
            for (; next < keys.size() && keys[next] <= at; ++next)
            {
                way.keys.push_back(way.points.size());
                way.points.push_back(fla::scene3d::placementAt(*_paint3DLayer, *scene->model, item, keys[next]).at);
            }
            way.points.push_back(fla::scene3d::placementAt(*_paint3DLayer, *scene->model, item, at).at);
        }
        for (; next < keys.size(); ++next)
        {
            way.keys.push_back(way.points.size());
            way.points.push_back(fla::scene3d::placementAt(*_paint3DLayer, *scene->model, item, keys[next]).at);
        }
        ways.push_back(std::move(way));
    }
    _paint3D->canvas()->setWays(std::move(ways));
}

void MainWindow::after3DPlacing(size_t item)
{
    _editContext.commandStack().breakMergeChain();
    if (_timelineView)
        _timelineView->refresh();
    if (_phoenixView)
    {
        _phoenixView->clearCaches();
        _phoenixView->update();
    }
    if (_propertiesPanel)
        _propertiesPanel->showModel3D(static_cast<int>(item));
    pose3DPainting();
}

void MainWindow::key3DModelHere()
{
    if (!_paint3D || !_paint3DLayer || !_phoenixView || !_paint3D->canvas()->scene())
        return;
    if (_paint3DLayer->isLocked())
    {
        _paint3D->statusBar()->showMessage("The layer is locked.", 3000);
        return;
    }
    const painted3d::Model& model = *_paint3D->canvas()->scene()->model;
    const size_t item = std::min(_paint3D->canvas()->lastPlaced(), model.items.size() - 1);
    const int at = _phoenixView->playheadFrame();
    fla::scene3d::keyModel(_editContext.commandStack(), *_paint3DLayer, model, item, at);
    after3DPlacing(item);
    const std::string& name = model.items[item].name;
    _paint3D->statusBar()->showMessage(QString("%1 has a keyframe on frame %2. Go to another frame and place it there to have it move.")
                                           .arg(name.empty() ? QString("The model") : QString::fromStdString(name)).arg(at + 1), 8000);
}

bool MainWindow::import3DScene(const QString& path, QString& error)
{
    fla::Document* document = _flaDocument ? _flaDocument->document : nullptr;
    fla::Timeline* timeline = editedTimeline();
    if (!document || !timeline)
    {
        error = "No document is open.";
        return false;
    }
    painted3d::Model model;
    std::string why;
    fla::scene3d::ScenePtr scene;
    if (painted3d::loadGltf(path.toStdString(), model, why))
        scene = fla::scene3d::make(*document, std::move(model), {}, why);
    if (!scene)
    {
        error = QFileInfo(path).fileName() + " could not be read. " + QString::fromStdString(why);
        return false;
    }
    int frames = 1;
    for (const fla::Layer* layer : timeline->layers)
        if (layer)
            frames = std::max(frames, fla::timeline::layerEnd(*layer));
    // Room for its animation to play once.
    for (const painted3d::Item& item : scene->model->items)
        if (item.rig && item.home.clip >= 0)
            frames = std::max(frames, static_cast<int>(std::ceil(std::min(item.rig->clips[static_cast<size_t>(item.home.clip)].length, 60.0)
                                          * document->frameRate)));
    fla::Timeline* currentTimeline = nullptr;
    int at = 0;
    if (!_timelineView || !_timelineView->currentLayer(currentTimeline, at) || currentTimeline != timeline)
        at = 0;
    fla::Layer* layer = fla::scene3d::newSceneLayer(*timeline, *scene, frames);
    const QString base = QFileInfo(path).completeBaseName();
    if (!base.isEmpty())
        layer->name = base.toStdString();
    // Into the folder of the layer it goes above.
    if (at >= 0 && at < static_cast<int>(timeline->layers.size()))
    {
        fla::Layer* above = timeline->layers[static_cast<size_t>(at)];
        if (above && above->parentLayer && above->parentLayer->layerType == fla::Layer::Type::Folder)
            layer->parentLayer = above->parentLayer;
    }
    fla::CommandStack& stack = _editContext.commandStack();
    stack.beginMacro("Add 3D Scene");
    stack.push(fla::CommandPtr(new fla::scene3d::AddSceneCommand(document, scene)));
    stack.push(fla::CommandPtr(new fla::AddLayerCommand(timeline, std::max(0, at), layer, "Add 3D Scene")));
    stack.endMacro();
    stack.breakMergeChain();
    if (_timelineView)
    {
        _timelineView->refresh();
        _timelineView->setCurrentLayer(layer);
    }
    if (_phoenixView)
    {
        _phoenixView->clearCaches();
        _phoenixView->update();
    }
    const bool phoenix = _documentPath.isEmpty() || _documentPath.endsWith(".phx", Qt::CaseInsensitive);
    statusBar()->showMessage(phoenix
            ? "The Camera tool (C) moves the 3D camera, and Insert > 3D Scene > Paint paints on the model."
            : "Save As a Phoenix document (.phx) to keep the 3D scene: other formats leave it out.", 10000);
    return true;
}

void MainWindow::paint3DScene()
{
    fla::Document* document = _flaDocument ? _flaDocument->document : nullptr;
    fla::Timeline* timeline = editedTimeline();
    if (!document || !timeline)
        return;
    fla::Layer* layer = currentScene3DLayer();
    for (fla::Layer* each : timeline->layers)
        if (!layer && each && fla::scene3d::isScene(*each))
            layer = each;
    const fla::scene3d::ScenePtr scene = layer ? fla::scene3d::find(*document, *layer) : nullptr;
    if (!scene)
    {
        statusBar()->showMessage(layer ? "The 3D scene of this layer is not in the document."
                                       : "There is no 3D scene here yet: Insert > 3D Scene > From Model brings one in.", 5000);
        return;
    }
    if (_timelineView)
        _timelineView->setCurrentLayer(layer);
    if (!_paint3D)
    {
        _paint3D = new Paint3DWindow(this);
        Paint3DWindow* window = _paint3D;
        window->setObjectName("paint3DWindow");
        window->setAttribute(Qt::WA_DeleteOnClose);
        window->toolBar()->addSeparator();
        QAction* look = window->act("From Camera", Qt::Key_C, "Look through the layer's camera on this frame",
            [this] { look3DFromCamera(); });
        look->setObjectName("paint3DFromCamera");
        QAction* key = window->act("Set Camera", Qt::Key_K, "Put the layer's camera here on this frame, as a keyframe",
            [this] { set3DCameraHere(); });
        key->setObjectName("paint3DSetCamera");
        // The document's own history: a stroke is a step like any other.
        window->undoing = [this] { undo(); };
        window->redoing = [this] { redo(); };
        window->canUndo = [this] { return _editContext.commandStack().canUndo(); };
        window->canRedo = [this] { return _editContext.commandStack().canRedo(); };
        window->canvas()->painted = [this](const char* what) {
            fla::Document* shown = _flaDocument ? _flaDocument->document : nullptr;
            if (!shown || !_paint3D)
                return;
            _editContext.commandStack().push(
                fla::CommandPtr(new fla::scene3d::PaintSceneCommand(shown, _paint3D->canvas()->scene(), what)));
            _editContext.commandStack().breakMergeChain();
            if (_phoenixView)
                _phoenixView->update();
        };
        window->canvas()->placed = [this](size_t item, const painted3d::Placement& placement) {
            if (!_paint3DLayer || _paint3DLayer->isLocked())
            {
                if (_paint3DLayer)
                    _paint3D->statusBar()->showMessage("The layer is locked.", 3000);
                pose3DPainting();
                return;
            }
            const int at = _phoenixView ? _phoenixView->playheadFrame() : 0;
            // It stands there with the turn that faces it its way.
            painted3d::Placement to = placement;
            to.turn -= fla::scene3d::headingAt(*_paint3DLayer, item, at);
            fla::scene3d::place(_editContext.commandStack(), *_paint3DLayer, *_paint3D->canvas()->scene()->model, item, at, to);
            after3DPlacing(item);
            if (fla::scene3d::modelKeyed(*_paint3DLayer, item))
                _paint3D->statusBar()->showMessage(QString("The model is here on frame %1.").arg(at + 1), 3000);
        };
        QAction* keyModel = window->act("Key Model", QKeySequence(Qt::SHIFT | Qt::Key_K),
            "Give the model last placed a keyframe where it is on this frame. From then on, placing it on another frame moves it there over time",
            [this] { key3DModelHere(); });
        window->toolBar()->widgetForAction(keyModel)->setObjectName("paint3DKeyModel");
        window->whilePlacing(keyModel);
        connect(_player, &Player::currentFrameChanged, window, [this] { pose3DPainting(); });
    }
    _paint3DLayer = layer;
    _paint3D->setWindowTitle(QString::fromStdString(layer->name) + " - Paint 3D");
    Paint3DCanvas* canvas = _paint3D->canvas();
    canvas->aspect = static_cast<double>(std::max(1, document->width)) / std::max(1, document->height);
    canvas->show(scene, fla::scene3d::shotAt(fla::scene3d::cameraLayer(*layer), _phoenixView ? _phoenixView->playheadFrame() : 0).orbit(),
        fla::scene3d::airOf(*layer));
    pose3DPainting();
    _paint3D->setMaterials(fla::scene3d::lookOf(*layer) != fla::scene3d::ModelLook::Plain);
    _paint3D->show();
    _paint3D->raise();
    _paint3D->activateWindow();
}

void MainWindow::look3DFromCamera()
{
    if (_paint3D && _paint3DLayer && _phoenixView)
        _paint3D->canvas()->setOrbit(fla::scene3d::shotAt(fla::scene3d::cameraLayer(*_paint3DLayer), _phoenixView->playheadFrame()).orbit());
}

void MainWindow::set3DCameraHere()
{
    if (!_paint3D || !_paint3DLayer || !_phoenixView)
        return;
    fla::Layer& camera = fla::scene3d::cameraLayer(*_paint3DLayer);
    if (camera.isLocked())
    {
        _paint3D->statusBar()->showMessage("The layer is locked.", 3000);
        return;
    }
    const int at = _phoenixView->playheadFrame();
    fla::scene3d::key(_editContext.commandStack(), camera, at,
        fla::scene3d::shotAt(camera, at).from(_paint3D->canvas()->orbit()));
    if (_timelineView)
        _timelineView->refresh();
    _phoenixView->clearCaches();
    _phoenixView->update();
    if (_propertiesPanel)
        _propertiesPanel->refresh();
    _paint3D->statusBar()->showMessage(QString("The camera is here on frame %1.").arg(at + 1), 3000);
}

void MainWindow::sync3DPainting()
{
    if (!_paint3D)
        return;
    // Closed when an undo or another document took its layer away.
    const fla::Document* document = _flaDocument ? _flaDocument->document : nullptr;
    if (!document || !document->reachable().count(_paint3DLayer))
    {
        close3DPainting();
        return;
    }
    if (_paint3D->canvas()->busy())
        return;
    pose3DPainting();
    _paint3D->canvas()->setAir(fla::scene3d::airOf(*_paint3DLayer));
    _paint3D->refresh();
}

void MainWindow::close3DPainting()
{
    if (_paint3D)
    {
        // Gone now, not when the event loop comes round to it.
        Paint3DWindow* window = _paint3D;
        _paint3D = nullptr;
        window->canvas()->painted = nullptr;
        window->hide();
        window->deleteLater();
    }
    _paint3DLayer = nullptr;
}
