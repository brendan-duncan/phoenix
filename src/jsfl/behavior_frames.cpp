#include "../edit/property_links.h"
#include "behavior_frames.h"

#include "../data/document.h"
#include "../data/frame.h"
#include "../data/group.h"
#include "../data/layer.h"
#include "../data/shape.h"
#include "../data/symbol.h"
#include "../data/symbol_instance.h"
#include "../data/timeline.h"
#include "../edit/controllers.h"
#include "../edit/element_clone.h"
#include "../edit/frame_bake.h"
#include "../edit/function_curves.h"
#include "../edit/graphic_loop.h"
#include "../edit/motion_object.h"
#include "../edit/timeline_edit.h"
#include "../edit/transform_blend.h"
#include "../edit/tween_ease.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <tuple>

namespace fla::behaviors {

namespace {

Hearing& hearing()
{
    static Hearing set;
    return set;
}

} // namespace

Listening& listening()
{
    static Listening given;
    return given;
}

void setListening(Listening given)
{
    listening() = std::move(given);
}

void setHearing(Hearing given)
{
    hearing() = std::move(given);
}

namespace {

Rigging& rigging()
{
    static Rigging set;
    return set;
}

} // namespace

void setRigging(Rigging given)
{
    rigging() = std::move(given);
}

namespace {

Measuring& measuring()
{
    static Measuring set;
    return set;
}

} // namespace

void setMeasuring(Measuring given)
{
    measuring() = std::move(given);
}

namespace {

/// How deep behaviors are running inside others: one asking about another
/// instance, or about the layers it is parented to, runs theirs.
thread_local int nesting = 0;
/// A parent chain is followed this deep at most.
constexpr int kDeepestParents = 16;

struct Nested
{
    Nested() { ++nesting; }
    ~Nested() { --nesting; }
    Nested(const Nested&) = delete;
    Nested& operator=(const Nested&) = delete;
};

const Frame* keyframeAt(const Layer& layer, int frame)
{
    for (const Frame* keyframe : layer.frames)
        if (keyframe && frame >= keyframe->index && frame < keyframe->index + std::max(1, keyframe->duration))
            return keyframe;
    return nullptr;
}

bool holds(const Frame* keyframe, size_t index, const std::string& symbol)
{
    if (!keyframe || index >= keyframe->elements.size() || !keyframe->elements[index] ||
        keyframe->elements[index]->elementType() != Element::Type::SymbolInstance)
        return false;
    return static_cast<const SymbolInstance*>(keyframe->elements[index])->libraryItemName == symbol;
}

TweenRotation rotationOf(const Frame& frame)
{
    if (frame.motionTweenRotate == "clockwise")
        return TweenRotation::Clockwise;
    if (frame.motionTweenRotate == "counter-clockwise")
        return TweenRotation::CounterClockwise;
    if (frame.motionTweenRotate == "none")
        return TweenRotation::None;
    return TweenRotation::Auto;
}

} // namespace

void runOf(const Layer& layer, const Frame& keyframe, size_t index, const std::string& symbol, int& start, int& end)
{
    start = keyframe.index;
    end = keyframe.index + std::max(1, keyframe.duration) - 1;
    for (const Frame* before = keyframeAt(layer, start - 1); start > 0 && holds(before, index, symbol);
         before = keyframeAt(layer, start - 1))
        start = before->index;
    for (const Frame* after = keyframeAt(layer, end + 1); holds(after, index, symbol); after = keyframeAt(layer, end + 1))
        end = after->index + std::max(1, after->duration) - 1;
}

bool keyedOn(const Layer& layer, size_t index, const std::string& symbol, int frame, Transform& transform, Keyed& keyed,
    double frameRate)
{
    const Frame* span = keyframeAt(layer, frame);
    if (!holds(span, index, symbol))
        return false;
    const auto* instance = static_cast<const SymbolInstance*>(span->elements[index]);
    transform = instance->transform;
    // An object motion tween, along its curves.
    if (span->otherTweenType == "motion object" && frame > span->index)
        if (const std::string* xml = timeline::motionOf(const_cast<Frame&>(*span)))
        {
            // Asked frame after frame: read once.
            static thread_local std::string read;
            static thread_local MotionObject motion;
            static thread_local bool moves = false;
            if (read != *xml)
            {
                read = *xml;
                motion = MotionObject();
                moves = motion.parse(read);
            }
            if (moves)
                transform = applyMotion(instance->transform, instance->transformationPoint, motion.at(0.0, frameRate),
                    motion.at(frame - span->index, frameRate));
        }
    // Part way through a classic tween, eased and turned as it plays.
    if (span->tweenType == TweenType::Motion && frame > span->index)
    {
        const int endIndex = span->index + std::max(1, span->duration);
        for (const Frame* next : layer.frames)
        {
            if (!next || next->index != endIndex || index >= next->elements.size() || !next->elements[index])
                continue;
            const double t = easeProgress(static_cast<double>(frame - span->index) / std::max(1, span->duration),
                span->acceleration, span->hasCustomEase ? span->customEase : std::vector<Point>(), span->easeMethod);
            const TweenRotation rotation = rotationOf(*span);
            const int turns = rotation == TweenRotation::Clockwise || rotation == TweenRotation::CounterClockwise
                ? std::max(0, span->motionTweenRotateTimes) : 0;
            transform = blendTransforms(instance->transform, next->elements[index]->transform, t, rotation, turns);
            break;
        }
    }
    keyed = keyedOf(transform, instance->transformationPoint, instance->colorTransform);
    return true;
}

namespace {

/// The instances whose behaviors are being worked out, one inside another.
std::vector<const SymbolInstance*>& activeInstances()
{
    static thread_local std::vector<const SymbolInstance*> active;
    return active;
}

/// Whether \a element shows the same on every frame of a span it holds still
/// on: nothing in it plays or is moved by behaviors.
bool still(const Element& element, int depth = 0)
{
    if (depth > 8)
        return false;
    if (element.elementType() == Element::Type::Group)
    {
        for (const Element* member : static_cast<const Group&>(element).members)
            if (member && !still(*member, depth + 1))
                return false;
        return true;
    }
    if (element.elementType() != Element::Type::SymbolInstance)
        return true;
    const auto& instance = static_cast<const SymbolInstance&>(element);
    if (any(instance) || (lengthOf(instance.symbol) > 1 && instance.loopType != LoopType::SingleFrame))
        return false;
    if (instance.symbol && !instance.symbol->timelines.empty() && instance.symbol->timelines.front())
        for (const Layer* layer : instance.symbol->timelines.front()->layers)
            for (const Frame* frame : layer ? layer->frames : std::vector<Frame*>())
                for (const Element* inside : frame ? frame->elements : std::vector<Element*>())
                    if (inside && !still(*inside, depth + 1))
                        return false;
    return true;
}

void linesOf(Engine& engine, const Layer& layer, int frame, double frameRate, const Transform& to, int depth,
    physics::Lines& lines);

/// Adds what \a element draws, moved by \a to; \a kept is the element it was
/// copied from, whose behaviors count, or null.
void linesOf(Engine& engine, const Element& element, const Element* kept, int frame, double frameRate, const Transform& to,
    int depth, physics::Lines& lines)
{
    if (element.elementType() == Element::Type::Shape)
    {
        Transform placed = to;
        flatten(static_cast<const Shape&>(element), placed.concatenate(element.transform), false, lines);
    }
    else if (element.elementType() == Element::Type::Group)
    {
        for (const Element* member : static_cast<const Group&>(element).members)
            if (member)
                linesOf(engine, *member, nullptr, frame, frameRate, to, depth, lines);
    }
    else if (element.elementType() == Element::Type::SymbolInstance && depth < 8)
    {
        const auto& instance = static_cast<const SymbolInstance&>(element);
        if (!instance.symbol || instance.symbol->timelines.empty() || !instance.symbol->timelines.front())
            return;
        Copies copies(1);
        const auto* original = dynamic_cast<const SymbolInstance*>(kept);
        const auto& active = activeInstances();
        if (original && any(*original) && active.size() < 16 &&
            std::find(active.begin(), active.end(), original) == active.end())
            copies = evaluateOn(engine, *original, instance.transform, frame, frameRate);
        // A graphic has been played on to its first frame, which can be past
        // its end, round its loop; a clip shows its first drawing.
        const int inside = instance.symbolType == SymbolType::Graphic
            ? graphicFrame(instance.loopType, instance.firstFrame, instance.lastFrame, lengthOf(instance.symbol), 0) : 0;
        for (const Delta& copy : copies)
        {
            Transform placed = to;
            placed.concatenate(apply(instance.transform, instance.transformationPoint, copy));
            for (const Layer* layer : instance.symbol->timelines.front()->layers)
                if (layer)
                    linesOf(engine, *layer, inside, frameRate, placed, depth + 1, lines);
        }
    }
}

/// Adds what \a layer shows on \a frame, moved by \a to.
void linesOf(Engine& engine, const Layer& layer, int frame, double frameRate, const Transform& to, int depth,
    physics::Lines& lines)
{
    const Frame* span = keyframeAt(layer, frame);
    if (!span)
        return;
    const Frame* next = keyframeAt(layer, span->index + std::max(1, span->duration));
    std::vector<const Element*> kept;
    for (const Element* element : span->elements)
        if (element)
            kept.push_back(element);
    const std::vector<Element*> shown = frames::elementsAt(*span, next, frame - span->index, frameRate, nullptr);
    for (size_t i = 0; i < shown.size(); ++i)
    {
        linesOf(engine, *shown[i], shown.size() == kept.size() ? kept[i] : nullptr, frame, frameRate, to, depth, lines);
        delete shown[i];
    }
}

/// How the layers \a layer is parented to move it; as it is without any.
Transform parentsOf(const Layer& layer, int frame)
{
    double m[6] = {1, 0, 0, 1, 0, 0};
    if (nesting >= kDeepestParents || !rigging())
        return Transform();
    const Nested nested;
    return rigging()(layer, frame, m) ? Transform(m[0], m[1], m[2], m[3], m[4], m[5]) : Transform();
}

/// \a inverse undoes \a transform; false when nothing can.
bool undone(const Transform& t, Transform& inverse)
{
    const double d = t.m11 * t.m22 - t.m12 * t.m21;
    if (std::fabs(d) < 1e-12)
        return false;
    inverse = Transform(t.m22 / d, -t.m12 / d, -t.m21 / d, t.m11 / d, (t.m21 * t.ty - t.m22 * t.tx) / d,
        (t.m12 * t.tx - t.m11 * t.ty) / d);
    return true;
}

} // namespace

Copies evaluateOn(Engine& engine, const SymbolInstance& instance, const Transform& keyed, int frame, double frameRate,
    std::string* error)
{
    const auto* keyframe = dynamic_cast<const Frame*>(instance.parent);
    const auto* layer = keyframe ? dynamic_cast<const Layer*>(keyframe->parent) : nullptr;
    if (!keyframe || !layer)
        return Copies(1);
    const auto place = std::find(keyframe->elements.begin(), keyframe->elements.end(), &instance);
    const size_t index = static_cast<size_t>(place - keyframe->elements.begin());
    const std::string& symbol = instance.libraryItemName;
    Moment moment;
    moment.frame = frame;
    moment.frameRate = frameRate > 0.0 ? frameRate : 24.0;
    runOf(*layer, *keyframe, index, symbol, moment.start, moment.end);
    moment.keyed = keyedOf(keyed, instance.transformationPoint, instance.colorTransform);
    moment.keyedAt = [layer, index, &symbol, rate = moment.frameRate](int at, Keyed& out) {
        Transform ignored;
        return keyedOn(*layer, index, symbol, at, ignored, out, rate);
    };
    // The motion guide the layer is under: its line as it shows at this
    // frame.
    GuidePath path;
    const Layer* guide = layer->parentLayer;
    if (guide && guide->layerType == Layer::Type::Guide)
        path = guidePathAt(*guide, frame);
    if (!path.empty())
        moment.path = &path;

    // Keep recursion guards local to the active chain. Shared targets can
    // still be sampled multiple times at different frames.
    std::vector<const SymbolInstance*>& active = activeInstances();
    active.push_back(&instance);
    struct Scope { ~Scope() { activeInstances().pop_back(); } } scope;
    std::map<std::pair<std::string, int>, Keyed> samples;
    const auto* timeline = dynamic_cast<const Timeline*>(layer->parent);
    moment.other = [&engine, &active, timeline, frameRate, error, &samples](const std::string& name, int at, Keyed& out) {
        const auto lookup = std::make_pair(name, at);
        if (const auto cached = samples.find(lookup); cached != samples.end())
        {
            out = cached->second;
            return true;
        }
        if (!timeline || name.empty())
            return false;
        for (const Layer* each : timeline->layers)
        {
            const Frame* keyframe = each ? keyframeAt(*each, at) : nullptr;
            if (!keyframe)
                continue;
            for (size_t i = 0; i < keyframe->elements.size(); ++i)
            {
                const Element* element = keyframe->elements[i];
                if (!element || element->elementType() != Element::Type::SymbolInstance)
                    continue;
                const auto* target = static_cast<const SymbolInstance*>(element);
                if (target->name != name)
                    continue;
                Transform transform;
                if (!keyedOn(*each, i, target->libraryItemName, at, transform, out, frameRate))
                    return false;
                if (active.size() >= 16 || std::find(active.begin(), active.end(), target) != active.end())
                {
                    if (error)
                        *error = "Cycle or depth limit at " + name + " (using keyed transform)";
                    return true;
                }
                if (any(*target))
                {
                    const Copies moved = evaluateOn(engine, *target, transform, at, frameRate, error);
                    if (!moved.empty())
                        out = keyedOf(apply(transform, target->transformationPoint, moved.front()),
                            target->transformationPoint, target->colorTransform);
                }
                if (samples.size() < 1024)
                    samples.emplace(lookup, out);
                return true;
            }
        }
        if (error)
            *error = "Missing instance " + name;
        return false;
    };
    // Controls on another instance (a null): its control behaviors' values.
    moment.control = [&engine, timeline](const std::string& holder, const std::string& name, int at, std::string& kind,
                         std::string& value) {
        if (!timeline || holder.empty())
            return false;
        for (const Layer* each : timeline->layers)
        {
            const Frame* keyframe = each ? keyframeAt(*each, at) : nullptr;
            for (const Element* element : keyframe ? keyframe->elements : std::vector<Element*>())
            {
                if (!element || element->elementType() != Element::Type::SymbolInstance ||
                    static_cast<const SymbolInstance*>(element)->name != holder)
                    continue;
                for (const Applied& applied : links::resolve(*element, of(*static_cast<const SymbolInstance*>(element)), at))
                {
                    static const std::map<std::string, std::string> kinds = {{"slidercontrol", "slider"},
                        {"anglecontrol", "angle"}, {"pointcontrol", "point"}, {"colorcontrol", "color"},
                        {"checkboxcontrol", "checkbox"}};
                    const auto found = kinds.find(applied.type);
                    if (!applied.enabled || found == kinds.end())
                        continue;
                    // Settings not set are the behavior's own defaults.
                    const Applied defaults = engine.defaults(applied.type, 1);
                    const auto setting = [&](const char* param) {
                        return applied.valueAt(param, at, defaults.valueAt(param, at, ""));
                    };
                    if (setting("name") != name)
                        continue;
                    kind = found->second;
                    if (kind == "point")
                        value = setting("x") + "," + setting("y");
                    else if (kind == "color")
                        value = setting("color");
                    else if (kind == "checkbox")
                        value = setting("on");
                    else
                        value = setting(kind == "angle" ? "angle" : "value");
                    return true;
                }
                return false;
            }
        }
        return false;
    };
    // The master controllers, kept in the document.
    const Document* document = nullptr;
    for (const DOMElement* up = layer->parent; up && !document; up = up->parent)
        document = dynamic_cast<const Document*>(up);
    moment.controller = [document](const std::string& name, double& value) {
        if (!document)
            return false;
        for (const controllers::Controller& each : controllers::load(*document))
            if (each.name == name)
            {
                value = each.value;
                return true;
            }
        return false;
    };
    moment.loudness = [document](int at) { return document && hearing() ? hearing()(*document, at) : 0.0; };
    moment.spectrum = [document](int at, std::vector<double>& bands, std::vector<double>& wave) {
        return document && listening() && listening()(*document, at, bands, wave);
    };
    // The parents may have behaviors of their own, run in between: as deep
    // as a parent chain goes, but not round for ever.
    moment.parentAt = [layer](int at, double matrix[6]) {
        if (nesting >= kDeepestParents || !rigging())
            return false;
        const Nested nested;
        return rigging()(*layer, at, matrix);
    };
    moment.drawings = lengthOf(instance.symbol);
    moment.reach = [&instance](int drawing, double& left, double& right) {
        if (nesting >= kDeepestParents || !instance.symbol || !measuring())
            return false;
        const Nested nested;
        if (!measuring()(*instance.symbol, drawing, left, right))
            return false;
        left -= instance.transformationPoint.x;
        right -= instance.transformationPoint.x;
        return true;
    };
    // The lines on another layer, kept while this moment lasts: once for the
    // whole of a span that nothing on it moves through.
    std::map<std::string, const Layer*> surfaces;
    std::map<std::tuple<const Layer*, int, bool>, physics::Lines> drawn;
    moment.lines = [&](const std::string& name, int at) -> const physics::Lines* {
        const auto known = surfaces.find(name);
        const Layer* surface = known != surfaces.end() ? known->second : nullptr;
        if (known == surfaces.end())
        {
            for (const Layer* each : timeline ? timeline->layers : std::vector<Layer*>())
                if (each && !surface && each != layer && each->name == name && each->layerType != Layer::Type::Folder)
                    surface = each;
            surfaces[name] = surface;
            if (!surface && error)
                *error = "No layer named " + name + " to hit";
        }
        const Frame* span = surface ? keyframeAt(*surface, at) : nullptr;
        if (!span)
            return nullptr;
        // From its own layer's parents to this one's.
        Transform back;
        const Transform own = parentsOf(*layer, at);
        const Transform theirs = parentsOf(*surface, at);
        const auto same = [](const Transform& a, const Transform& b) {
            return a.m11 == b.m11 && a.m12 == b.m12 && a.m21 == b.m21 && a.m22 == b.m22 && a.tx == b.tx && a.ty == b.ty;
        };
        const bool placed = !same(own, theirs) && undone(own, back);
        const bool held = !placed && span->tweenType == TweenType::None && span->otherTweenType.empty() &&
            std::all_of(span->elements.begin(), span->elements.end(),
                [](const Element* element) { return !element || still(*element); });
        const auto key = std::make_tuple(surface, held ? span->index : at, held);
        auto found = drawn.find(key);
        if (found == drawn.end())
        {
            Transform to;
            if (placed)
                to = back.concatenate(theirs);
            physics::Lines lines;
            linesOf(engine, *surface, at, moment.frameRate, to, 0, lines);
            found = drawn.emplace(key, std::move(lines)).first;
        }
        return &found->second;
    };
    auto list = links::resolve(instance, of(instance), frame, error);
    // Before the triggers: a solo waiting for its label still leaves the
    // others out.
    applySolo(list);
    for (auto& item : list)
    {
        const auto label = item.valueAt("@trigger", frame, "");
        if (!timeline || label.empty())
            continue;
        int latest = -1;
        for (const auto* track : timeline->layers)
            if (track)
                for (const auto* key : track->frames)
                    if (key && key->name == label && key->index <= frame)
                        latest = std::max(latest, key->index);
        const double duration = item.number("@duration", 0);
        if (latest < 0 || (duration > 0 && frame - latest >= duration))
            item.enabled = false;
        else
            item.params["@start"] = std::to_string(latest);
    }
    return engine.evaluate(list, moment, error);
}

bool drivenValue(Engine& engine, const Layer& layer, int frame, const std::string& key, double frameRate, double& value)
{
    const Frame* keyframe = keyframeAt(layer, frame);
    if (!keyframe)
        return false;
    for (size_t i = 0; i < keyframe->elements.size(); ++i)
    {
        const Element* element = keyframe->elements[i];
        if (!element || element->elementType() != Element::Type::SymbolInstance ||
            !any(*static_cast<const SymbolInstance*>(element)))
            continue;
        const auto* instance = static_cast<const SymbolInstance*>(element);
        Transform transform;
        Keyed ignored;
        if (!keyedOn(layer, i, instance->libraryItemName, frame, transform, ignored))
            return false;
        const Copies copies = evaluateOn(engine, *instance, transform, frame, frameRate);
        if (copies.empty())
            return false;
        // Read off a copy left where the behaviors put it.
        std::unique_ptr<Element> shown(cloneElement(*instance, nullptr));
        auto* moved = static_cast<SymbolInstance*>(shown.get());
        moved->transform = apply(transform, instance->transformationPoint, copies.front());
        moved->colorTransform.alphaMultiplier *= copies.front().alpha;
        value = curves::get(*moved, key);
        return true;
    }
    return false;
}

int lengthOf(const Symbol* symbol)
{
    int length = 1;
    if (!symbol)
        return length;
    for (const Timeline* timeline : symbol->timelines)
        for (const Layer* layer : timeline ? timeline->layers : std::vector<Layer*>())
            for (const Frame* frame : layer ? layer->frames : std::vector<Frame*>())
                if (frame)
                    length = std::max(length, frame->index + std::max(frame->duration, 1));
    return length;
}

int bake(Engine& engine, Layer& layer, int first, int last, double frameRate, std::vector<std::string>* errors)
{
    // Everything is worked out first, from the frames as they are: a
    // behavior that looks back along the keyed motion must not see what
    // is baked.
    struct Job
    {
        int frame = 0;
        size_t index = 0;
        Transform keyed;
        Copies copies;
    };
    std::vector<Job> jobs;
    for (int f = first; f <= last; ++f)
    {
        const Frame* keyframe = keyframeAt(layer, f);
        if (!keyframe)
            continue;
        for (size_t i = 0; i < keyframe->elements.size(); ++i)
        {
            const Element* element = keyframe->elements[i];
            if (!element || element->elementType() != Element::Type::SymbolInstance)
                continue;
            const auto* instance = static_cast<const SymbolInstance*>(element);
            if (!any(*instance))
                continue;
            Job job;
            job.frame = f;
            job.index = i;
            Keyed ignored;
            if (!keyedOn(layer, i, instance->libraryItemName, f, job.keyed, ignored, frameRate))
                continue;
            std::string error;
            job.copies = evaluateOn(engine, *instance, job.keyed, f, frameRate, &error);
            if (!error.empty() && errors && std::find(errors->begin(), errors->end(), error) == errors->end())
                errors->push_back(error);
            jobs.push_back(job);
        }
    }
    if (jobs.empty())
        return 0;

    frames::convertToFrameByFrame(layer, first, last, frameRate);

    // Later places first, so the copies put in do not move the instances
    // still to bake on that frame.
    std::sort(jobs.begin(), jobs.end(), [](const Job& a, const Job& b) {
        return a.frame != b.frame ? a.frame < b.frame : a.index > b.index;
    });
    int baked = 0;
    for (const Job& job : jobs)
    {
        Frame* keyframe = nullptr;
        for (Frame* each : layer.frames)
            if (each && each->index == job.frame)
                keyframe = each;
        if (!keyframe || job.index >= keyframe->elements.size() || !keyframe->elements[job.index] ||
            keyframe->elements[job.index]->elementType() != Element::Type::SymbolInstance)
            continue;
        auto* instance = static_cast<SymbolInstance*>(keyframe->elements[job.index]);
        // No copies left (all slid off a path): it is not shown there.
        if (job.copies.empty())
        {
            keyframe->elements.erase(keyframe->elements.begin() + static_cast<std::ptrdiff_t>(job.index));
            delete instance;
            ++baked;
            continue;
        }
        instance->extraAttributes = withBehaviors(*instance, {});
        const Copies& copies = job.copies;
        // The copies start as the instance is, before it is placed.
        std::vector<SymbolInstance*> made;
        for (size_t c = 1; c < copies.size(); ++c)
            made.push_back(static_cast<SymbolInstance*>(cloneElement(*instance, keyframe)));
        const Point pivot = instance->transformationPoint;
        const double alpha = instance->colorTransform.alphaMultiplier;
        const LoopType loop = instance->loopType;
        const int firstFrame = instance->firstFrame;
        const int lastFrame = instance->lastFrame;
        const int length = lengthOf(instance->symbol);
        const auto place = [&](SymbolInstance& target, const Delta& delta) {
            target.transform = apply(job.keyed, pivot, delta);
            target.colorTransform.alphaMultiplier = alpha * delta.alpha;
            if (delta.tint > 0.0)
            {
                target.colorTransform.tintMultiplier = delta.tint;
                for (int c = 0; c < 3; ++c)
                    target.colorTransform.tintColor[c] = delta.tintColor[c];
            }
            // A graphic's loop, moved on.
            if (delta.frame > 0 && target.symbolType == SymbolType::Graphic)
                target.firstFrame = graphicFrame(loop, firstFrame, lastFrame, length, delta.frame);
            // Time remapped: held on its frame.
            if (delta.hold >= 0 && target.symbolType == SymbolType::Graphic)
            {
                target.firstFrame = std::min(delta.hold, std::max(1, length) - 1);
                target.loopType = LoopType::SingleFrame;
            }
        };
        place(*instance, copies.front());
        for (size_t c = 1; c < copies.size(); ++c)
        {
            place(*made[c - 1], copies[c]);
            keyframe->elements.insert(keyframe->elements.begin() + static_cast<std::ptrdiff_t>(job.index + c), made[c - 1]);
        }
        ++baked;
    }
    // A keyframe only where something changes.
    frames::mergeHeldFrames(layer, first, last);
    return baked;
}

namespace {

/// Which frames of \a tracks (several values on every frame) to key, and the
/// slope of each value either side of them, for a cubic between each pair of
/// keys to stay within \a tolerance.
struct FittedKey
{
    int frame = 0;
    /// A frame's change going in and coming out, for each track.
    std::vector<double> in, out;
};

std::vector<FittedKey> fitted(const std::vector<std::vector<double>>& tracks, double tolerance)
{
    const int last = static_cast<int>(tracks.front().size()) - 1;
    std::vector<FittedKey> keys(1);
    keys.front().in.assign(tracks.size(), 0.0);
    keys.front().out.assign(tracks.size(), 0.0);
    if (last <= 0)
        return keys;
    // The change at each end of a stretch, from the frames inside it alone:
    // a bounce at its end doesn't round it off.
    const auto slope = [](const std::vector<double>& v, int at, int way, int length) {
        if (length < 2)
            return (v[at + way] - v[at]) * way;
        return (-3.0 * v[at] + 4.0 * v[at + way] - v[at + 2 * way]) / 2.0 * way;
    };
    std::vector<std::pair<int, int>> pending{{0, last}};
    while (!pending.empty())
    {
        const auto [a, b] = pending.back();
        pending.pop_back();
        const int length = b - a;
        FittedKey end;
        end.frame = b;
        end.out.assign(tracks.size(), 0.0);
        std::vector<double> leaving;
        for (const std::vector<double>& v : tracks)
        {
            leaving.push_back(slope(v, a, 1, length));
            end.in.push_back(slope(v, b, -1, length));
        }
        double worst = tolerance;
        int cut = -1;
        for (int f = a + 1; f < b; ++f)
        {
            const double t = static_cast<double>(f - a) / length;
            const double t2 = t * t;
            const double t3 = t2 * t;
            double off = 0.0;
            for (size_t i = 0; i < tracks.size(); ++i)
            {
                const double value = (2 * t3 - 3 * t2 + 1) * tracks[i][a] + (t3 - 2 * t2 + t) * length * leaving[i] +
                    (3 * t2 - 2 * t3) * tracks[i][b] + (t3 - t2) * length * end.in[i];
                off = std::hypot(off, value - tracks[i][f]);
            }
            if (off > worst)
            {
                worst = off;
                cut = f;
            }
        }
        if (cut >= 0)
        {
            pending.emplace_back(cut, b);
            pending.emplace_back(a, cut);
            continue;
        }
        keys.back().out = leaving;
        keys.push_back(end);
    }
    return keys;
}

} // namespace

bool bakeToMotion(Engine& engine, Layer& layer, int frame, double frameRate, double tolerance, std::string& problem,
    const std::function<std::pair<double, double>(const Element&)>& pivotOf)
{
    Frame* span = const_cast<Frame*>(keyframeAt(layer, frame));
    auto* instance = span && span->elements.size() == 1 ? dynamic_cast<SymbolInstance*>(span->elements.front()) : nullptr;
    if (!instance || !any(*instance))
    {
        problem = "A motion path moves one instance alone on its keyframe. Put it on a layer of its own first.";
        return false;
    }
    const double rate = frameRate > 0.0 ? frameRate : 24.0;
    const int length = std::max(1, span->duration);
    const Frame* next = keyframeAt(layer, span->index + length);
    MotionObject before;
    const std::string* had = timeline::motionOf(*span);
    const bool colored = had && before.parse(*had) && before.animatesColor();
    // Everything it shows is worked out before any of it is changed.
    std::vector<Transform> shown;
    std::vector<double> alphas;
    for (int f = 0; f < length; ++f)
    {
        std::vector<Element*> now = frames::elementsAt(*span, next, f, rate, nullptr);
        const Transform keyed = now.empty() ? instance->transform : now.front()->transform;
        double alpha = instance->colorTransform.alphaMultiplier;
        if (colored)
            alpha = before.colorAt(f, rate, instance->colorTransform).alphaMultiplier;
        else if (auto* copy = now.empty() ? nullptr : dynamic_cast<SymbolInstance*>(now.front()))
            alpha = copy->colorTransform.alphaMultiplier;
        for (Element* each : now)
            delete each;
        std::string error;
        const Copies copies = evaluateOn(engine, *instance, keyed, span->index + f, rate, &error);
        if (!error.empty())
        {
            problem = error;
            return false;
        }
        if (copies.size() != 1)
        {
            problem = "Its behaviors make copies of it, and a motion path moves only one. Use Bake to Keyframes instead.";
            return false;
        }
        shown.push_back(apply(keyed, instance->transformationPoint, copies.front()));
        alphas.push_back(alpha * copies.front().alpha);
    }

    instance->extraAttributes = withBehaviors(*instance, {});
    timeline::removeMotion(*span);
    span->tweenType = TweenType::None;
    instance->transform = shown.front();
    instance->colorTransform.alphaMultiplier = alphas.front();
    if (length < 2 || !timeline::createMotionTween(layer, span->index, rate, pivotOf))
        return true;
    std::string* xml = timeline::motionOf(*span);
    MotionObject motion;
    if (!xml || !motion.parse(*xml))
        return true;
    const MotionState start = motion.at(0.0, rate);
    std::vector<std::vector<double>> tracks(8);
    MotionState state = start;
    for (int f = 0; f < length; ++f)
    {
        state = motion::solve(instance->transform, instance->transformationPoint, start, shown[f], state);
        const double values[8] = {state.x, state.y, state.rotation, state.skewX, state.skewY, state.scaleX, state.scaleY,
            alphas[f] * 100.0};
        for (int i = 0; i < 8; ++i)
            tracks[i].push_back(values[i]);
    }
    const double unit = motion.duration() / std::max(1.0, motion.frames(rate));
    const auto key = [&](const std::vector<const char*>& ids, const std::vector<std::vector<double>>& values) {
        const bool moves = std::any_of(values.begin(), values.end(), [](const std::vector<double>& v) {
            return std::any_of(v.begin(), v.end(), [&v](double each) { return std::fabs(each - v.front()) > 1e-4; });
        });
        // One that stays put keeps the key the tween starts with; alpha has
        // none until it changes.
        if (!moves)
            return;
        const std::vector<FittedKey> places = fitted(values, tolerance);
        for (size_t i = 0; i < ids.size(); ++i)
        {
            std::vector<motion::PropertyKey> keys;
            for (size_t k = 0; k < places.size(); ++k)
            {
                const FittedKey& place = places[k];
                auto made = motion::PropertyKey::at(place.frame * unit, values[i][place.frame]);
                if (k > 0)
                {
                    const double third = (place.frame - places[k - 1].frame) / 3.0;
                    made.previousTime = -third * unit;
                    made.previousValue = made.value - place.in[i] * third;
                }
                if (k + 1 < places.size())
                {
                    const double third = (places[k + 1].frame - place.frame) / 3.0;
                    made.nextTime = third * unit;
                    made.nextValue = made.value + place.out[i] * third;
                }
                keys.push_back(made);
            }
            motion::setKeysOf(*xml, ids[i], keys);
        }
    };
    // Across and down share their keys, as points of the path.
    key({"Motion_X", "Motion_Y"}, {tracks[0], tracks[1]});
    const char* const others[] = {"Rotation_Z", "Skew_X", "Skew_Y", "Scale_X", "Scale_Y", "Alpha_Amount"};
    for (int i = 0; i < 6; ++i)
        key({others[i]}, {tracks[i + 2]});
    return true;
}

std::vector<std::pair<int, int>> runsWithBehaviors(const Layer& layer)
{
    std::vector<std::pair<int, int>> runs;
    for (const Frame* keyframe : layer.frames)
    {
        if (!keyframe)
            continue;
        for (size_t i = 0; i < keyframe->elements.size(); ++i)
        {
            const Element* element = keyframe->elements[i];
            if (!element || element->elementType() != Element::Type::SymbolInstance ||
                !any(*static_cast<const SymbolInstance*>(element)))
                continue;
            int start = 0;
            int end = 0;
            runOf(layer, *keyframe, i, static_cast<const SymbolInstance*>(element)->libraryItemName, start, end);
            runs.emplace_back(start, end);
        }
    }
    std::sort(runs.begin(), runs.end());
    std::vector<std::pair<int, int>> joined;
    for (const auto& run : runs)
    {
        if (!joined.empty() && run.first <= joined.back().second + 1)
            joined.back().second = std::max(joined.back().second, run.second);
        else
            joined.push_back(run);
    }
    return joined;
}

int bakeAll(Engine& engine, Layer& layer, double frameRate, std::vector<std::string>* errors)
{
    int baked = 0;
    for (const auto& [first, last] : runsWithBehaviors(layer))
        baked += bake(engine, layer, first, last, frameRate, errors);
    return baked;
}

} // namespace fla::behaviors
