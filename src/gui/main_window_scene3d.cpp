#include "main_window.h"

#include "file_pick.h"
#include "modal.h"
#include "paint3d_window.h"
#include "phoenix_view.h"
#include "timeline_view.h"

#include "../data/document.h"
#include "../data/fla_document.h"
#include "../data/frame.h"
#include "../data/layer.h"
#include "../data/timeline.h"
#include "../edit/command_stack.h"
#include "../edit/layer_commands.h"
#include "../edit/scene3d.h"
#include "../edit/timeline_edit.h"

#include <QFileInfo>
#include <QSettings>
#include <QStatusBar>
#include <QToolBar>

#include <algorithm>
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
    }
    _paint3DLayer = layer;
    _paint3D->setWindowTitle(QString::fromStdString(layer->name) + " - Paint 3D");
    Paint3DCanvas* canvas = _paint3D->canvas();
    canvas->aspect = static_cast<double>(std::max(1, document->width)) / std::max(1, document->height);
    canvas->show(scene, fla::scene3d::shotAt(fla::scene3d::cameraLayer(*layer), _phoenixView ? _phoenixView->playheadFrame() : 0).orbit(),
        fla::scene3d::airOf(*layer));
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
