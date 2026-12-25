#include "layer_references.h"

#include "adjustments.h"
#include "behaviors.h"
#include "node_graph.h"
#include "property_command.h"
#include "../data/element.h"
#include "../data/frame.h"
#include "../data/group.h"
#include "../data/layer.h"
#include "../data/timeline.h"

#include <functional>
#include <map>
#include <set>
#include <utility>

namespace fla::layers {
namespace {

using Attributes = std::vector<std::pair<std::string, std::string>>;
/// The new name for a name, or the name itself.
using Renamed = std::function<std::string(const std::string&)>;

const char* const kJointPatch = "phoenixJointPatch";
const char* const kFollow = "phoenixScene3DFollow";
const char* const kPin = "phoenixScene3DPin";
const char* const kStacks[] = {"phoenixBehaviors", "phoenixEffects", "phoenixShapeOperators",
    "phoenixTextAnimators", "phoenixAdjustments"};

/// The links and the layer named (a displacement map, the surfaces things
/// bounce off) in one entry of a stack.
bool renameIn(behaviors::Applied& entry, const Renamed& renamed)
{
    bool any = false;
    for (auto& [key, value] : entry.params)
    {
        if (key.compare(0, 6, "@link.") != 0)
            continue;
        std::vector<behaviors::Applied> link = behaviors::decode(value);
        if (link.size() != 1 || link.front().type != "link")
            continue;
        auto& params = link.front().params;
        // A link into the node graph finds its node by number.
        const auto stack = params.find("stack");
        if (stack != params.end() && stack->second == nodegraph::kAttribute)
            continue;
        const auto layer = params.find("layer");
        if (layer == params.end())
            continue;
        const std::string to = renamed(layer->second);
        if (to == layer->second)
            continue;
        layer->second = to;
        value = behaviors::encode(link);
        any = true;
    }
    const auto map = entry.type == "displace" || entry.type == "collide" ? entry.params.find("layer") : entry.params.end();
    if (map == entry.params.end())
        return any;
    if (!entry.keyed("layer"))
    {
        const std::string to = renamed(map->second);
        any = any || to != map->second;
        map->second = to;
        return any;
    }
    for (const auto& [frame, name] : entry.keys("layer"))
        if (const std::string to = renamed(name); to != name)
        {
            entry.setKey("layer", frame, to);
            any = true;
        }
    return any;
}

Attributes renamedStacks(Attributes attributes, const Renamed& renamed)
{
    for (auto& [name, value] : attributes)
        for (const char* stack : kStacks)
            if (name == stack)
            {
                std::vector<behaviors::Applied> list = behaviors::decode(value);
                bool any = false;
                for (behaviors::Applied& entry : list)
                    any = renameIn(entry, renamed) || any;
                if (any)
                    value = behaviors::encode(list);
            }
    return attributes;
}

/// A layer's own attributes: its effects, joint patch and extra masks.
Attributes renamedLayer(const Layer& layer, const Renamed& renamed, const Renamed& front, const Renamed& mask)
{
    Attributes attributes = renamedStacks(layer.extraAttributes, renamed);
    for (auto& [name, value] : attributes)
        if (name == kJointPatch)
            value = front(value);
        else if (name == kFollow || name == kPin)
            value = renamed(value);
    std::vector<compositing::MoreMask> masks = compositing::moreMasksOf(layer);
    bool any = false;
    for (compositing::MoreMask& each : masks)
        if (const std::string to = mask(each.layer); to != each.layer)
        {
            each.layer = to;
            any = true;
        }
    if (any)
        for (const auto& [name, value] : compositing::withMoreMasks(layer, masks))
            if (name == compositing::kMoreMasks)
                for (auto& [each, now] : attributes)
                    if (each == name)
                        now = value;
    return attributes;
}

void eachElement(const std::vector<Element*>& elements, const std::function<void(Element&)>& visit)
{
    for (Element* element : elements)
    {
        if (!element)
            continue;
        visit(*element);
        if (const auto* group = dynamic_cast<const Group*>(element))
            eachElement(group->members, visit);
    }
}

void eachElement(const Layer& layer, const std::function<void(Element&)>& visit)
{
    for (const Frame* frame : layer.frames)
        if (frame)
            eachElement(frame->elements, visit);
}

/// Every layer name \a layer mentions.
void collectNames(const Layer& layer, std::set<std::string>& names)
{
    const Renamed note = [&names](const std::string& name) {
        if (!name.empty())
            names.insert(name);
        return name;
    };
    renamedLayer(layer, note, note, note);
    eachElement(layer, [&](Element& element) { renamedStacks(element.extraAttributes, note); });
}

} // namespace

std::vector<CommandPtr> followRename(Timeline& timeline, const Layer& layer, const std::string& from,
    const std::string& to)
{
    std::vector<CommandPtr> commands;
    if (from.empty() || from == to)
        return commands;
    const auto change = [&](Attributes& attributes, const Attributes& after) {
        if (after != attributes)
            commands.push_back(CommandPtr(new SetPropertyCommand<Attributes>(attributes, attributes, after, "Rename Layer")));
    };
    bool only = true;
    for (const Layer* other : timeline.layers)
        only = only && (!other || other == &layer || other->name != from);

    const Renamed rename = [&](const std::string& name) { return name == from ? to : name; };
    const Renamed keep = [](const std::string& name) { return name; };
    const Renamed& links = only ? rename : keep;
    const Layer* above = nullptr;
    for (Layer* other : timeline.layers)
    {
        if (!other)
            continue;
        // A joint patch means the layer right above it, whatever else has
        // the name; a mask by a name two layers have, a mask layer.
        change(other->extraAttributes, renamedLayer(*other, links, only || above == &layer ? rename : keep,
            only || layer.layerType == Layer::Type::Mask ? rename : keep));
        eachElement(*other, [&](Element& element) {
            change(element.extraAttributes, renamedStacks(element.extraAttributes, links));
        });
        above = other;
    }

    // The node graph: its Layer nodes, and its settings' links.
    Attributes after = nodegraph::withLayerRenamed(timeline, from, to);
    if (const auto graph = nodegraph::of(timeline))
    {
        nodegraph::Graph copy = *graph;
        bool any = nodegraph::renameLayer(copy, from, to);
        bool linked = false;
        for (nodegraph::Node& node : copy.nodes)
            linked = renameIn(node.applied, links) || linked;
        if (any || linked)
            after = nodegraph::withGraph(timeline, &copy);
    }
    change(timeline.extraAttributes, after);
    return commands;
}

std::vector<CommandPtr> renameCommands(Timeline& timeline, Layer& layer, const std::string& to)
{
    std::vector<CommandPtr> commands = followRename(timeline, layer, layer.name, to);
    commands.push_back(CommandPtr(new SetPropertyCommand<std::string>(layer.name, layer.name, to, "Rename Layer")));
    // A typed name stops being automatic, so it is never renumbered.
    commands.push_back(CommandPtr(new SetPropertyCommand<bool>(layer.autoNamed, layer.autoNamed, false, "Rename Layer")));
    return commands;
}

void untangleCopies(const std::vector<Layer*>& copies, const std::vector<std::string>& names, const Timeline& into)
{
    std::set<std::string> mentioned;
    std::set<std::string> taken;
    for (const Layer* layer : into.layers)
        if (layer)
        {
            taken.insert(layer->name);
            collectNames(*layer, mentioned);
        }
    // The graph's own links count; its Layer nodes take the first of a name.
    if (const auto graph = nodegraph::of(into))
        for (nodegraph::Node node : graph->nodes)
            renameIn(node.applied, [&](const std::string& name) {
                mentioned.insert(name);
                return name;
            });
    for (const Layer* copy : copies)
        collectNames(*copy, mentioned);

    std::map<std::string, std::string> renames;
    std::set<std::string> several;
    for (size_t i = 0; i < copies.size() && i < names.size(); ++i)
    {
        Layer& copy = *copies[i];
        if (mentioned.count(names[i]) && taken.count(copy.name))
        {
            const std::string base = copy.name;
            for (int n = 2; taken.count(copy.name); ++n)
                copy.name = base + " " + std::to_string(n);
            copy.autoNamed = false;
        }
        taken.insert(copy.name);
        if (!renames.emplace(names[i], copy.name).second)
            several.insert(names[i]);
    }
    const Renamed renamed = [&](const std::string& name) {
        const auto found = several.count(name) ? renames.end() : renames.find(name);
        return found == renames.end() ? name : found->second;
    };
    for (Layer* copy : copies)
    {
        copy->extraAttributes = renamedLayer(*copy, renamed, renamed, renamed);
        eachElement(*copy, [&](Element& element) {
            element.extraAttributes = renamedStacks(element.extraAttributes, renamed);
        });
    }
}

} // namespace fla::layers
