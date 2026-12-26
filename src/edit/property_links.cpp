#include "property_links.h"

#include "data_tables.h"
#include "function_curves.h"
#include "node_graph.h"
#include "../data/element.h"
#include "../data/frame.h"
#include "../data/document.h"
#include "../data/layer.h"
#include "../data/timeline.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <set>

namespace fla::links {
namespace {

bool number(const std::string& text, double& v)
{
    char* end = nullptr;
    v = std::strtod(text.c_str(), &end);
    return end != text.c_str() && !*end && std::isfinite(v);
}

const DOMElement* ownerAt(const Layer& layer, int frame, const std::string& stack)
{
    if (stack == "phoenixAdjustments")
        return &layer;
    const Frame* span = nullptr;
    for (const auto* f : layer.frames)
        if (f && f->index <= frame && frame - f->index < f->duration)
        {
            span = f;
            break;
        }
    return span && span->elements.size() == 1 ? span->elements.front() : nullptr;
}

std::string field(const std::string& s) { return "@link." + s; }

const Document* documentOf(const DOMElement& element)
{
    for (const DOMElement* p = &element; p; p = p->parent)
        if (auto* document = dynamic_cast<const Document*>(p))
            return document;
    return nullptr;
}

/// What the data table binding \a encoded gives in the document \a owner is
/// in.
bool bound(const DOMElement& owner, const std::string& encoded, std::string& value, std::string& error)
{
    const Document* document = documentOf(owner);
    tables::Binding binding;
    if (!document || !binding.decode(encoded))
    {
        error = "Invalid data binding";
        return false;
    }
    return tables::value(tables::of(*document), binding, value, error);
}

bool read(const Timeline& timeline, const Source& source, int frame, double& value,
    std::string& error, std::set<std::string>& path)
{
    const bool graphSource = source.stack == "phoenixNodeGraph";
    const Layer* layer = nullptr;
    for (auto* each : timeline.layers)
        if (!graphSource && each && each->name == source.layer)
        {
            if (layer)
            {
                error = "Ambiguous source layer " + source.layer;
                return false;
            }
            layer = each;
        }
    const auto fail = [&](const std::string& why) {
        error = why + " " + source.layer + " / " + source.property;
        return false;
    };
    if (!layer && !graphSource)
        return fail("Missing layer");
    if (path.size() >= 32 || !path.insert(source.encode()).second)
        return fail("Cycle or depth limit at");
    const int at = static_cast<int>(std::clamp<long long>(static_cast<long long>(frame) - source.delay, 0, 2147483647));
    if (source.stack.empty())
    {
        curves::Context context;
        context.timeline = &timeline;
        for (auto* p = timeline.parent; p; p = p->parent)
            if (auto* doc = dynamic_cast<const Document*>(p))
            {
                context.frameRate = doc->frameRate;
                context.width = doc->width;
                context.height = doc->height;
                break;
            }
        if (!curves::valueAt(*layer, at, source.property, context, value))
            return fail("Unavailable channel");
    }
    else
    {
        const behaviors::Applied* match = nullptr;
        std::vector<behaviors::Applied> entries;
        const auto graph = graphSource ? nodegraph::of(timeline) : nullptr;
        if (graphSource)
        {
            if (const auto* node = graph ? graph->node(source.occurrence) : nullptr)
                if (node->type() == source.type)
                    match = &node->applied;
        }
        else
        {
            auto* owner = ownerAt(*layer, at, source.stack);
            if (!owner)
                return fail("Expected a single element on");
            entries = behaviors::listOf(*owner, source.stack);
            int occurrence = 0;
            for (const auto& entry : entries)
                if (entry.type == source.type && occurrence++ == source.occurrence)
                {
                    match = &entry;
                    break;
                }
        }
        if (!match)
            return fail("Missing source setting");
        const auto link = match->params.find(field(source.property));
        const auto data = match->params.find(tables::bindingKey(source.property));
        std::string given;
        if (data != match->params.end())
        {
            if (!bound(timeline, data->second, given, error))
                return false;
            if (!number(given, value))
                return fail("Expected a number at");
        }
        else if (link != match->params.end())
        {
            Source next;
            if (!next.decode(link->second))
                return fail("Invalid link");
            if (!read(timeline, next, at, value, error, path))
                return false;
        }
        else if (!number(match->valueAt(source.property, at, ""), value))
            return fail("Expected a number at");
    }
    value = value * source.factor + source.bias;
    return (std::isfinite(value) && std::abs(value) <= 1e9) || fail("Out of range at");
}

} // namespace

std::string Source::encode() const
{
    behaviors::Applied entry;
    entry.type = "link";
    entry.params = {{"layer", layer}, {"stack", stack}, {"type", type}, {"property", property},
        {"index", std::to_string(occurrence)}, {"factor", std::to_string(factor)},
        {"bias", std::to_string(bias)}, {"delay", std::to_string(delay)}};
    return behaviors::encode({entry});
}

bool Source::decode(const std::string& encoded)
{
    auto entries = behaviors::decode(encoded);
    if (entries.size() != 1 || entries.front().type != "link")
        return false;
    auto& p = entries.front().params;
    layer = p["layer"];
    stack = p["stack"];
    type = p["type"];
    property = p["property"];
    double i, d;
    if (layer.empty() || property.empty() || !number(p["index"], i) || i < 0 || i > 2147483647 ||
        !number(p["delay"], d) || std::abs(d) > 100000 || !number(p["factor"], factor) || !number(p["bias"], bias))
        return false;
    occurrence = static_cast<int>(i);
    delay = static_cast<int>(d);
    return true;
}

const Timeline* timelineOf(const DOMElement& element)
{
    for (const DOMElement* p = &element; p; p = p->parent)
        if (auto* timeline = dynamic_cast<const Timeline*>(p))
            return timeline;
    return nullptr;
}

std::vector<Source> sources(const Timeline& timeline, int frame)
{
    std::vector<Source> result;
    for (const auto* layer : timeline.layers)
    {
        if (!layer || layer->name.empty())
            continue;
        for (const auto& p : curves::propertiesOf(*layer))
            result.push_back({layer->name, {}, {}, p.key});
        for (auto* stack : {"phoenixBehaviors", "phoenixEffects", "phoenixShapeOperators",
                 "phoenixTextAnimators", "phoenixAdjustments"})
        {
            const auto* owner = ownerAt(*layer, frame, stack);
            if (!owner)
                continue;
            std::map<std::string,int> indices;
            for (const auto& entry : behaviors::listOf(*owner, stack))
            {
                const int i = indices[entry.type]++;
                for (const auto& [key, text] : entry.params)
                {
                    double v;
                    if (!key.empty() && key[0] != '@' && number(entry.valueAt(key, frame, ""), v))
                        result.push_back({layer->name, stack, entry.type, key, i});
                }
            }
        }
    }
    if (const auto graph = nodegraph::of(timeline))
        for (const auto& node : graph->nodes)
            for (const auto& spec : nodegraph::settings(node))
            {
                double v;
                if (number(node.applied.valueAt(spec.name, frame, ""), v))
                    result.push_back({"Node graph", "phoenixNodeGraph", node.type(), spec.name, node.id});
            }
    return result;
}

bool sample(const Timeline& timeline, const Source& source, int frame, double& value, std::string& error)
{
    std::set<std::string> path;
    error.clear();
    return read(timeline, source, frame, value, error, path);
}

std::vector<behaviors::Applied> resolve(const DOMElement& owner, std::vector<behaviors::Applied> list,
    int frame, std::string* problem)
{
    for (auto& entry : list)
    {
        // The settings as they are while others are added beside them.
        const auto params = entry.params;
        for (const auto& [key, text] : params)
        {
            if (key.size() > 6 && !key.compare(0, 6, "@data.") && key[6] != '@')
            {
                std::string given;
                std::string error;
                if (bound(owner, text, given, error))
                    entry.params[key.substr(6)] = given;
                else if (problem)
                    *problem = error;
                continue;
            }
            if (key.compare(0, 6, "@link.") || key.size() == 6 || key[6] == '@')
                continue;
            const auto* timeline = timelineOf(owner);
            Source source;
            double value;
            std::string error;
            if (timeline && source.decode(text) && sample(*timeline, source, frame, value, error))
                entry.params[key.substr(6)] = std::to_string(value);
            else if (problem)
                *problem = error.empty() ? "Invalid link on " + key.substr(6) : error;
        }
    }
    return list;
}

} // namespace fla::links
