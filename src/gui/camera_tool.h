#pragma once

#include "tool.h"

#include "../edit/camera.h"
#include "../edit/scene3d.h"

#include <QPointF>

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace fla {
class Command;
class CommandStack;
class Frame;
class Layer;
class SymbolInstance;
}

/// The Camera tool (C), for Phoenix's multiplane camera: drag to pan,
/// Shift-drag to zoom in and out, Alt-drag to turn the camera about the
/// stage's middle. What it does is keyed on the frame shown: a keyframe of
/// the camera there takes it, made (and tweened from the one before) when
/// there is none. The scene gets its camera on the first use. A scene
/// filmed by the FLA's own camera layer has that moved: its keyframes'
/// camera instance.
/// With a painted 3D scene's layer current it moves that layer's 3D camera
/// instead: drag to go round the model, Shift-drag to go nearer or farther,
/// Alt-drag to slide the view, Ctrl-drag to look round from where it stands
/// and Ctrl-Shift-drag to go forward, back and sideways through the scene.
class CameraTool : public Tool
{
public:
    /// \a camera gives the scene's camera layer, adding one when there is
    /// none (null when there is no scene): Phoenix's, or the FLA's own.
    /// \a scene3D gives the layer with the 3D camera when the current one
    /// shows a 3D scene, or null.
    CameraTool(fla::CommandStack& commands, std::function<fla::Layer*()> camera, std::function<fla::Layer*()> scene3D);

    QString name() const override { return "Camera"; }
    QCursor cursor() const override { return Qt::SizeAllCursor; }

    bool mousePress(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos) override;
    bool mouseMove(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos) override;
    bool mouseRelease(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos) override;
    bool keyPress(PhoenixView& view, QKeyEvent* event) override;
    void paintOverlay(PhoenixView& view, QPainter& painter, double scale) override;
    bool showsSelectionBounds() const override { return false; }
    /// Ctrl looks round in a 3D scene.
    bool usesControlKey() const override { return _scene3D && _scene3D(); }
    void deactivate(PhoenixView& view) override;

private:
    /// The camera keyframe on the frame shown, made when there is none.
    fla::Frame* keyframe(PhoenixView& view, fla::Layer* layer);
    void finish(PhoenixView& view, bool keep);
    /// Keys \a state on the keyframe being dragged.
    void key(const fla::camera::State& state);

    fla::CommandStack& _commands;
    std::function<fla::Layer*()> _camera;
    std::function<fla::Layer*()> _scene3D;
    /// Moving a 3D scene's camera, from where it was.
    bool _in3D = false;
    fla::scene3d::Shot _startShot;
    /// How far a drag the stage's height long travels.
    double _pace = 1.0;

    bool _dragging = false;
    /// Whether the drag has gone anywhere: a click makes no key.
    bool _moved = false;
    /// The last command before the gesture.
    const fla::Command* _lastBefore = nullptr;
    bool _madeKey = false;
    QPointF _grab;
    fla::camera::State _start;
    fla::Frame* _frame = nullptr;
    std::vector<std::pair<std::string, std::string>> _before;
    /// The FLA camera's instance on that keyframe, and its matrix before.
    fla::SymbolInstance* _instance = nullptr;
    fla::Transform _beforeMatrix;
};
