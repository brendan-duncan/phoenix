#pragma once

#include "behavior_engine.h"

#include <functional>
#include <utility>
#include <string>
#include <vector>

namespace fla {

class Document;
class Element;
class Layer;
class Frame;
class Symbol;
class SymbolInstance;

namespace behaviors {

/// The run of keyframes \a keyframe is in on \a layer: the keyframes one
/// after another that hold an instance of \a symbol at \a index, as first
/// and last frames.
void runOf(const Layer& layer, const Frame& keyframe, size_t index, const std::string& symbol, int& start, int& end);

/// The keyed place, turn, scale and alpha of the instance at \a index on
/// \a layer's keyframe holding \a frame, tweened there as a classic tween
/// runs; false when that keyframe has no instance of \a symbol there.
bool keyedOn(const Layer& layer, size_t index, const std::string& symbol, int frame, Transform& transform,
    Keyed& keyed, double frameRate = 24.0);

/// What \a instance's behaviors make of it on frame \a frame of its
/// timeline, given its keyed transform there.
Copies evaluateOn(Engine& engine, const SymbolInstance& instance, const Transform& keyed, int frame, double frameRate,
    std::string* error = nullptr);

/// \a key (as the Function view reads it: x, y, rotation, scaleX, alpha...)
/// of the first instance with behaviors on \a layer's keyframe holding
/// \a frame, as its behaviors leave it (their first copy); false when none
/// is there, or its behaviors leave no copy.
bool drivenValue(Engine& engine, const Layer& layer, int frame, const std::string& key, double frameRate, double& value);

/// Where behaviors hear sound: how loud \a document's scene sounds on a
/// frame, from 0 to 1. Set by the app, which can decode sounds; until it
/// is, behaviors hear silence.
using Hearing = std::function<double(const Document& document, int frame)>;
void setHearing(Hearing hearing);
/// The same, as a spectrum (bands low to high, 0 to 1) and a wave (-1 to
/// 1) on a frame; false when there is no sound to hear.
using Listening = std::function<bool(const Document& document, int frame, std::vector<double>& bands, std::vector<double>& wave)>;
void setListening(Listening listening);

/// How the layers \a layer is parented to move it on a frame (a, b, c, d,
/// tx, ty). Set by the app, which works the parent chain out; until it is,
/// behaviors see no parents.
using Rigging = std::function<bool(const Layer& layer, int frame, double matrix[6])>;
void setRigging(Rigging rigging);

/// How far left and right of the symbol's origin one of its frames (from 0)
/// draws, in its own pixels; false when it draws nothing. Set by the app,
/// which can measure art; until it is, behaviors measure nothing.
using Measuring = std::function<bool(const Symbol& symbol, int frame, double& left, double& right)>;
void setMeasuring(Measuring measuring);

/// A symbol's length in frames.
int lengthOf(const Symbol* symbol);

/// Bake to Keyframes: frames \a first to \a last of \a layer become a
/// keyframe each, and every instance with behaviors there is left where its
/// behaviors put it on that frame, its copies as instances of their own
/// beside it, and its behaviors taken off. What the frames show does not
/// change. Returns how many instances were baked (0: nothing to bake, and
/// the layer is untouched).
int bake(Engine& engine, Layer& layer, int first, int last, double frameRate, std::vector<std::string>* errors = nullptr);

/// Bake to a Motion Path: the span holding \a frame, with one instance alone
/// on it, becomes an object motion tween that moves, turns, scales and fades
/// it as its behaviors do, and its behaviors are taken off. It has only the
/// keys it takes to stay within \a tolerance (pixels, degrees and percent)
/// on every frame, with curves between them, so the path can be edited.
/// False, with \a problem saying why, when it can't be one: several copies,
/// something else on the keyframe. \a pivotOf is createMotionTween's.
bool bakeToMotion(Engine& engine, Layer& layer, int frame, double frameRate, double tolerance, std::string& problem,
    const std::function<std::pair<double, double>(const Element&)>& pivotOf = nullptr);

/// The frames of \a layer that instances with behaviors are on, as runs
/// (first and last frame), joined where they touch.
std::vector<std::pair<int, int>> runsWithBehaviors(const Layer& layer);

/// Bakes every behavior on \a layer, run by run. Returns how many
/// instances were baked.
int bakeAll(Engine& engine, Layer& layer, double frameRate, std::vector<std::string>* errors = nullptr);

} // namespace behaviors

} // namespace fla
