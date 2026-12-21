#include "frame_commands.h"

#include "element_clone.h"
#include "property_command.h"
#include "command_stack.h"
#include "../data/symbol_instance.h"

#include "../data/element.h"
#include "../data/frame.h"
#include "../data/layer.h"

#include <algorithm>

namespace fla {

int drawingMark(const Frame& frame)
{
    for (const auto& [name, value] : frame.extraAttributes)
        if (name == "phoenixDrawingMark")
            for (int i = 0; i < static_cast<int>(std::size(drawingMarks)); ++i)
                if (value == drawingMarks[i])
                    return i;
    return -1;
}

CommandPtr markDrawing(Frame& frame, int mark)
{
    if (mark < -1 || mark >= static_cast<int>(std::size(drawingMarks)) || drawingMark(frame) == mark)
        return nullptr;
    auto attributes = frame.extraAttributes;
    attributes.erase(std::remove_if(attributes.begin(), attributes.end(),
        [](const auto& a) { return a.first == "phoenixDrawingMark"; }), attributes.end());
    if (mark >= 0)
        attributes.emplace_back("phoenixDrawingMark", drawingMarks[mark]);
    return std::make_unique<SetPropertyCommand<decltype(attributes)>>(
        frame.extraAttributes, frame.extraAttributes, attributes, "Mark Drawing");
}

int flipDrawing(const Layer& layer, int frame, int mark, bool forward)
{
    int next = -1, wrap = -1;
    for (auto* key : layer.frames)
    {
        if (!key || drawingMark(*key) != mark)
            continue;
        if (wrap < 0 || (forward ? key->index < wrap : key->index > wrap))
            wrap = key->index;
        if ((forward ? key->index > frame : key->index < frame) &&
            (next < 0 || (forward ? key->index < next : key->index > next)))
            next = key->index;
    }
    return next >= 0 ? next : wrap;
}

int substituteDrawings(CommandStack& stack, Layer& layer, const std::string& symbol,
    int fromDrawing, int toDrawing, int first, int last, bool occurrences)
{
    if (layer.isLocked() || toDrawing < 0 || (!occurrences && (first < 0 || last < first || last >= kMaxFrames)))
        return 0;
    auto eligible = [&](Frame* key) -> SymbolInstance* {
        if (!key || key->elements.size() != 1 || !key->otherTweenType.empty() || key->tweenType != TweenType::None)
            return nullptr;
        auto* part = dynamic_cast<SymbolInstance*>(key->elements.front());
        if (!part || part->libraryItemName != symbol || part->symbolType != SymbolType::Graphic ||
            part->loopType != LoopType::SingleFrame || part->firstFrame == toDrawing ||
            (occurrences && part->firstFrame != fromDrawing))
            return nullptr;
        return part;
    };
    stack.beginMacro("Substitute Drawings");
    if (!occurrences)
    {
        for (int boundary : {last + 1, first})
        {
            Frame* span = InsertKeyframeCommand::spanAt(layer, boundary);
            if (eligible(span) && span->index < boundary)
                stack.push(std::make_unique<InsertKeyframeCommand>(&layer, boundary, "Split Hold"));
        }
    }
    int count = 0;
    for (auto* frame : layer.frames)
    {
        auto* part = eligible(frame);
        if (part && (occurrences || (frame->index >= first && frame->index <= last)))
        {
            stack.push(std::make_unique<SetPropertyCommand<int>>(part->firstFrame,
                part->firstFrame, toDrawing, "Substitute Drawing"));
            ++count;
        }
    }
    stack.endMacro();
    return count;
}


InsertKeyframeCommand::InsertKeyframeCommand(Layer* layer, int index, const std::string& name)
    : _layer(layer)
    , _index(index)
    , _name(name)
{
}

InsertKeyframeCommand::~InsertKeyframeCommand()
{
    if (_owned)
        delete _frame;
}

Frame* InsertKeyframeCommand::keyframeAt(Layer& layer, int index)
{
    for (Frame* frame : layer.frames)
    {
        if (frame && frame->index == index)
            return frame;
    }
    return nullptr;
}

Frame* InsertKeyframeCommand::spanAt(Layer& layer, int index)
{
    for (Frame* frame : layer.frames)
    {
        if (frame && frame->index <= index && index < frame->index + frame->duration)
            return frame;
    }
    return nullptr;
}

void InsertKeyframeCommand::redo()
{
    if (!_layer || _index < 0)
        return;

    if (Frame* existing = keyframeAt(*_layer, _index))
    {
        // Nothing to do: the index is a keyframe already.
        _frame = existing;
        _inserted = false;
        return;
    }

    _lastFrameBefore = _layer->lastFrame;

    if (!_frame)
    {
        // First time through: find the span to cut or stretch, and build the
        // keyframe from a copy of its contents.
        _span = spanAt(*_layer, _index);
        if (!_span)
        {
            // Past the end: the last span is stretched up to the index.
            for (Frame* frame : _layer->frames)
            {
                if (frame && (!_span || frame->index + frame->duration > _span->index + _span->duration))
                    _span = frame;
            }
        }

        _frame = new Frame(_layer);
        _frame->index = _index;
        if (_span)
        {
            _spanDuration = _span->duration;
            const int spanEnd = _span->index + _span->duration;
            _frame->duration = spanEnd > _index ? spanEnd - _index : 1;
            _frame->keyMode = _span->keyMode;
            for (const auto& attribute : _span->extraAttributes)
                if (attribute.first == "parentLayerIndex")
                    _frame->extraAttributes.push_back(attribute);
            for (const Element* element : _span->elements)
            {
                if (element)
                    _frame->elements.push_back(cloneElement(*element, _frame));
            }
        }
        else
        {
            _frame->duration = 1;
        }
    }

    if (_span)
        _span->duration = std::max(1, _index - _span->index);

    // Kept in index order, which is how the file writes them and the
    // timeline reads them.
    auto at = std::find_if(_layer->frames.begin(), _layer->frames.end(),
        [this](const Frame* frame) { return frame && frame->index > _index; });
    _layer->frames.insert(at, _frame);
    _layer->lastFrame = std::max(_layer->lastFrame, _frame->index + _frame->duration);
    _owned = false;
    _inserted = true;
}

void InsertKeyframeCommand::undo()
{
    if (!_inserted || !_layer || !_frame)
        return;

    auto at = std::find(_layer->frames.begin(), _layer->frames.end(), _frame);
    if (at != _layer->frames.end())
        _layer->frames.erase(at);
    if (_span)
        _span->duration = _spanDuration;
    _layer->lastFrame = _lastFrameBefore;
    _owned = true;
    _inserted = false;
}

} // namespace fla
