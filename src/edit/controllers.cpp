#include "controllers.h"

#include "frame_bake.h"
#include "timeline_edit.h"
#include "transform_parts.h"

#include "../data/document.h"
#include "../data/frame.h"
#include "../data/layer.h"
#include "../data/symbol.h"
#include "../data/symbol_instance.h"
#include "../data/symbol_list.h"
#include "../data/timeline.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <map>
#include <sstream>

namespace fla {

namespace controllers {

namespace {

const char* const kKey = "phoenixControllers";

/// Fields are parted by '|', bindings and controllers by ';' and '~';
/// those and '%' are escaped as %XX.
std::string escaped(const std::string& text)
{
    std::string out;
    for (const char c : text)
    {
        if (c == '|' || c == ';' || c == '~' || c == '%')
        {
            char buffer[4];
            std::snprintf(buffer, sizeof(buffer), "%%%02X", static_cast<unsigned char>(c));
            out += buffer;
        }
        else
        {
            out += c;
        }
    }
    return out;
}

std::string unescaped(const std::string& text)
{
    std::string out;
    for (size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] == '%' && i + 2 < text.size())
        {
            out += static_cast<char>(std::strtol(text.substr(i + 1, 2).c_str(), nullptr, 16));
            i += 2;
        }
        else
        {
            out += text[i];
        }
    }
    return out;
}

std::vector<std::string> split(const std::string& text, char separator)
{
    std::vector<std::string> parts;
    std::string part;
    std::istringstream in(text);
    while (std::getline(in, part, separator))
        parts.push_back(part);
    return parts;
}

std::string number(double value)
{
    std::ostringstream out;
    out.precision(10);
    out << value;
    return out.str();
}

Layer* layerNamed(Timeline& timeline, const std::string& name)
{
    for (Layer* layer : timeline.layers)
        if (layer && layer->name == name)
            return layer;
    return nullptr;
}

/// The keyframe of \a layer at \a frame, or null.
Frame* keyAt(Layer& layer, int frame)
{
    for (Frame* key : layer.frames)
        if (key && key->index == frame)
            return key;
    return nullptr;
}

/// \a instance with \a property set to \a value.
void set(SymbolInstance& instance, const std::string& property, double value)
{
    Transform& t = instance.transform;
    if (property == "x")
        t.tx = value;
    else if (property == "y")
        t.ty = value;
    else if (property == "rotation" || property == "jointTurn" || property == "scale" || property == "scaleX" || property == "scaleY")
    {
        TransformParts parts = TransformParts::of(t);
        if (property == "rotation" || property == "jointTurn")
        {
            const double turn = value - parts.skewY;
            parts.skewY += turn;
            parts.skewX += turn;
        }
        else if (property == "scale")
        {
            const double sign = parts.scaleY < 0.0 ? -1.0 : 1.0;
            parts.scaleX = value;
            parts.scaleY = sign * value;
        }
        else if (property == "scaleX")
            parts.scaleX = value;
        else
            parts.scaleY = value;
        const auto original = t;
        t = parts.matrix(t.tx, t.ty);
        if (property == "jointTurn")
        {
            const auto& p = instance.transformationPoint;
            t.tx += (original.m11 - t.m11) * p.x + (original.m21 - t.m21) * p.y;
            t.ty += (original.m12 - t.m12) * p.x + (original.m22 - t.m22) * p.y;
        }
    }
    else if (property == "skew")
    {
        auto parts = TransformParts::of(t);
        parts.skewX = parts.skewY + value;
        t = parts.matrix(t.tx, t.ty);
    }
    else if (property == "alpha")
        instance.colorTransform.alphaMultiplier = std::clamp(value / 100.0, 0.0, 1.0);
    else if (property == "frame" || property == "frameGrid")
        instance.firstFrame = std::max(0, static_cast<int>(std::lround(value)) - 1);
}

double get(const SymbolInstance& instance, const std::string& property)
{
    const Transform& t = instance.transform;
    const TransformParts parts = TransformParts::of(t);
    if (property == "x")
        return t.tx;
    if (property == "y")
        return t.ty;
    if (property == "rotation" || property == "jointTurn")
        return parts.skewY;
    if (property == "scale" || property == "scaleX")
        return parts.scaleX;
    if (property == "scaleY")
        return parts.scaleY;
    if (property == "skew")
        return std::remainder(parts.skewX - parts.skewY, 360.0);
    if (property == "alpha")
        return instance.colorTransform.alphaMultiplier * 100.0;
    if (property == "frame" || property == "frameGrid")
        return instance.firstFrame + 1;
    return 0.0;
}

/// What an instance was and becomes.
struct Change
{
    SymbolInstance* instance;
    Transform transform[2];
    double alpha[2];
    int firstFrame[2];
};

struct Target
{
    Layer* layer;
    int frame;
    std::string property;
    double value;
    double weight;
};

/// Inserts the keyframes a move needs, then sets the instances; undo puts
/// the instances back and the keyframes go.
class ApplyCommand : public Command
{
public:
    ApplyCommand(std::vector<std::pair<Layer*, int>> keys, std::vector<Target> targets,
        Document* document, std::string name)
        : _keys(std::move(keys))
        , _targets(std::move(targets))
        , _name(std::move(name))
        , _frameRate(document && document->frameRate > 0.0 ? document->frameRate : 24.0)
    {
        // The keyframes go in as a frame edit, which keeps everything it
        // changed (a blank frame before, a span stretched or cut, a motion
        // trimmed) and puts it all back on undo.
        std::vector<Layer*> layers;
        for (const auto& [layer, index] : _keys)
            if (layer && std::find(layers.begin(), layers.end(), layer) == layers.end())
                layers.push_back(layer);
        const double frameRate = _frameRate;
        const std::vector<std::pair<Layer*, int>> wanted = _keys;
        _frames = std::make_unique<EditFramesCommand>(layers, _name, [wanted, frameRate](std::vector<Frame*>&) {
            for (const auto& [layer, index] : wanted)
            {
                if (!layer || keyAt(*layer, index))
                    continue;
                // Cut into a classic or shape tween, the keyframe takes
                // the in-between there and both halves go on tweening.
                Frame* span = timeline::spanAt(*layer, index);
                Frame* next = nullptr;
                for (Frame* frame : layer->frames)
                    if (frame && span && frame->index == span->index + span->duration)
                        next = frame;
                const TweenType tween = span ? span->tweenType : TweenType::None;
                std::vector<Element*> between;
                if (span && next && (tween == TweenType::Motion || tween == TweenType::Shape))
                    between = frames::elementsAt(*span, next, index - span->index, frameRate, nullptr);
                timeline::insertKeyframe(*layer, index, false);
                Frame* key = keyAt(*layer, index);
                if (!key)
                {
                    for (Element* element : between)
                        delete element;
                    continue;
                }
                if (!between.empty())
                {
                    for (Element* element : key->elements)
                        delete element;
                    key->elements = between;
                    for (Element* element : key->elements)
                        element->parent = key;
                    key->tweenType = tween;
                }
            }
        });
    }

    void redo() override
    {
        // The keyframes first; the first time, the values are then set on
        // the instances on them and what they were is kept.
        _frames->redo();
        if (!_made)
        {
            _made = true;
            _changes.clear();
            std::map<SymbolInstance*, size_t> changed;
            for (const auto& [layer, frame, property, value, weight] : _targets)
            {
                Frame* key = keyAt(*layer, frame);
                if (!key)
                    continue;
                for (Element* element : key->elements)
                {
                    auto* instance = dynamic_cast<SymbolInstance*>(element);
                    if (!instance)
                        continue;
                    auto [it, added] = changed.emplace(instance, _changes.size());
                    if (added)
                        _changes.push_back({instance, {instance->transform, instance->transform},
                            {instance->colorTransform.alphaMultiplier, instance->colorTransform.alphaMultiplier},
                            {instance->firstFrame, instance->firstFrame}});
                    const double base = get(*instance, property);
                    double delta = value - base;
                    if (property == "rotation" || property == "jointTurn" || property == "skew")
                        delta = std::remainder(delta, 360.0);
                    if (property == "frame" || property == "frameGrid")
                    {
                        if (weight >= 0.5)
                            set(*instance, property, value);
                    }
                    else
                        set(*instance, property, weight == 1.0 ? value : base + weight * delta);
                    Change& change = _changes[it->second];
                    change.transform[1] = instance->transform;
                    change.alpha[1] = instance->colorTransform.alphaMultiplier;
                    change.firstFrame[1] = instance->firstFrame;
                }
            }
            return;
        }
        for (Change& change : _changes)
        {
            change.instance->transform = change.transform[1];
            change.instance->colorTransform.alphaMultiplier = change.alpha[1];
            change.instance->firstFrame = change.firstFrame[1];
        }
    }

    void undo() override
    {
        for (Change& change : _changes)
        {
            change.instance->transform = change.transform[0];
            change.instance->colorTransform.alphaMultiplier = change.alpha[0];
            change.instance->firstFrame = change.firstFrame[0];
        }
        _frames->undo();
    }

    size_t memoryUse() const override
    {
        return _frames->memoryUse() + _changes.size() * sizeof(Change) + _targets.size() * sizeof(Target);
    }

    std::string name() const override { return _name; }

private:
    std::vector<std::pair<Layer*, int>> _keys;
    std::vector<Target> _targets;
    std::string _name;
    bool _made = false;
    std::unique_ptr<EditFramesCommand> _frames;
    std::vector<Change> _changes;
    double _frameRate = 24.0;
};

} // namespace

const std::vector<std::string>& properties()
{
    static const std::vector<std::string> list = {"x", "y", "rotation", "scale", "scaleX", "scaleY", "alpha", "frame"};
    return list;
}

const std::vector<std::string>& joystickProperties()
{
    static const std::vector<std::string> list = {
        "x", "y", "rotation", "scale", "scaleX", "scaleY", "alpha", "frame", "frameGrid"};
    return list;
}

std::vector<Controller> load(const Document& document)
{
    std::vector<Controller> controllers;
    std::string text;
    for (const auto& [key, value] : document.extraAttributes)
        if (key == kKey)
            text = value;
    for (const std::string& record : split(text, '~'))
    {
        const std::vector<std::string> parts = split(record, ';');
        if (parts.empty())
            continue;
        const std::vector<std::string> head = split(parts[0], '|');
        Controller controller;
        controller.name = unescaped(head.empty() ? std::string() : head[0]);
        controller.value = head.size() > 1 ? std::atof(head[1].c_str()) : 0.0;
        controller.joystick = head.size() > 2 && head[2] == "joystick";
        controller.valueY = head.size() > 3 ? std::atof(head[3].c_str()) : 0.5;
        for (size_t i = 1; i < parts.size(); ++i)
        {
            const std::vector<std::string> fields = split(parts[i], '|');
            if (fields.size() < 5)
                continue;
            Binding binding;
            binding.timeline = unescaped(fields[0]);
            binding.layer = unescaped(fields[1]);
            binding.property = unescaped(fields[2]);
            binding.from = std::atof(fields[3].c_str());
            binding.to = std::atof(fields[4].c_str());
            binding.axis = fields.size() > 5 && fields[5] == "y" ? 'y' : 'x';
            binding.columns = fields.size() > 6 ? std::atoi(fields[6].c_str()) : 0;
            if (fields.size() > 7)
            {
                for (size_t s = 7; s < fields.size(); ++s)
                {
                    char* end = nullptr;
                    double v = std::strtod(fields[s].c_str(), &end);
                    if (end == fields[s].c_str() || *end || !std::isfinite(v) || std::abs(v) > 1e9)
                        break;
                    binding.samples.push_back(v);
                }
                if (binding.samples.size() != fields.size() - 7 ||
                    (controller.joystick && (binding.columns < 2 || binding.samples.size() % binding.columns ||
                        binding.samples.size() / binding.columns < 2)))
                    continue;
            }
            controller.bindings.push_back(std::move(binding));
        }
        if (!controller.name.empty())
            controllers.push_back(controller);
    }
    return controllers;
}

std::vector<std::pair<std::string, std::string>> saved(const Document& document, const std::vector<Controller>& controllers)
{
    std::string text;
    for (const Controller& controller : controllers)
    {
        if (!text.empty())
            text += '~';
        text += escaped(controller.name) + "|" + number(controller.value);
        // A slider is written as before, so older versions read it.
        if (controller.joystick)
            text += "|joystick|" + number(controller.valueY);
        for (const Binding& binding : controller.bindings)
        {
            text += ";" + escaped(binding.timeline) + "|" + escaped(binding.layer) + "|" + escaped(binding.property) +
                    "|" + number(binding.from) + "|" + number(binding.to);
            if (!binding.samples.empty() || (controller.joystick && (binding.axis == 'y' || binding.columns > 0)))
                text += std::string("|") + binding.axis;
            if (!binding.samples.empty() || (controller.joystick && binding.columns > 0))
                text += "|" + std::to_string(binding.columns);
            for (double sample : binding.samples)
                text += "|" + number(sample);
        }
    }
    std::vector<std::pair<std::string, std::string>> attributes = document.extraAttributes;
    attributes.erase(std::remove_if(attributes.begin(), attributes.end(),
                         [](const std::pair<std::string, std::string>& pair) { return pair.first == kKey; }),
        attributes.end());
    if (!text.empty())
        attributes.emplace_back(kKey, text);
    return attributes;
}

Timeline* timelineOf(Document& document, const std::string& name)
{
    if (name.compare(0, 6, "scene:") == 0)
    {
        const int index = std::atoi(name.c_str() + 6);
        return index >= 0 && index < static_cast<int>(document.timelines.size())
            ? document.timelines[static_cast<size_t>(index)] : nullptr;
    }
    if (name.compare(0, 7, "symbol:") == 0 && document.symbolList)
    {
        const auto found = document.symbolList->symbolMap.find(name.substr(7));
        if (found != document.symbolList->symbolMap.end() && found->second && !found->second->timelines.empty())
            return found->second->timelines.front();
    }
    return nullptr;
}

std::string nameOf(const Document& document, const Timeline* timeline)
{
    for (size_t i = 0; i < document.timelines.size(); ++i)
        if (document.timelines[i] == timeline)
            return "scene:" + std::to_string(i);
    if (document.symbolList)
        for (const Symbol* symbol : document.symbolList->symbols)
            if (symbol && !symbol->timelines.empty() && symbol->timelines.front() == timeline)
                return "symbol:" + symbol->name;
    return std::string();
}

Controller capture(const Document& document, Timeline& timeline, const std::vector<Layer*>& layers,
    const std::vector<int>& frames, int columns, bool changingOnly)
{
    Controller result;
    const std::string owner = nameOf(document, &timeline);
    if (owner.empty() || frames.empty() || frames.size() > 1000 ||
        (columns && (columns < 2 || frames.size() % columns || frames.size() / columns < 2)))
        return result;
    result.joystick = columns > 0;
    result.value = columns ? 0.5 : 0.0;
    for (Layer* layer : layers)
    {
        if (!layer || layer->isLocked() || layer->name.empty() ||
            std::count_if(timeline.layers.begin(), timeline.layers.end(),
                [layer](const Layer* other) { return other && other->name == layer->name; }) != 1)
            continue;
        std::map<std::string, std::vector<double>> channels;
        std::string symbol;
        for (int index : frames)
        {
            Frame* key = timeline::spanAt(*layer, index);
            if (!key || key->elements.size() != 1 || !key->otherTweenType.empty())
                break;
            auto* instance = dynamic_cast<SymbolInstance*>(key->elements.front());
            if (!instance || (!symbol.empty() && symbol != instance->libraryItemName))
                break;
            symbol = instance->libraryItemName;
            // Evaluate the tween once for all the channels at this time.
            std::vector<Element*> pose;
            if (index != key->index && key->tweenType == TweenType::Motion)
            {
                pose = frames::elementsAt(*key, keyAt(*layer, key->index + key->duration),
                    index - key->index, document.frameRate, nullptr);
                if (!pose.empty())
                    instance = dynamic_cast<SymbolInstance*>(pose.front());
            }
            if (instance)
            {
                for (const char* p : {"x", "y", "rotation", "skew", "scaleX", "scaleY", "alpha"})
                    channels[p].push_back(get(*instance, p));
                if (instance->symbolType == SymbolType::Graphic)
                    channels["frame"].push_back(get(*instance, "frame"));
            }
            for (Element* element : pose)
                delete element;
        }
        for (auto& [property, samples] : channels)
        {
            if (samples.size() != frames.size() || (changingOnly &&
                std::all_of(samples.begin(), samples.end(), [&](double a) { return std::abs(a - samples[0]) < 1e-8; })))
                continue;
            Binding binding{owner, layer->name, property, samples.front(), samples.back()};
            binding.columns = columns;
            binding.samples = std::move(samples);
            result.bindings.push_back(std::move(binding));
        }
    }
    return result;
}

static double sampled(const Binding& binding, double x, double y)
{
    const int count = static_cast<int>(binding.samples.size());
    const int width = binding.columns > 0 && count % binding.columns == 0 ? binding.columns : count;
    const int height = count / width;
    const double u = (std::isfinite(x) ? std::clamp(x, 0.0, 1.0) : 0.0) * (width - 1);
    const double v = (std::isfinite(y) ? std::clamp(y, 0.0, 1.0) : 0.0) * (height - 1);
    const int col = static_cast<int>(u);
    const int row = static_cast<int>(v);
    if (binding.property == "frame")
        return binding.samples[std::lround(v) * width + std::lround(u)];
    auto blend = [&](double a, double b, double t) {
        double delta = b - a;
        if (binding.property == "rotation" || binding.property == "skew")
            delta = std::remainder(delta, 360.0);
        return a + t * delta;
    };
    auto along = [&](int r) {
        const int i = r * width + col;
        return blend(binding.samples[i], binding.samples[i + (col + 1 < width)], u - col);
    };
    return blend(along(row), along(std::min(row + 1, height - 1)), v - row);
}

double valueAt(const Binding& binding, double value)
{
    if (!binding.samples.empty())
        return sampled(binding, value, 0.0);
    return binding.from + (binding.to - binding.from) * std::clamp(value, 0.0, 1.0);
}

double valueAt(const Controller& controller, const Binding& binding, double x, double y)
{
    if (!binding.samples.empty())
        return sampled(binding, x, y);
    if (!controller.joystick)
        return valueAt(binding, x);
    if (binding.property == "frameGrid")
    {
        // The drawings from the first frame to the last, a row of
        // columns at a time: the handle picks the one under it.
        const int first = static_cast<int>(std::lround(std::min(binding.from, binding.to)));
        const int last = static_cast<int>(std::lround(std::max(binding.from, binding.to)));
        const int columns = std::clamp(binding.columns, 1, last - first + 1);
        const int rows = std::max(1, (last - first + 1 + columns - 1) / columns);
        const int column = static_cast<int>(std::lround(std::clamp(x, 0.0, 1.0) * (columns - 1)));
        const int row = static_cast<int>(std::lround(std::clamp(y, 0.0, 1.0) * (rows - 1)));
        return std::min(last, first + row * columns + column);
    }
    return valueAt(binding, binding.axis == 'y' ? y : x);
}

bool currentValue(const Layer& layer, int frame, const std::string& property, double& value)
{
    for (const Frame* key : layer.frames)
    {
        if (!key || frame < key->index || frame >= key->index + std::max(key->duration, 1))
            continue;
        for (const Element* element : key->elements)
            if (const auto* instance = dynamic_cast<const SymbolInstance*>(element))
            {
                value = get(*instance, property);
                return true;
            }
    }
    return false;
}

CommandPtr apply(Document& document, const Controller& controller, double value, int frame)
{
    return apply(document, controller, value, controller.valueY, frame);
}

static CommandPtr applyRange(Document& document, const Controller& controller, double x, double y,
    int start, int duration, double weight, bool reverse, bool mirror, bool action)
{
    if (duration < 1 || duration > 1000 || start < 0 || start > kMaxFrames - duration ||
        !std::isfinite(weight) || weight <= 0.0 || weight > 1.0)
        return nullptr;
    std::vector<std::pair<Layer*, int>> keys;
    std::vector<Target> targets;
    std::map<Layer*, std::vector<const Binding*>> layers;
    for (const Binding& binding : controller.bindings)
    {
        Timeline* timeline = timelineOf(document, binding.timeline);
        Layer* layer = timeline ? layerNamed(*timeline, binding.layer) : nullptr;
        if (!layer || layer->isLocked())
            continue;
        if (!binding.samples.empty() && std::count_if(timeline->layers.begin(), timeline->layers.end(),
                [&](const Layer* l) { return l && l->name == binding.layer; }) != 1)
            continue;
        layers[layer].push_back(&binding);
    }
    for (const auto& [layer, bindings] : layers)
    {
        for (int i = 0; i < duration; ++i)
        {
            Frame* span = timeline::spanAt(*layer, start + i);
            if (!span)
                continue;
            const double position = duration == 1 ? x : double(reverse ? duration - i - 1 : i) / (duration - 1);
            const auto before = targets.size();
            for (const Binding* binding : bindings)
            {
                if (!binding->samples.empty() && (span->elements.size() != 1 || !span->otherTweenType.empty() ||
                    !dynamic_cast<SymbolInstance*>(span->elements.front())))
                    continue;
                double value = valueAt(controller, *binding, position, y);
                const auto& property = binding->property;
                if (mirror && (property == "x" || property == "jointTurn" || property == "rotation" || property == "skew"))
                    value = 2 * valueAt(controller, *binding, 0.0, y) - value;
                targets.push_back({layer, start + i, property, value, weight});
            }
            if (targets.size() != before)
                keys.emplace_back(layer, start + i);
        }
        // Include the first untouched frame when an action ends mid-span.
        // All splits happen before the first instance property is changed.
        if (action && !keys.empty() && keys.back().first == layer && keys.back().second == start + duration - 1)
            if (auto* tail = timeline::spanAt(*layer, start + duration); tail && tail->index < start + duration)
                keys.emplace_back(layer, start + duration);
    }
    if (targets.empty())
        return nullptr;
    return CommandPtr(new ApplyCommand(std::move(keys), std::move(targets), &document, controller.name));
}

CommandPtr apply(Document& document, const Controller& controller, double x, double y, int frame)
{
    return applyRange(document, controller, x, y, frame, 1, 1.0, false, false, false);
}

CommandPtr action(Document& document, const Controller& controller, int start, int duration, double weight, bool reverse, bool mirror)
{
    if (controller.joystick)
        return nullptr;
    return applyRange(document, controller, reverse ? 1.0 : 0.0, 0.0, start, duration, weight, reverse, mirror, true);
}

} // namespace controllers

} // namespace fla
