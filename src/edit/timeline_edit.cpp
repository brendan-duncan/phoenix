#include "timeline_edit.h"
#include "../data/document.h"
#include "motion_object.h"
#include "scene3d.h"

#include "element_clone.h"
#include "frame_bake.h"
#include "shape_tween.h"

#include "../data/action_script.h"
#include "../data/element.h"
#include "../data/frame.h"
#include "../data/layer.h"
#include "../data/morph_shape.h"

#include <algorithm>
#include <cmath>

namespace fla {

namespace timeline {

namespace {

void sortFrames(Layer& layer)
{
    std::stable_sort(layer.frames.begin(), layer.frames.end(),
        [](const Frame* a, const Frame* b) { return a->index < b->index; });
}

void updateExtent(Layer& layer)
{
    layer.firstFrame = layer.frames.empty() ? 0 : layer.frames.front()->index;
    layer.lastFrame = layerEnd(layer);
}

/// The keyframe after \a frame, or null.
Frame* nextOf(Layer& layer, const Frame* frame)
{
    auto at = std::find(layer.frames.begin(), layer.frames.end(), frame);
    if (at == layer.frames.end() || at + 1 == layer.frames.end())
        return nullptr;
    return *(at + 1);
}

Frame* previousOf(Layer& layer, const Frame* frame)
{
    auto at = std::find(layer.frames.begin(), layer.frames.end(), frame);
    if (at == layer.frames.end() || at == layer.frames.begin())
        return nullptr;
    return *(at - 1);
}

Frame* lastOf(Layer& layer)
{
    return layer.frames.empty() ? nullptr : layer.frames.back();
}

} // namespace

int layerEnd(const Layer& layer)
{
    int end = 0;
    for (const Frame* frame : layer.frames)
    {
        if (frame)
            end = std::max(end, frame->index + std::max(frame->duration, 1));
    }
    return end;
}

Frame* spanAt(Layer& layer, int index)
{
    for (Frame* frame : layer.frames)
    {
        if (frame && frame->index <= index && index < frame->index + std::max(frame->duration, 1))
            return frame;
    }
    return nullptr;
}

Frame* cloneFrame(const Frame& frame, Layer* parent)
{
    Frame* copy = new Frame(parent);
    copy->index = frame.index;
    copy->duration = frame.duration;
    copy->keyMode = frame.keyMode;
    copy->name = frame.name;
    copy->labelType = frame.labelType;
    copy->tweenType = frame.tweenType;
    copy->otherTweenType = frame.otherTweenType;
    copy->motionTWeenSnap = frame.motionTWeenSnap;
    copy->motionTweenSync = frame.motionTweenSync;
    copy->acceleration = frame.acceleration;
    copy->hasCustomEase = frame.hasCustomEase;
    copy->customEase = frame.customEase;
    copy->customEaseName = frame.customEaseName;
    copy->hasEase = frame.hasEase;
    copy->easeMethod = frame.easeMethod;
    copy->otherEases = frame.otherEases;
    copy->presentAttributes = frame.presentAttributes;
    copy->motionTweenRotate = frame.motionTweenRotate;
    copy->motionTweenRotateTimes = frame.motionTweenRotateTimes;
    copy->extraAttributes = frame.extraAttributes;
    copy->extraChildren = frame.extraChildren;
    if (frame.actionScript)
    {
        copy->actionScript = new ActionScript(copy);
        copy->actionScript->code = frame.actionScript->code;
    }
    if (frame.morphShape)
    {
        MorphShape* morph = new MorphShape(copy);
        for (const MorphSegment* segment : frame.morphShape->segments)
        {
            MorphSegment* segmentCopy = new MorphSegment(morph);
            segmentCopy->startPointA = segment->startPointA;
            segmentCopy->startPointB = segment->startPointB;
            segmentCopy->strokeIndex1 = segment->strokeIndex1;
            segmentCopy->strokeIndex2 = segment->strokeIndex2;
            segmentCopy->fillIndex1 = segment->fillIndex1;
            segmentCopy->fillIndex2 = segment->fillIndex2;
            segmentCopy->extraAttributes = segment->extraAttributes;
            segmentCopy->presentAttributes = segment->presentAttributes;
            for (const MorphCurves* curve : segment->curves)
            {
                MorphCurves* curveCopy = new MorphCurves(segmentCopy);
                curveCopy->controlPointA = curve->controlPointA;
                curveCopy->anchorPointA = curve->anchorPointA;
                curveCopy->controlPointB = curve->controlPointB;
                curveCopy->anchorPointB = curve->anchorPointB;
                curveCopy->isLine = curve->isLine;
                curveCopy->extraAttributes = curve->extraAttributes;
                curveCopy->presentAttributes = curve->presentAttributes;
                segmentCopy->curves.push_back(curveCopy);
            }
            morph->segments.push_back(segmentCopy);
        }
        morph->hintsXml = frame.morphShape->hintsXml;
        copy->morphShape = morph;
    }
    for (const Element* element : frame.elements)
    {
        if (element)
            copy->elements.push_back(cloneElement(*element, copy));
    }
    return copy;
}

std::vector<Frame*> copyFrames(const Layer& layer, int first, int last)
{
    std::vector<Frame*> copies;
    if (last < first)
        return copies;
    for (const Frame* frame : layer.frames)
    {
        if (!frame)
            continue;
        const int start = std::max(frame->index, first);
        const int end = std::min(frame->index + std::max(frame->duration, 1), last + 1);
        if (start >= end)
            continue;
        Frame* copy = cloneFrame(*frame, nullptr);
        copy->index = start - first;
        copy->duration = end - start;
        copies.push_back(copy);
    }
    // Where the layer ends inside the range, a blank span fills the rest.
    const int covered = copies.empty() ? 0 : copies.back()->index + copies.back()->duration;
    if (covered < last - first + 1)
    {
        Frame* blank = new Frame(nullptr);
        blank->index = covered;
        blank->duration = last - first + 1 - covered;
        blank->keyMode = "9728";
        copies.push_back(blank);
    }
    return copies;
}

void pasteFrames(Layer& layer, int at, const std::vector<const Frame*>& copied, std::vector<Frame*>& removed)
{
    if (copied.empty() || at < 0)
        return;
    int length = 0;
    for (const Frame* frame : copied)
        length = std::max(length, frame->index + std::max(frame->duration, 1));
    const int end = at + length;

    // Make room: a span running into the range stops at its start, one
    // running past its end carries on from there as a span of its own.
    std::vector<Frame*> kept;
    std::vector<Frame*> tails;
    for (Frame* frame : layer.frames)
    {
        if (!frame)
            continue;
        const int start = frame->index;
        const int stop = start + std::max(frame->duration, 1);
        if (stop <= at || start >= end)
        {
            kept.push_back(frame);
            continue;
        }
        if (stop > end)
        {
            // The part after the paste: the frame itself when nothing of it
            // comes before, else a copy.
            Frame* tail = start < at ? cloneFrame(*frame, &layer) : frame;
            tail->index = end;
            tail->duration = stop - end;
            tails.push_back(tail);
            if (tail == frame)
                continue;
        }
        if (start < at)
        {
            frame->duration = at - start;
            kept.push_back(frame);
        }
        else
        {
            removed.push_back(frame);
        }
    }

    // A gap before the paste, past the end of the layer, is filled by the
    // last span reaching out to it.
    std::sort(kept.begin(), kept.end(), [](const Frame* a, const Frame* b) { return a->index < b->index; });
    if (!kept.empty())
    {
        Frame* last = kept.back();
        const int lastEnd = last->index + std::max(last->duration, 1);
        if (lastEnd < at && last->index < at)
            last->duration = at - last->index;
    }
    else if (at > 0)
    {
        Frame* lead = new Frame(&layer);
        lead->index = 0;
        lead->duration = at;
        lead->keyMode = "9728";
        kept.push_back(lead);
    }

    for (const Frame* source : copied)
    {
        Frame* copy = cloneFrame(*source, &layer);
        copy->index = at + source->index;
        kept.push_back(copy);
    }
    for (Frame* tail : tails)
        kept.push_back(tail);
    layer.frames = kept;
    sortFrames(layer);
    updateExtent(layer);
}

bool moveFrames(const std::vector<Layer*>& sources, const std::vector<Layer*>& targets, int first, int last,
    int to, bool copy, std::vector<Frame*>& removed)
{
    if (sources.empty() || sources.size() != targets.size() || last < first || to < 0)
        return false;
    if (!copy && to == first && sources == targets)
        return false;
    for (size_t i = 0; i < sources.size(); ++i)
    {
        if (!sources[i] || !targets[i])
            return false;
    }

    // Everything is copied before anything changes, so a block moved onto
    // part of itself carries what it held.
    std::vector<std::vector<Frame*>> blocks;
    for (Layer* source : sources)
        blocks.push_back(copyFrames(*source, first, last));

    if (!copy)
    {
        // What is left behind is blank, for as long as the block was, but
        // no further than the layer reached.
        for (Layer* source : sources)
        {
            const int end = std::min(last + 1, layerEnd(*source));
            if (first >= end)
                continue;
            Frame blank(nullptr);
            blank.index = 0;
            blank.duration = end - first;
            blank.keyMode = "9728";
            pasteFrames(*source, first, {&blank}, removed);
        }
    }

    for (size_t i = 0; i < targets.size(); ++i)
    {
        std::vector<const Frame*> block(blocks[i].begin(), blocks[i].end());
        pasteFrames(*targets[i], to, block, removed);
        for (Frame* frame : blocks[i])
            delete frame;
    }
    return true;
}

void insertFrames(Layer& layer, int index, int count)
{
    if (count <= 0 || index < 0)
        return;
    if (layer.frames.empty())
    {
        Frame* frame = new Frame(&layer);
        frame->index = 0;
        frame->duration = index + 1;
        frame->keyMode = "9728";
        layer.frames.push_back(frame);
        updateExtent(layer);
        return;
    }

    Frame* span = spanAt(layer, index);
    if (!span)
    {
        // Past the end: the last span reaches out to the index.
        Frame* last = lastOf(layer);
        last->duration = index + 1 - last->index;
        updateExtent(layer);
        return;
    }
    span->duration += count;
    for (Frame* frame : layer.frames)
    {
        if (frame != span && frame->index > span->index)
            frame->index += count;
    }
    updateExtent(layer);
}

std::string* motionOf(Frame& frame)
{
    if (frame.otherTweenType != "motion object")
        return nullptr;
    for (std::string& child : frame.extraChildren)
    {
        if (child.compare(0, 16, "<motionObjectXML") == 0)
            return &child;
    }
    return nullptr;
}

double motionTimeAt(const Frame& span, const std::string& xml, int framesIn)
{
    MotionObject motion;
    if (!motion.parse(xml) || span.duration <= 0)
        return 0.0;
    return motion.duration() * framesIn / span.duration;
}

void removeMotion(Frame& frame)
{
    frame.otherTweenType.clear();
    frame.extraChildren.erase(std::remove_if(frame.extraChildren.begin(), frame.extraChildren.end(),
        [](const std::string& child) { return child.compare(0, 16, "<motionObjectXML") == 0; }),
        frame.extraChildren.end());
    frame.extraAttributes.erase(std::remove_if(frame.extraAttributes.begin(), frame.extraAttributes.end(),
        [](const std::pair<std::string, std::string>& attribute) {
            return attribute.first == "isMotionObject" || attribute.first == "visibleAnimationKeyframes";
        }),
        frame.extraAttributes.end());
}

void fitMotionSpans(Layer& layer)
{
    const Document* document = layer.findAncestorOfType<Document>();
    const double fps = document && document->frameRate > 0.0 ? document->frameRate : 24.0;
    for (Frame* frame : layer.frames)
    {
        std::string* xml = frame ? motionOf(*frame) : nullptr;
        if (!xml)
            continue;
        MotionObject motion;
        if (!motion.parse(*xml))
            continue;
        const double frames = motion.frames(fps);
        if (frames > 0.0 && std::fabs(frames - frame->duration) > 0.5)
            motion::rescale(*xml, frame->duration / frames);
    }
}

void clearFrames(Layer& layer, int first, int last, std::vector<Frame*>& removed)
{
    if (first < 0 || last < first || first >= layerEnd(layer))
        return;
    const auto keyframeAt = [&layer](int index) -> Frame* {
        for (Frame* frame : layer.frames)
            if (frame && frame->index == index)
                return frame;
        return nullptr;
    };
    // What follows keeps its content in a keyframe of its own.
    if (last + 1 < layerEnd(layer) && !keyframeAt(last + 1))
        insertKeyframe(layer, last + 1, false);
    for (int index = last; index > first; --index)
        if (keyframeAt(index))
            clearKeyframe(layer, index, removed);
    if (Frame* existing = keyframeAt(first))
    {
        // A keyframe there is replaced by a blank one of its length.
        Frame* blank = new Frame(&layer);
        blank->index = existing->index;
        blank->duration = existing->duration;
        blank->keyMode = existing->keyMode.empty() ? std::string("9728") : existing->keyMode;
        std::replace(layer.frames.begin(), layer.frames.end(), existing, blank);
        removed.push_back(existing);
    }
    else
    {
        insertKeyframe(layer, first, true);
    }
    updateExtent(layer);
}

void scaleSpans(Layer& layer, double factor)
{
    if (factor <= 0.0 || layer.frames.empty())
        return;
    sortFrames(layer);
    const Frame* last = layer.frames.back();
    const int end = std::max(1, static_cast<int>(std::lround((last->index + last->duration) * factor)));
    int previous = -1;
    std::vector<int> starts;
    for (const Frame* frame : layer.frames)
    {
        // In order, and never on top of the keyframe before.
        const int at = std::max(previous + 1, static_cast<int>(std::lround(frame->index * factor)));
        starts.push_back(at);
        previous = at;
    }
    for (size_t i = 0; i < layer.frames.size(); ++i)
    {
        Frame* frame = layer.frames[i];
        frame->index = starts[i];
        const int next = i + 1 < starts.size() ? starts[i + 1] : std::max(end, starts[i] + 1);
        frame->duration = std::max(1, next - starts[i]);
    }
    updateExtent(layer);
    fitMotionSpans(layer);
}

Frame* insertKeyframe(Layer& layer, int index, bool blank)
{
    if (index < 0)
        return nullptr;
    for (Frame* frame : layer.frames)
    {
        if (frame && frame->index == index)
            return frame;
    }

    // A 3D scene's camera is where it was, tweened or not.
    const bool filmed = scene3d::isScene(layer);
    const scene3d::Shot shot = filmed ? scene3d::shotToKey(layer, index) : scene3d::Shot();
    const bool styled = filmed && std::any_of(layer.frames.begin(), layer.frames.end(), [](const Frame* each) { return each && scene3d::strokesKeyed(*each); });
    const scene3d::StrokeLook strokes = styled ? scene3d::strokeLookAt(layer, index) : scene3d::StrokeLook();

    Frame* span = spanAt(layer, index);
    const bool inside = span != nullptr;
    if (span)
    {
        if (std::string* motionXml = motionOf(*span))
        {
            const double time = motionTimeAt(*span, *motionXml, index - span->index);
            if (!blank)
            {
                // In a motion tween span a keyframe is one for every property,
                // which leaves the motion as it was; the span stays whole.
                motion::addKeys(*motionXml, time);
                return span;
            }
            // A blank keyframe ends the tween there: the motion up to it stays.
            motion::truncate(*motionXml, time);
        }
    }
    if (!span && !layer.frames.empty())
    {
        Frame* last = lastOf(layer);
        last->duration = index - last->index;
        span = last;
    }

    Frame* frame = new Frame(&layer);
    frame->index = index;
    frame->keyMode = span ? span->keyMode : std::string("9728");
    if (frame->keyMode.empty())
        frame->keyMode = "9728";
    if (span)
    {
        const int spanEnd = span->index + std::max(span->duration, 1);
        frame->duration = std::max(1, spanEnd - index);
        // The parent belongs to the entire exposure, unlike a label or script.
        for (const auto& attribute : span->extraAttributes)
            if (attribute.first == "parentLayerIndex")
                frame->extraAttributes.push_back(attribute);
        if (!blank && inside && span->tweenType != TweenType::None)
        {
            // A keyframe in a classic or shape tween takes the pose the tween
            // shows there, and the tween goes on from it with the same
            // settings, so both halves play as the whole did.
            const Frame* next = nullptr;
            for (const Frame* other : layer.frames)
            {
                if (other && other->index == spanEnd)
                    next = other;
            }
            for (Element* element : frames::elementsAt(*span, next, index - span->index, 0.0, frame))
                frame->elements.push_back(element);
            frame->tweenType = span->tweenType;
            frame->motionTWeenSnap = span->motionTWeenSnap;
            frame->motionTweenSync = span->motionTweenSync;
            frame->acceleration = span->acceleration;
            frame->hasCustomEase = span->hasCustomEase;
            frame->customEase = span->customEase;
            frame->customEaseName = span->customEaseName;
            frame->hasEase = span->hasEase;
            frame->easeMethod = span->easeMethod;
            frame->otherEases = span->otherEases;
            frame->motionTweenRotate = span->motionTweenRotate;
            frame->motionTweenRotateTimes = span->motionTweenRotateTimes;
        }
        else if (!blank)
        {
            for (const Element* element : span->elements)
            {
                if (element)
                    frame->elements.push_back(cloneElement(*element, frame));
            }
        }
        span->duration = index - span->index;
    }
    else
    {
        // An empty layer: a blank span leads up to the new keyframe.
        frame->duration = 1;
        if (index > 0)
        {
            Frame* lead = new Frame(&layer);
            lead->index = 0;
            lead->duration = index;
            lead->keyMode = "9728";
            layer.frames.push_back(lead);
        }
    }
    if (filmed)
    {
        scene3d::setShot(frame->extraAttributes, shot);
        scene3d::goOnAs(layer, *frame);
        if (styled)
            scene3d::setStrokeLook(frame->extraAttributes, strokes);
    }
    layer.frames.push_back(frame);
    sortFrames(layer);
    updateExtent(layer);
    return frame;
}

void removeFrames(Layer& layer, int first, int count, std::vector<Frame*>& removed)
{
    if (count <= 0 || first < 0)
        return;
    const int last = first + count; // one past
    std::vector<Frame*> kept;
    for (Frame* frame : layer.frames)
    {
        if (!frame)
            continue;
        const int start = frame->index;
        const int end = start + std::max(frame->duration, 1);
        const int overlap = std::max(0, std::min(end, last) - std::max(start, first));
        const int remaining = (end - start) - overlap;
        if (remaining <= 0)
        {
            removed.push_back(frame);
            continue;
        }
        frame->duration = remaining;
        if (start >= last)
            frame->index = start - count;
        else if (start >= first)
            frame->index = first;
        kept.push_back(frame);
    }
    layer.frames = kept;
    sortFrames(layer);

    // Two spans that now start at the same frame: the earlier keeps it.
    for (size_t i = 1; i < layer.frames.size(); ++i)
    {
        Frame* previous = layer.frames[i - 1];
        Frame* frame = layer.frames[i];
        if (frame->index < previous->index + previous->duration)
        {
            const int shift = previous->index + previous->duration - frame->index;
            frame->index += shift;
            frame->duration -= shift;
            if (frame->duration <= 0)
            {
                removed.push_back(frame);
                layer.frames.erase(layer.frames.begin() + static_cast<long>(i));
                --i;
            }
        }
    }
    updateExtent(layer);
}

bool clearKeyframe(Layer& layer, int index, std::vector<Frame*>& removed)
{
    Frame* frame = nullptr;
    for (Frame* candidate : layer.frames)
    {
        if (candidate && candidate->index == index)
            frame = candidate;
    }
    if (!frame)
        return false;
    Frame* previous = previousOf(layer, frame);
    if (!previous)
        return false;
    previous->duration += std::max(frame->duration, 1);
    layer.frames.erase(std::find(layer.frames.begin(), layer.frames.end(), frame));
    removed.push_back(frame);
    updateExtent(layer);
    return true;
}

bool moveKeyframe(Layer& layer, int from, int to)
{
    if (from == to || to < 0)
        return false;
    Frame* frame = nullptr;
    for (Frame* candidate : layer.frames)
    {
        if (candidate && candidate->index == from)
            frame = candidate;
    }
    if (!frame)
        return false;

    Frame* previous = previousOf(layer, frame);
    Frame* next = nextOf(layer, frame);
    const int low = previous ? previous->index + 1 : 0;
    const int high = next ? next->index - 1 : to;
    to = std::max(low, std::min(high, to));
    if (to == from)
        return false;

    const int end = frame->index + std::max(frame->duration, 1);
    if (previous)
    {
        previous->duration = to - previous->index;
    }
    else if (to > 0)
    {
        // The first keyframe moved right leaves blank frames behind it.
        Frame* lead = new Frame(&layer);
        lead->index = 0;
        lead->duration = to;
        lead->keyMode = frame->keyMode.empty() ? std::string("9728") : frame->keyMode;
        layer.frames.push_back(lead);
    }
    frame->index = to;
    // Up to the next keyframe it reaches as before; the last keeps its length.
    frame->duration = next ? next->index - to : std::max(1, end - from);
    sortFrames(layer);
    updateExtent(layer);
    return true;
}

bool setTween(Layer& layer, int index, bool classic)
{
    Frame* span = spanAt(layer, index);
    if (!span)
        return false;
    if (!classic && motionOf(*span))
    {
        // Remove Tween on a motion tween: the span holds its object where
        // the motion starts, which is how the frame stores it.
        removeMotion(*span);
        return true;
    }
    if (classic)
    {
        if (!nextOf(layer, span) || span->tweenType == TweenType::Motion)
            return false;
        span->tweenType = TweenType::Motion;
        return true;
    }
    if (span->tweenType == TweenType::None)
        return false;
    span->tweenType = TweenType::None;
    return true;
}

namespace {

/// The one object a motion tween on \a span would move: a symbol instance
/// or a text block alone on it.
const Element* motionTarget(const Frame& span)
{
    if (span.elements.size() != 1 || !span.elements.front())
        return nullptr;
    const Element* element = span.elements.front();
    return element->elementType() == Element::Type::SymbolInstance ||
                   element->elementType() == Element::Type::StaticText
        ? element : nullptr;
}

/// Makes \a span an object motion tween moving by \a xml, as FLA files mark one.
void markMotion(Frame& span, const std::string& xml)
{
    removeMotion(span);
    span.tweenType = TweenType::None;
    span.otherTweenType = "motion object";
    span.motionTweenRotate = "none";
    span.keyMode = "8195";
    span.extraAttributes.push_back({"isMotionObject", "true"});
    span.extraAttributes.push_back({"visibleAnimationKeyframes", "4194303"});
    span.extraChildren.push_back(xml);
}

} // namespace

bool createMotionTween(Layer& layer, int index, double frameRate,
    const std::function<std::pair<double, double>(const Element&)>& pivotOf)
{
    Frame* span = spanAt(layer, index);
    const Element* element = span ? motionTarget(*span) : nullptr;
    if (!element || motionOf(*span))
        return false;
    const double fps = frameRate > 0.0 ? frameRate : 24.0;
    if (span->duration <= 1 && !nextOf(layer, span))
        insertFrames(layer, span->index, std::max(1, static_cast<int>(std::lround(fps))) - 1);

    const std::pair<double, double> pivot = pivotOf ? pivotOf(*element) : std::make_pair(0.5, 0.5);
    markMotion(*span,
        motion::create(motion::stateOf(element->transform), span->duration, fps, pivot.first, pivot.second));
    return true;
}

bool pasteMotion(Layer& layer, int index, const std::string& xml, double frameRate)
{
    Frame* span = spanAt(layer, index);
    const Element* element = span ? motionTarget(*span) : nullptr;
    MotionObject copied;
    std::string motion = motion::wrapped(xml);
    if (!element || motion.empty() || !copied.parse(motion))
        return false;
    const double fps = frameRate > 0.0 ? frameRate : 24.0;
    // The span at the layer's end grows to the motion's length; otherwise
    // the motion is fitted to the span.
    const int frames = std::max(1, static_cast<int>(std::lround(copied.frames(fps))));
    if (!nextOf(layer, span) && frames > span->duration)
        insertFrames(layer, span->index + span->duration - 1, frames - span->duration);
    // Turned and scaled from where the object is, not where the one it was
    // copied from was.
    motion::rebase(motion, copied.at(0.0, fps), motion::stateOf(element->transform));
    markMotion(*span, motion);
    fitMotionSpans(layer);
    return true;
}

bool setShapeTween(Layer& layer, int index)
{
    Frame* span = spanAt(layer, index);
    const Frame* next = span ? nextOf(layer, span) : nullptr;
    const Shape* from = nullptr;
    const Shape* to = nullptr;
    if (!next || span->tweenType == TweenType::Shape || !tweenShapes(*span, *next, from, to))
        return false;
    span->tweenType = TweenType::Shape;
    return true;
}

} // namespace timeline

// ---------------------------------------------------------------------------

EditFramesCommand::EditFramesCommand(std::vector<Layer*> layers, const std::string& name,
    std::function<void(std::vector<Frame*>& removed)> edit)
    : _layers(std::move(layers))
    , _name(name)
    , _edit(std::move(edit))
{
}

EditFramesCommand::~EditFramesCommand()
{
    // While done the layers hold the created frames and the command the
    // removed ones; while undone the other way round.
    const std::set<Frame*>& owned = _done ? _removed : _created;
    for (Frame* frame : owned)
        delete frame;
}

EditFramesCommand::LayerState EditFramesCommand::capture(const Layer& layer)
{
    LayerState state;
    for (Frame* frame : layer.frames)
    {
        if (frame)
            state.frames.push_back({frame, frame->index, frame->duration, static_cast<int>(frame->tweenType),
                frame->otherTweenType, frame->extraChildren, frame->extraAttributes, frame->keyMode,
                frame->motionTweenRotate});
    }
    state.firstFrame = layer.firstFrame;
    state.lastFrame = layer.lastFrame;
    return state;
}

void EditFramesCommand::restore(Layer& layer, const LayerState& state)
{
    layer.frames.clear();
    for (const FrameState& entry : state.frames)
    {
        entry.frame->index = entry.index;
        entry.frame->duration = entry.duration;
        entry.frame->tweenType = static_cast<TweenType>(entry.tweenType);
        entry.frame->otherTweenType = entry.otherTweenType;
        entry.frame->extraChildren = entry.extraChildren;
        entry.frame->extraAttributes = entry.extraAttributes;
        entry.frame->keyMode = entry.keyMode;
        entry.frame->motionTweenRotate = entry.motionTweenRotate;
        layer.frames.push_back(entry.frame);
    }
    layer.firstFrame = state.firstFrame;
    layer.lastFrame = state.lastFrame;
}

void EditFramesCommand::redo()
{
    if (!_ran)
    {
        for (Layer* layer : _layers)
            _before.push_back(capture(*layer));
        std::vector<Frame*> removed;
        _edit(removed);
        // A motion tween span made longer or shorter takes its keyframes
        // with it, in proportion.
        for (Layer* layer : _layers)
            timeline::fitMotionSpans(*layer);
        for (Layer* layer : _layers)
            _after.push_back(capture(*layer));
        _ran = true;

        std::set<Frame*> beforeSet;
        std::set<Frame*> afterSet;
        for (const LayerState& state : _before)
            for (const FrameState& entry : state.frames)
                beforeSet.insert(entry.frame);
        for (const LayerState& state : _after)
            for (const FrameState& entry : state.frames)
                afterSet.insert(entry.frame);
        for (Frame* frame : afterSet)
            if (!beforeSet.count(frame))
                _created.insert(frame);
        for (Frame* frame : beforeSet)
            if (!afterSet.count(frame))
                _removed.insert(frame);
        // Anything the edit both made and dropped is the command's alone.
        for (Frame* frame : removed)
            if (!beforeSet.count(frame) && !afterSet.count(frame))
                delete frame;

        for (size_t i = 0; i < _before.size() && !_changed; ++i)
        {
            const LayerState& a = _before[i];
            const LayerState& b = _after[i];
            if (a.frames.size() != b.frames.size())
            {
                _changed = true;
                break;
            }
            for (size_t k = 0; k < a.frames.size(); ++k)
            {
                if (a.frames[k].frame != b.frames[k].frame || a.frames[k].index != b.frames[k].index ||
                    a.frames[k].duration != b.frames[k].duration || a.frames[k].tweenType != b.frames[k].tweenType ||
                    a.frames[k].otherTweenType != b.frames[k].otherTweenType ||
                    a.frames[k].extraChildren != b.frames[k].extraChildren)
                {
                    _changed = true;
                    break;
                }
            }
        }
    }
    else
    {
        for (size_t i = 0; i < _layers.size(); ++i)
            restore(*_layers[i], _after[i]);
    }
    _done = true;
}

size_t EditFramesCommand::memoryUse() const
{
    size_t total = 0;
    for (const std::vector<LayerState>* states : {&_before, &_after})
        for (const LayerState& state : *states)
            for (const FrameState& frame : state.frames)
            {
                total += sizeof(FrameState);
                for (const std::string& child : frame.extraChildren)
                    total += child.size();
                for (const auto& attribute : frame.extraAttributes)
                    total += attribute.first.size() + attribute.second.size();
            }
    return total;
}

void EditFramesCommand::undo()
{
    for (size_t i = 0; i < _layers.size() && i < _before.size(); ++i)
        restore(*_layers[i], _before[i]);
    _done = false;
}

} // namespace fla
