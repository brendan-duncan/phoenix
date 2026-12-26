#include "main_window.h"
#include "layers_panel.h"

#include "file_pick.h"
#include "modal.h"
#include "paint3d_window.h"
#include "phoenix_view.h"
#include "player.h"
#include "properties_panel.h"
#include "scene3d_picture.h"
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
#include "../paint3d/bare.h"

#include <QFileInfo>
#include <QSettings>
#include <QStatusBar>
#include <QToolBar>

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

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

/// Where something new goes: on the ground in the middle of what the painting
/// window, or else the camera, sees; and how much that sees there from top to
/// bottom.
painted3d::Vec3 MainWindow::middleOf3DView(const fla::Layer& layer, fla::scene3d::Scene& scene, double& view) const
{
    const int frame = _phoenixView ? _phoenixView->playheadFrame() : 0;
    scene.model->pose(fla::scene3d::poseAt(layer, *scene.model, frame, _flaDocument->document->frameRate));
    const bool painting = _paint3D && _paint3DLayer == &layer && _paint3D->isVisible();
    const painted3d::Orbit orbit = painting ? _paint3D->canvas()->orbit() : fla::scene3d::shotAt(fla::scene3d::cameraLayer(layer), frame).orbit();
    const painted3d::Camera camera = orbit.camera(1, 1);
    const painted3d::Vec3 ahead = painted3d::cameraAxes(camera).forward;
    const painted3d::Hit seen = scene.model->raycast(camera.eye, ahead, camera.nearest, 1e6, -1, true);
    painted3d::Vec3 at = seen.found ? camera.eye + ahead * (seen.distance * 0.98) : orbit.target;
    const painted3d::Hit ground = scene.model->raycast(at, {0.0, -1.0, 0.0}, 0.0, 1e6, -1, true);
    if (ground.found)
        at.y -= ground.distance;
    view = 2.0 * painted3d::length(at - camera.eye) * std::tan(camera.fov * 3.14159265358979 / 360.0);
    return at;
}

/// Shows models that were just made, picked in the painting window.
void MainWindow::added3DModels(const std::vector<size_t>& items)
{
    if (_paint3D)
        pose3DPainting();
    if (_paint3D && _paint3D->canvas()->tool() != Paint3DCanvas::Tool::Stamp)
    {
        _paint3D->startPlacing();
        _paint3D->canvas()->setPicked(items);
    }
    if (!items.empty())
        after3DPlacing(items.back());
    if (_paint3D)
        _paint3D->refresh();
}

void MainWindow::add3DShape(int shape, bool painting)
{
    fla::Document* document = _flaDocument ? _flaDocument->document : nullptr;
    if (!document || shape < 0 || shape >= painted3d::kShapes)
        return;
    const auto kind = static_cast<painted3d::Shape>(shape);
    fla::Layer* layer = painting && _paint3DLayer ? _paint3DLayer : currentScene3DLayer();
    const fla::scene3d::ScenePtr scene = layer ? fla::scene3d::find(*document, *layer) : nullptr;
    if (!scene)
    {
        // The first thing in a scene of its own.
        const bool wide = kind == painted3d::Shape::Plane || kind == painted3d::Shape::Sky;
        QString error;
        if (!new3DScene(painted3d::shapeModel(kind, wide ? 20.0 : 4.0), {}, error))
            modal::warning(this, "Add 3D Shape", error);
        return;
    }
    if (_paint3D)
        _paint3D->canvas()->end();
    double view = 0.0;
    painted3d::Vec3 at = middleOf3DView(*layer, *scene, view);
    // A round number of units, that looks like a good size from here.
    double size = view * (kind == painted3d::Shape::Plane ? 0.9 : 0.2);
    const double ten = std::pow(10.0, std::floor(std::log10(std::max(size, 1e-3))));
    size = ten * (size / ten < 1.5 ? 1.0 : size / ten < 3.5 ? 2.0 : size / ten < 7.5 ? 5.0 : 10.0);
    if (kind == painted3d::Shape::Sky)
    {
        // Around everything.
        const painted3d::Bounds all = scene->model->bounds();
        at = {(all.low.x + all.high.x) * 0.5, all.low.y, (all.low.z + all.high.z) * 0.5};
        size = std::ceil(painted3d::length(all.high - all.low) * 3.0);
    }
    else
    {
        // On the grid, so that one goes over another without a nudge.
        const double step = painting && _paint3D ? _paint3D->canvas()->step : size * 0.1;
        at.x = std::round(at.x / step) * step;
        at.z = std::round(at.z / step) * step;
    }
    const std::shared_ptr<painted3d::Model> joined = fla::scene3d::withShape(*scene, kind, size, at);
    fla::CommandStack& stack = _editContext.commandStack();
    stack.push(fla::CommandPtr(new fla::scene3d::AddModelCommand(document, scene, joined)));
    stack.breakMergeChain();
    added3DModels({joined->items.size() - 1});
}

/// What the painting window shows, if its layer can be changed.
fla::scene3d::ScenePtr MainWindow::laidOut3DScene()
{
    if (!_flaDocument || !_flaDocument->document || !_paint3D || !_paint3DLayer || !_paint3D->canvas()->scene())
        return nullptr;
    if (_paint3DLayer->isLocked())
    {
        _paint3D->statusBar()->showMessage("The layer is locked.", 3000);
        return nullptr;
    }
    _paint3D->canvas()->end();
    pose3DPainting();
    const fla::scene3d::ScenePtr scene = _paint3D->canvas()->scene();
    scene->model->pose(_paint3D->canvas()->pose());
    return scene;
}

void MainWindow::duplicate3DModels()
{
    const fla::scene3d::ScenePtr scene = laidOut3DScene();
    if (!scene || _paint3D->canvas()->picked().empty())
        return;
    Paint3DCanvas& canvas = *_paint3D->canvas();
    const std::vector<size_t> picked = canvas.picked();
    std::vector<fla::scene3d::Copy> copies;
    // Copies that were moved on from what they were made of go on that way:
    // a row of posts, or steps that wind up.
    bool repeats = _copied3D.size() == picked.size();
    for (size_t i = 0; repeats && i < picked.size(); ++i)
    {
        const auto made = std::find_if(_copied3D.begin(), _copied3D.end(), [&](const auto& pair) { return pair.second == picked[i]; });
        if (made == _copied3D.end() || made->first >= canvas.pose().size() || made->second >= canvas.pose().size()
            || !painted3d::present(scene->model->items[made->first]))
        {
            repeats = false;
            break;
        }
        const painted3d::Placement& from = canvas.pose()[made->first].place;
        const painted3d::Placement& to = canvas.pose()[made->second].place;
        const painted3d::Vec3 foot = fla::scene3d::footOf(*scene->model, picked[i]);
        const painted3d::Vec3 by = painted3d::placed(to).map(foot) - painted3d::placed(from).map(foot);
        copies.push_back({picked[i], by, to.turn - from.turn, to.scale / from.scale});
    }
    if (!repeats)
    {
        // Beside it, toward the right as it is seen.
        copies.clear();
        const painted3d::Bounds box = canvas.boundsOf(picked);
        const painted3d::Vec3 right = painted3d::cameraAxes(canvas.orbit().camera(1, 1)).right;
        const bool across = std::fabs(right.x) >= std::fabs(right.z);
        double by = (across ? box.high.x - box.low.x : box.high.z - box.low.z) * 1.1;
        if (canvas.snap && canvas.step > 0.0)
            by = std::ceil(by / canvas.step - 1e-6) * canvas.step;
        by = std::copysign(by, across ? right.x : right.z);
        for (const size_t item : picked)
            copies.push_back({item, across ? painted3d::Vec3{by, 0.0, 0.0} : painted3d::Vec3{0.0, 0.0, by}});
    }
    const std::vector<size_t> made = fla::scene3d::duplicate(_editContext.commandStack(), *_flaDocument->document, scene, copies,
        "Duplicate 3D Models", canvas.share);
    _copied3D.clear();
    for (size_t i = 0; i < made.size(); ++i)
        _copied3D.emplace_back(picked[i], made[i]);
    added3DModels(made);
}

void MainWindow::stamp3DModels(const std::vector<fla::scene3d::Copy>& copies)
{
    const fla::scene3d::ScenePtr scene = laidOut3DScene();
    if (!scene)
        return;
    const std::vector<size_t> made = fla::scene3d::duplicate(_editContext.commandStack(), *_flaDocument->document, scene, copies, "Stamp 3D Models",
        _paint3D->canvas()->share);
    added3DModels(made);
    _paint3D->statusBar()->showMessage(made.size() == 1 ? QString("1 copy") : QString("%1 copies").arg(made.size()), 4000);
}

void MainWindow::regroup3DModels(bool join)
{
    const fla::scene3d::ScenePtr scene = laidOut3DScene();
    if (!scene)
        return;
    const std::vector<size_t> picked = _paint3D->canvas()->picked();
    const auto say = [this](const char* text) { _paint3D->statusBar()->showMessage(text, 6000); };
    for (const size_t item : picked)
        if (!fla::scene3d::canRegroup(*_flaDocument->document, *scene, item))
            return say("A model that is animated or has keyframes can't be joined or separated.");
    if (join && picked.size() < 2)
        return say("Pick two or more models to join: Shift-click adds one.");
    std::vector<size_t> made;
    if (join)
        made = fla::scene3d::join(_editContext.commandStack(), *_flaDocument->document, scene, picked);
    else
    {
        fla::CommandStack& stack = _editContext.commandStack();
        stack.beginMacro("Separate 3D Models");
        for (const size_t item : picked)
        {
            // Those before have changed the model, which then has to stand again.
            scene->model->pose(fla::scene3d::poseAt(*_paint3DLayer, *scene->model, _phoenixView ? _phoenixView->playheadFrame() : 0,
                _flaDocument->document->frameRate));
            const std::vector<size_t> parts = fla::scene3d::separate(stack, *_flaDocument->document, scene, item);
            made.insert(made.end(), parts.begin(), parts.end());
        }
        stack.endMacro();
        if (made.empty())
            return say("This model is a single object already.");
    }
    added3DModels(made);
}

void MainWindow::replace3DModel()
{
    if (!laidOut3DScene() || _paint3D->canvas()->picked().empty())
        return;
    const fla::FLADocument* asked = _flaDocument;
    const std::weak_ptr<fla::scene3d::Scene> of = _paint3D->canvas()->scene();
    const size_t item = _paint3D->canvas()->picked().back();
    file_pick::open(this, "Replace Model", QSettings().value("importFolder").toString(), "3D Models (*.glb *.gltf)",
        [this, asked, of, item](const QString& path) {
            const fla::scene3d::ScenePtr scene = of.lock();
            if (_flaDocument != asked || !scene || laidOut3DScene() != scene)
                return;
            QSettings().setValue("importFolder", QFileInfo(path).absolutePath());
            painted3d::Model added;
            std::string error;
            size_t lost = 0;
            if (!painted3d::loadGltf(path.toStdString(), added, error))
            {
                modal::warning(this, "Replace Model",
                    QFileInfo(path).fileName() + " could not be read. " + QString::fromStdString(error));
                return;
            }
            fla::CommandStack& stack = _editContext.commandStack();
            if (!fla::scene3d::replaceModel(stack, *_flaDocument->document, scene, item, added, lost, error))
            {
                modal::warning(this, "Replace Model", QString::fromStdString(error));
                return;
            }
            stack.breakMergeChain();
            added3DModels({item});
            _paint3D->statusBar()->showMessage(lost == 0 ? QString("The model is replaced, with all its paint.")
                                                         : QString("The model is replaced. %1 of its strokes had nothing near them any more and are gone.").arg(lost),
                10000);
        });
}

void MainWindow::unshare3DPaint()
{
    const fla::scene3d::ScenePtr scene = laidOut3DScene();
    if (!scene)
        return;
    const std::vector<size_t> picked = _paint3D->canvas()->picked();
    if (!fla::scene3d::unsharePaint(_editContext.commandStack(), *_flaDocument->document, scene, picked))
    {
        _paint3D->statusBar()->showMessage("Its paint is its own already.", 4000);
        return;
    }
    added3DModels(picked);
    _paint3D->statusBar()->showMessage(picked.size() == 1 ? "It has paint of its own now." : "Each has paint of its own now.", 4000);
}

void MainWindow::share3DPaint()
{
    const fla::scene3d::ScenePtr scene = laidOut3DScene();
    if (!scene)
        return;
    const std::vector<size_t> picked = _paint3D->canvas()->picked();
    const auto say = [this](const char* text) { _paint3D->statusBar()->showMessage(text, 6000); };
    if (picked.size() < 2)
        return say("Pick the models that are to share, and last the one whose paint they get: Shift-click adds one.");
    if (!fla::scene3d::sharePaint(_editContext.commandStack(), *_flaDocument->document, scene, picked))
    {
        for (const size_t item : picked)
            if (!painted3d::alike(*scene->model, picked.back(), item))
                return say("Only copies of the same model can share their paint.");
        return say("They share their paint already.");
    }
    added3DModels(picked);
    say("They have the paint of the one picked last, and share it from now on.");
}

void MainWindow::delete3DModels()
{
    const fla::scene3d::ScenePtr scene = laidOut3DScene();
    if (!scene || _paint3D->canvas()->picked().empty())
        return;
    if (!fla::scene3d::remove(_editContext.commandStack(), *_flaDocument->document, scene, _paint3D->canvas()->picked()))
    {
        _paint3D->statusBar()->showMessage("A scene keeps at least one model. Delete its layer to take all of it away.", 6000);
        return;
    }
    _paint3D->canvas()->setPicked({});
    after3DPlacing(0);
    _paint3D->refresh();
}

void MainWindow::show3DModels(const std::vector<size_t>& items, bool on)
{
    if (!laidOut3DScene())
        return;
    fla::scene3d::Placements to;
    for (const size_t item : items)
    {
        if (item >= _paint3D->canvas()->pose().size() || _paint3D->canvas()->pose()[item].place.shown == on)
            continue;
        to.emplace_back(item, _paint3D->canvas()->pose()[item].place);
        to.back().second.shown = on;
    }
    if (to.empty())
        return;
    _paint3D->canvas()->placed(to);
    _paint3D->refresh();
    if (!on)
        _paint3D->statusBar()->showMessage("Hidden with the paint on it. The eye in the list of models brings it back.", 6000);
}

void MainWindow::lock3DModels(const std::vector<size_t>& items, bool on)
{
    const fla::scene3d::ScenePtr scene = laidOut3DScene();
    if (!scene)
        return;
    fla::scene3d::Attributes after = _paint3DLayer->extraAttributes;
    for (const size_t item : items)
        if (item < scene->model->items.size())
            fla::scene3d::setModelLocked(after, item, on);
    if (after == _paint3DLayer->extraAttributes)
        return;
    fla::CommandStack& stack = _editContext.commandStack();
    stack.push(fla::CommandPtr(new fla::SetPropertyCommand<fla::scene3d::Attributes>(
        _paint3DLayer->extraAttributes, _paint3DLayer->extraAttributes, after, on ? "Lock 3D Models" : "Unlock 3D Models")));
    stack.breakMergeChain();
    pose3DPainting();
    // Those locked are let go of, and nothing else is.
    std::vector<size_t> picked = _paint3D->canvas()->picked();
    std::erase_if(picked, [&](size_t item) { return fla::scene3d::modelLocked(*_paint3DLayer, item); });
    _paint3D->canvas()->setPicked(std::move(picked));
    _paint3D->statusBar()->showMessage(on ? "Locked: clicks pass it by. The padlock in the list of models, or Shift+L for all, unlocks it."
                                          : items.size() == 1 ? "It can be picked again." : "They can be picked again.", 4000);
}

void MainWindow::rename3DModel(size_t item, const std::string& name)
{
    const fla::scene3d::ScenePtr scene = laidOut3DScene();
    if (!scene || !fla::scene3d::renameModel(_editContext.commandStack(), *_flaDocument->document, scene, item, name))
        return;
    after3DPlacing(item);
    _paint3D->refresh();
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
    double view = 0.0;
    const painted3d::Vec3 at = middleOf3DView(*layer, *scene, view);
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
    added3DModels({joined->items.size() - 1});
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
    const int frame = _phoenixView ? _phoenixView->playheadFrame() : 0;
    _paint3D->canvas()->setPose(fla::scene3d::poseAt(*_paint3DLayer, *scene->model,
        frame, document->frameRate, &scene->held));
    std::vector<size_t> locked;
    for (size_t item = 0; item < scene->model->items.size(); ++item)
        if (fla::scene3d::modelLocked(*_paint3DLayer, item))
            locked.push_back(item);
    _paint3D->canvas()->setLocked(std::move(locked));
    const painted3d::RenderSettings settings = paint3DSettings();
    const bool turned = settings.drawing != _paint3D->canvas()->air().drawing;
    _paint3D->canvas()->setAir(settings);
    _paint3D->canvas()->skins.clear();
    if (_paint3D->onionSkin())
        for (const uint32_t other : {fla::scene3d::drawingBefore(*_paint3DLayer, frame), fla::scene3d::drawingAfter(*_paint3DLayer, frame)})
            if (other != 0 && other != settings.drawing)
                _paint3D->canvas()->skins.push_back(other);
    if (turned)
        _paint3D->refresh();
    std::vector<Paint3DCanvas::Way> ways;
    const auto follow = [](Paint3DCanvas::Way& way, const auto& at) {
        // Enough of them to look smooth, however long it is, and through
        // every keyframe.
        for (size_t k = 0; k < way.knots.size(); ++k)
        {
            way.points.push_back(at(way.knots[k].frame));
            if (k + 1 == way.knots.size() || way.knots[k].after <= 0)
                continue;
            const int steps = std::clamp(way.knots[k].after, 24, 200);
            for (int i = 1; i < steps; ++i)
                way.points.push_back(at(way.knots[k].frame + way.knots[k].after * static_cast<double>(i) / steps));
        }
    };
    for (size_t item = 0; item < scene->model->items.size(); ++item)
    {
        Paint3DCanvas::Way way;
        way.item = static_cast<int>(item);
        way.knots = fla::scene3d::modelKnots(*_paint3DLayer, item);
        const auto at = [&](double frame) {
            return fla::scene3d::standingAt(*_paint3DLayer, *scene->model, item, frame,
                fla::scene3d::placementAt(*_paint3DLayer, *scene->model, item, frame)).at;
        };
        follow(way, at);
        // On its ground, where it is seen.
        for (fla::scene3d::Knot& knot : way.knots)
            knot.at = at(knot.frame);
        if (!way.knots.empty())
            ways.push_back(std::move(way));
    }
    _paint3D->canvas()->filming.reset();
    if (_shows3DCameraWay)
    {
        const fla::Layer& camera = fla::scene3d::cameraLayer(*_paint3DLayer);
        Paint3DCanvas::Way way;
        way.knots = fla::scene3d::cameraKnots(camera);
        follow(way, [&](double frame) { return fla::scene3d::shotAt(camera, frame).camera(1, 1).eye; });
        for (const fla::scene3d::Knot& knot : way.knots)
            way.targets.push_back(fla::scene3d::shotAt(camera, knot.frame).target);
        _paint3D->canvas()->filming = fla::scene3d::shotAt(camera, _phoenixView ? _phoenixView->playheadFrame() : 0).camera(1600, 900);
        ways.push_back(std::move(way));
    }
    _paint3D->canvas()->setWays(std::move(ways));
    _paint3D->refreshModels();
}

/// Shapes the path of a model or the camera: shown as it goes, and one step
/// when it is done.
void MainWindow::bend3DWay(const Paint3DCanvas::Bend& bend, bool done)
{
    if (!_paint3D || !_paint3DLayer)
        return;
    fla::Layer& layer = bend.item < 0 ? fla::scene3d::cameraLayer(*_paint3DLayer) : *_paint3DLayer;
    if (layer.isLocked())
    {
        _paint3D->statusBar()->showMessage("The layer is locked.", 3000);
        return;
    }
    fla::Frame* frame = nullptr;
    for (fla::Frame* each : layer.frames)
        if (each && each->index == bend.frame)
            frame = each;
    if (!frame)
        return;
    const fla::scene3d::Attributes before = frame->extraAttributes;
    if (bend.item < 0)
    {
        fla::scene3d::moveCameraKnot(frame->extraAttributes, bend.by);
        fla::scene3d::moveCameraTarget(frame->extraAttributes, bend.targetBy);
        if (bend.way || bend.straight)
            fla::scene3d::bendCameraKnot(frame->extraAttributes, bend.way);
    }
    else
    {
        const size_t item = static_cast<size_t>(bend.item);
        fla::scene3d::moveModelKnot(*frame, item, bend.by);
        if (bend.way || bend.straight)
            fla::scene3d::bendModelKnot(*frame, item, bend.way);
    }
    // Shown while it is so, and then as it was: only the step changes it.
    if (!done)
    {
        pose3DPainting();
        frame->extraAttributes = before;
        return;
    }
    const fla::scene3d::Attributes after = std::exchange(frame->extraAttributes, before);
    if (after != before)
    {
        fla::CommandStack& stack = _editContext.commandStack();
        stack.push(fla::CommandPtr(new fla::SetPropertyCommand<fla::scene3d::Attributes>(frame->extraAttributes, before, after,
            bend.item < 0 ? "Shape Camera Path" : "Shape 3D Path")));
        stack.breakMergeChain();
    }
    if (_phoenixView)
    {
        _phoenixView->clearCaches();
        _phoenixView->update();
    }
    if (_propertiesPanel)
        _propertiesPanel->refresh();
    pose3DPainting();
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
    const std::vector<size_t> picked = _paint3D->canvas()->picked();
    if (picked.empty())
    {
        _paint3D->statusBar()->showMessage("Click a model to pick it first.", 4000);
        return;
    }
    const size_t item = picked.back();
    const int at = _phoenixView->playheadFrame();
    _editContext.commandStack().beginMacro("Key 3D Model");
    for (const size_t each : picked)
        fla::scene3d::keyModel(_editContext.commandStack(), *_paint3DLayer, model, each, at);
    _editContext.commandStack().endMacro();
    after3DPlacing(item);
    const std::string& name = model.items[item].name;
    _paint3D->statusBar()->showMessage(QString("%1 has a keyframe on frame %2. Go to another frame and place it there to have it move.")
                                           .arg(name.empty() ? QString("The model") : QString::fromStdString(name)).arg(at + 1), 8000);
}

bool MainWindow::import3DScene(const QString& path, QString& error)
{
    painted3d::Model model;
    std::string why;
    if (!painted3d::loadGltf(path.toStdString(), model, why))
    {
        error = QFileInfo(path).fileName() + " could not be read. " + QString::fromStdString(why);
        return false;
    }
    return new3DScene(std::move(model), QFileInfo(path).completeBaseName(), error);
}

/// A scene of \a model on a layer of its own, named \a base.
bool MainWindow::new3DScene(painted3d::Model model, const QString& base, QString& error)
{
    fla::Document* document = _flaDocument ? _flaDocument->document : nullptr;
    fla::Timeline* timeline = editedTimeline();
    if (!document || !timeline)
    {
        error = "No document is open.";
        return false;
    }
    std::string why;
    const fla::scene3d::ScenePtr scene = fla::scene3d::make(*document, std::move(model), {}, why);
    if (!scene)
    {
        error = QString::fromStdString(why);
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
        statusBar()->showMessage(layer ? QString::fromStdString(fla::scene3d::whyNot(*document, fla::scene3d::nameOf(*layer)))
                                       : "There is no 3D scene here yet: Insert > 3D Scene brings a model or a plain shape in.", 5000);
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
        window->canvas()->placed = [this](const fla::scene3d::Placements& placements) {
            if (!_paint3DLayer || _paint3DLayer->isLocked())
            {
                if (_paint3DLayer)
                    _paint3D->statusBar()->showMessage("The layer is locked.", 3000);
                pose3DPainting();
                return;
            }
            const int at = _phoenixView ? _phoenixView->playheadFrame() : 0;
            // It stands there with the turn that faces it its way.
            fla::scene3d::Placements to = placements;
            bool keyed = false;
            for (auto& [item, placement] : to)
            {
                placement.turn -= fla::scene3d::headingAt(*_paint3DLayer, item, at);
                keyed = keyed || fla::scene3d::modelKeyed(*_paint3DLayer, item);
            }
            fla::scene3d::place(_editContext.commandStack(), *_paint3DLayer, *_paint3D->canvas()->scene()->model, at, to,
                to.size() > 1 ? "Place 3D Models" : "Place 3D Model");
            after3DPlacing(to.back().first);
            if (keyed)
                _paint3D->statusBar()->showMessage(QString("The model is here on frame %1.").arg(at + 1), 3000);
        };
        window->canvas()->bending = [this](const Paint3DCanvas::Bend& bend, bool done) { bend3DWay(bend, done); };
        window->drawings = [this](Paint3DWindow::Drawings what) { draw3DFrameByFrame(static_cast<int>(what)); };
        window->canvas()->findBare = [this] { return bare3DSpots(); };
        window->canvas()->goTo = [this](int frame) { _player->setCurrentFrame(frame); };
        window->canvas()->stamped = [this](const std::vector<fla::scene3d::Copy>& copies) { stamp3DModels(copies); };
        window->setLayout3D({[this](int shape) { add3DShape(shape, true); },
            [this] {
                if (_timelineView)
                    _timelineView->setCurrentLayer(_paint3DLayer);
                add3DModel();
            }, [this] { duplicate3DModels(); },
            [this] { regroup3DModels(true); }, [this] { regroup3DModels(false); }, [this] { replace3DModel(); }, [this] { unshare3DPaint(); }, [this] { share3DPaint(); },
            [this] { delete3DModels(); }, [this](const std::vector<size_t>& items, bool on) { show3DModels(items, on); },
            [this](const std::vector<size_t>& items, bool on) { lock3DModels(items, on); },
            [this] {
                std::vector<size_t> all = _paint3D->canvas()->locked();
                lock3DModels(all, false);
            },
            [this](size_t item, const std::string& name) { rename3DModel(item, name); },
            [] { return Paint3DModels::Signs{layericons::visible(), layericons::hidden(), layericons::locked(), layericons::unlocked()}; },
            [this](bool on) {
                _shows3DCameraWay = on;
                pose3DPainting();
            }});
        _shows3DCameraWay = false;
        QAction* keyModel = window->act("Key Model", QKeySequence(Qt::SHIFT | Qt::Key_K),
            "Give the models picked a keyframe where they are on this frame. From then on, placing them on another frame moves them there over time",
            [this] { key3DModelHere(); });
        window->toolBar()->widgetForAction(keyModel)->setObjectName("paint3DKeyModel");
        window->whilePlacing(keyModel);
        connect(_player, &Player::currentFrameChanged, window, [this] { pose3DPainting(); });
    }
    const bool another = _paint3DLayer != layer || !_paint3D->canvas()->scene();
    _paint3DLayer = layer;
    if (another)
        _copied3D.clear();
    _paint3D->setWindowTitle(QString::fromStdString(layer->name) + " - Paint 3D");
    Paint3DCanvas* canvas = _paint3D->canvas();
    canvas->aspect = static_cast<double>(std::max(1, document->width)) / std::max(1, document->height);
    canvas->show(scene, fla::scene3d::shotAt(fla::scene3d::cameraLayer(*layer), _phoenixView ? _phoenixView->playheadFrame() : 0).orbit(),
        paint3DSettings());
    pose3DPainting();
    if (another)
        _paint3D->fitStep();
    _paint3D->setMaterials(fla::scene3d::lookOf(*layer) != fla::scene3d::ModelLook::Plain);
    _paint3D->show();
    _paint3D->raise();
    _paint3D->activateWindow();
}

/// How the paint looks in the window: as it was painted, on the playhead's
/// frame.
painted3d::RenderSettings MainWindow::paint3DSettings() const
{
    painted3d::RenderSettings settings = fla::scene3d::settingsAt(*_paint3DLayer, _phoenixView ? _phoenixView->playheadFrame() : 0);
    settings.thickness = 1.0;
    settings.wobble = 0.0;
    settings.boil = 0;
    settings.drawn = 1.0;
    return settings;
}

/// The drawings that a scene's layer shows in turn.
void MainWindow::draw3DFrameByFrame(int what)
{
    using Do = Paint3DWindow::Drawings;
    const Do todo = static_cast<Do>(what);
    fla::Document* document = _flaDocument ? _flaDocument->document : nullptr;
    if (!document || !_paint3D || !_paint3DLayer || !_phoenixView)
        return;
    fla::Layer& layer = *_paint3DLayer;
    const int at = _phoenixView->playheadFrame();
    if (todo == Do::Before || todo == Do::After)
    {
        int to = -1;
        for (const fla::Frame* each : layer.frames)
            if (each && fla::scene3d::drawingOf(*each) >= 0 && (todo == Do::Before ? each->index < at && each->index > to : each->index > at && (to < 0 || each->index < to)))
                to = each->index;
        if (to < 0)
            _paint3D->statusBar()->showMessage(todo == Do::Before ? "There is no drawing before this frame." : "There is no drawing after this frame.", 3000);
        else
            _player->setCurrentFrame(to);
        return;
    }
    if (todo == Do::Skins)
    {
        pose3DPainting();
        _paint3D->canvas()->update();
        return;
    }
    if (layer.isLocked())
    {
        _paint3D->statusBar()->showMessage("The layer is locked.", 3000);
        return;
    }
    const auto here = std::find_if(layer.frames.begin(), layer.frames.end(), [&](const fla::Frame* each) { return each && each->index == at; });
    if (todo != Do::None && here != layer.frames.end() && fla::scene3d::drawingOf(**here) > 0)
    {
        _paint3D->statusBar()->showMessage("A drawing begins on this frame already. Go to another frame first.", 4000);
        return;
    }
    const fla::scene3d::ScenePtr& scene = _paint3D->canvas()->scene();
    const uint32_t now = fla::scene3d::drawingAt(layer, at);
    if (todo == Do::Copy && now == 0)
    {
        _paint3D->statusBar()->showMessage("There is no drawing here to copy yet: New Drawing begins one.", 4000);
        return;
    }
    const int number = todo == Do::None ? 0 : fla::scene3d::freshDrawing(layer, scene->painting.strokes());
    const char* name = todo == Do::None ? "No 3D Drawing" : todo == Do::Copy ? "Duplicate 3D Drawing" : "New 3D Drawing";
    fla::CommandStack& stack = _editContext.commandStack();
    stack.beginMacro(name);
    if (todo == Do::Copy)
    {
        std::vector<painted3d::SurfaceStroke> copies;
        for (const painted3d::SurfaceStroke& stroke : scene->painting.strokes())
            if (!stroke.hidden && stroke.drawing == now)
            {
                copies.push_back(stroke);
                copies.back().drawing = static_cast<uint32_t>(number);
            }
        if (!copies.empty())
        {
            scene->changed(scene->painting.add(std::move(copies)));
            stack.push(fla::CommandPtr(new fla::scene3d::PaintSceneCommand(document, scene, name)));
        }
    }
    fla::scene3d::keyDrawing(stack, layer, at, number, name);
    stack.endMacro();
    stack.breakMergeChain();
    if (_timelineView)
        _timelineView->refresh();
    _phoenixView->clearCaches();
    _phoenixView->update();
    if (_propertiesPanel)
        _propertiesPanel->refresh();
    sync3DPainting();
    _paint3D->statusBar()->showMessage(todo == Do::None ? QString("No drawing shows from frame %1 on.").arg(at + 1)
                                                        : QString("Drawing %1 begins on frame %2.").arg(number).arg(at + 1), 4000);
}

/// Looks for what is unpainted along the whole shot of the layer painted on.
std::vector<painted3d::SurfaceStroke> MainWindow::bare3DSpots()
{
    const fla::Document* document = _flaDocument ? _flaDocument->document : nullptr;
    if (!document || !_paint3DLayer || !_paint3D->canvas()->scene())
        return {};
    fla::scene3d::Scene& scene = *_paint3D->canvas()->scene();
    const fla::Layer& filmed = fla::scene3d::cameraLayer(*_paint3DLayer);
    const int frames = std::max({fla::timeline::layerEnd(*_paint3DLayer), 1});
    // Small pictures of moments all along it: what is bare for a moment only
    // is hardly seen.
    constexpr int kMoments = 48;
    const int moments = std::min(frames, kMoments);
    const int height = 180;
    const int width = std::clamp(height * std::max(1, document->width) / std::max(1, document->height), 60, 600);
    painted3d::BareSpots spots(*scene.model);
    for (int i = 0; i < moments && !spots.full(); ++i)
    {
        const double frame = moments > 1 ? static_cast<double>(i) * (frames - 1) / (moments - 1) : 0.0;
        const painted3d::Camera camera = fla::scene3d::shotAt(filmed, frame).camera(width, height);
        painted3d::RenderSettings settings = fla::scene3d::settingsAt(*_paint3DLayer, frame);
        settings.hazeHalf = 0.0;
        settings.wobble = 0.0;
        settings.drawn = 1.0;
        const QImage paint = scene3d_picture::draw(scene, fla::scene3d::poseAt(*_paint3DLayer, *scene.model, frame, document->frameRate), camera, settings, {true});
        if (paint.isNull())
            break;
        painted3d::Picture picture{paint.width(), paint.height(), {}};
        for (int y = 0; y < paint.height(); ++y)
            picture.rgba.insert(picture.rgba.end(), paint.constScanLine(y), paint.constScanLine(y) + paint.width() * 4);
        spots.look(camera, picture);
    }
    std::vector<painted3d::SurfaceStroke> marks = spots.marks({1.0f, 0.15f, 0.65f});
    _paint3D->statusBar()->showMessage(marks.empty() ? "The camera sees no bare spots." : "What the camera will see bare is marked in pink.", 5000);
    return marks;
}

void MainWindow::pin3DLayer()
{
    const fla::Document* document = _flaDocument ? _flaDocument->document : nullptr;
    fla::Layer* layer = nullptr;
    fla::Timeline* timeline = nullptr;
    int index = 0;
    if (document && _timelineView && _timelineView->currentLayer(timeline, index) && timeline && index >= 0 &&
        index < static_cast<int>(timeline->layers.size()))
        layer = timeline->layers[static_cast<size_t>(index)];
    else if (document && _phoenixView)
        layer = const_cast<fla::Layer*>(_phoenixView->activeLayer());
    if (!layer || !_phoenixView)
        return;
    if (fla::scene3d::pinnable(*layer).empty())
    {
        statusBar()->showMessage(fla::scene3d::isScene(*layer) || layer->layerType == fla::Layer::Type::Folder
                ? "Pick the layer of 2D art to pin first." : "There is no 3D scene on this timeline to pin the layer in.", 5000);
        return;
    }
    if (layer->isLocked())
    {
        statusBar()->showMessage("The layer is locked.", 3000);
        return;
    }
    statusBar()->showMessage(QString("Click the place in the 3D scene for %1 to follow. Esc cancels.").arg(QString::fromStdString(layer->name)));
    _phoenixView->pickPoint([this, layer](const QPointF* clicked) {
        statusBar()->clearMessage();
        const fla::Document* now = _flaDocument ? _flaDocument->document : nullptr;
        if (!clicked || !now || !now->reachable().count(layer))
            return;
        const int frame = _phoenixView->playheadFrame();
        // Where the layer is now is where it stays on this frame.
        QTransform placed = _phoenixView->placementOf(layer);
        if (std::fabs(placed.determinant()) < 1e-12)
        {
            statusBar()->showMessage("The layer is out of sight on this frame. Go to one it shows on to pin it anew.", 6000);
            return;
        }
        fla::scene3d::Pin pin;
        pin.cut = true;
        fla::scene3d::pinOf(*layer, pin);
        const std::vector<const fla::Layer*> scenes = fla::scene3d::pinnable(*layer);
        // The first scene with a model there, or else with only air.
        const fla::Layer* chosen = nullptr;
        fla::scene3d::Pin best;
        for (const fla::Layer* scene : scenes)
        {
            if (!scene->isVisible())
                continue;
            bool invertible = false;
            const QTransform toScene = _phoenixView->placementOf(scene).inverted(&invertible);
            if (!invertible)
                continue;
            // Following a peg comes first, and the pin after that.
            const QTransform rigged = _phoenixView->riggingOf(layer);
            bool rigInvertible = false;
            const QTransform undone = rigged.inverted(&rigInvertible);
            if (!rigInvertible)
                continue;
            const QTransform t = undone * placed * toScene;
            const QPointF at = toScene.map(*clicked);
            fla::scene3d::Pin here = pin;
            if (!fla::scene3d::pinTo(*now, *scene, frame, {at.x(), at.y()},
                    fla::Transform(t.m11(), t.m12(), t.m21(), t.m22(), t.dx(), t.dy()), here))
                continue;
            if (!chosen || (here.onModel && !best.onModel))
            {
                chosen = scene;
                best = here;
            }
        }
        if (!chosen)
        {
            statusBar()->showMessage("There is no 3D scene shown there.", 5000);
            return;
        }
        fla::scene3d::Attributes after = layer->extraAttributes;
        fla::scene3d::setPin(after, &best);
        fla::CommandStack& stack = _editContext.commandStack();
        stack.push(fla::CommandPtr(new fla::SetPropertyCommand<fla::scene3d::Attributes>(
            layer->extraAttributes, layer->extraAttributes, after, "Pin in 3D")));
        stack.breakMergeChain();
        _phoenixView->invalidateBounds();
        _phoenixView->clearCaches();
        _phoenixView->update();
        if (_propertiesPanel)
            _propertiesPanel->refresh();
        statusBar()->showMessage(best.onModel ? "The layer follows that place from now on."
                                              : "There is no model there, so the layer follows a point in the air, as far off as what the camera looks at.", 8000);
    });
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
