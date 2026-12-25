#include "test_util.h"

#include "../src/data/frame.h"
#include "../src/data/group.h"
#include "../src/data/layer.h"
#include "../src/data/symbol_instance.h"
#include "../src/data/timeline.h"
#include "../src/edit/adjustments.h"
#include "../src/edit/command_stack.h"
#include "../src/edit/layer_commands.h"
#include "../src/edit/layer_references.h"
#include "../src/edit/node_graph.h"
#include "../src/edit/property_links.h"

#include <memory>

using fla::behaviors::Applied;

namespace {

fla::Layer* addLayer(fla::Timeline& timeline, const std::string& name)
{
    auto* layer = new fla::Layer(&timeline);
    layer->name = name;
    timeline.layers.push_back(layer);
    auto* frame = new fla::Frame(layer);
    frame->duration = 25;
    layer->frames.push_back(frame);
    return layer;
}

fla::SymbolInstance* addInstance(fla::Layer& layer, fla::Group* group = nullptr)
{
    fla::DOMElement* parent = group ? static_cast<fla::DOMElement*>(group) : layer.frames[0];
    auto* instance = new fla::SymbolInstance(parent);
    (group ? group->members : layer.frames[0]->elements).push_back(instance);
    return instance;
}

Applied spin()
{
    Applied driver;
    driver.type = "spin";
    driver.params["speed"] = "30";
    return driver;
}

Applied linkedTo(const std::string& layer)
{
    Applied entry;
    entry.type = "opacity";
    entry.params["amount"] = "5";
    entry.params["@link.amount"] =
        fla::links::Source{layer, "phoenixBehaviors", "spin", "speed", 0, 2, 0.125, 0}.encode();
    return entry;
}

/// The linked setting's value on an instance, or -1 when its link fails.
double linkedValue(const fla::SymbolInstance& instance)
{
    std::string problem;
    const auto list = fla::links::resolve(instance, fla::behaviors::of(instance), 0, &problem);
    return problem.empty() && !list.empty() ? list.front().number("amount", -1) : -1;
}

std::string attributeOf(const fla::DOMElement& element, const std::string& name)
{
    for (const auto& [key, value] : element.extraAttributes)
        if (key == name)
            return value;
    return {};
}

void rename(fla::CommandStack& stack, fla::Timeline& timeline, fla::Layer& layer, const std::string& to)
{
    stack.beginMacro("Rename Layer");
    for (fla::CommandPtr& command : fla::layers::renameCommands(timeline, layer, to))
        stack.push(std::move(command));
    stack.endMacro();
}

} // namespace

TEST(renaming_a_layer_keeps_links_patches_maps_and_masks)
{
    fla::Timeline timeline(nullptr);
    fla::Layer* source = addLayer(timeline, "Front & arm");
    fla::Layer* user = addLayer(timeline, "Rear");
    auto* driver = addInstance(*source);
    driver->extraAttributes = fla::behaviors::withBehaviors(*driver, {spin()});
    auto* group = new fla::Group(user->frames[0]);
    user->frames[0]->elements.push_back(group);
    auto* inside = addInstance(*user, group);
    inside->extraAttributes = fla::behaviors::withBehaviors(*inside, {linkedTo("Front & arm")});
    Applied map;
    map.type = "displace";
    map.setKey("layer", 0, "Front & arm");
    map.setKey("layer", 9, "Other");
    user->extraAttributes = fla::behaviors::withList(*user, "phoenixAdjustments", {map});
    user->extraAttributes.emplace_back("phoenixJointPatch", "Front & arm");
    user->extraAttributes = fla::compositing::withMoreMasks(*user, {{fla::compositing::MaskCombine::Subtract, "Front & arm"}});
    fla::nodegraph::Graph graph = fla::nodegraph::starter();
    graph.nodes.push_back(fla::nodegraph::make("layer", 3, 0, 0));
    graph.node(3)->applied.params["layer"] = "Front & arm";
    graph.nodes.push_back(fla::nodegraph::make("blur", 4, 0, 0));
    graph.node(4)->applied.params["@link.amount"] = linkedTo("Front & arm").params.at("@link.amount");
    timeline.extraAttributes = fla::nodegraph::withGraph(timeline, &graph);
    CHECK(linkedValue(*inside) == 60.125);

    fla::CommandStack stack;
    rename(stack, timeline, *source, "Arm");
    CHECK(source->name == "Arm" && linkedValue(*inside) == 60.125);
    CHECK(attributeOf(*user, "phoenixJointPatch") == "Arm");
    CHECK(fla::compositing::moreMasksOf(*user).at(0).layer == "Arm");
    const Applied after = fla::behaviors::listOf(*user, "phoenixAdjustments").at(0);
    CHECK(after.valueAt("layer", 0, "") == "Arm" && after.valueAt("layer", 9, "") == "Other");
    const auto renamed = fla::nodegraph::of(timeline);
    CHECK(renamed->node(3)->applied.params.at("layer") == "Arm");
    fla::links::Source link;
    CHECK(link.decode(renamed->node(4)->applied.params.at("@link.amount")) && link.layer == "Arm");

    stack.undo();
    CHECK(source->name == "Front & arm" && linkedValue(*inside) == 60.125);
    CHECK(attributeOf(*user, "phoenixJointPatch") == "Front & arm");
    stack.redo();
    CHECK(source->name == "Arm" && linkedValue(*inside) == 60.125);
}

TEST(renaming_one_of_two_layers_with_a_name_leaves_links_to_the_other)
{
    fla::Timeline timeline(nullptr);
    fla::Layer* first = addLayer(timeline, "Arm");
    fla::Layer* rear = addLayer(timeline, "Rear");
    fla::Layer* second = addLayer(timeline, "Arm");
    rear->extraAttributes.emplace_back("phoenixJointPatch", "Arm");
    auto* driver = addInstance(*second);
    driver->extraAttributes = fla::behaviors::withBehaviors(*driver, {spin()});
    auto* user = addInstance(*rear);
    user->extraAttributes = fla::behaviors::withBehaviors(*user, {linkedTo("Arm")});
    fla::CommandStack stack;
    rename(stack, timeline, *first, "Hand");
    // The link has one source now; the patch is with the layer above it.
    CHECK(linkedValue(*user) == 60.125);
    CHECK(attributeOf(*rear, "phoenixJointPatch") == "Hand");
}

TEST(copied_layers_link_to_each_other_and_leave_the_originals_linked)
{
    fla::Timeline timeline(nullptr);
    fla::Layer* source = addLayer(timeline, "Arm");
    fla::Layer* rear = addLayer(timeline, "Rear");
    addLayer(timeline, "Plain");
    rear->extraAttributes.emplace_back("phoenixJointPatch", "Arm");
    auto* driver = addInstance(*source);
    driver->extraAttributes = fla::behaviors::withBehaviors(*driver, {spin()});
    auto* user = addInstance(*rear);
    user->extraAttributes = fla::behaviors::withBehaviors(*user, {linkedTo("Arm")});

    const std::vector<std::string> names = {"Arm", "Rear", "Plain"};
    const auto paste = [&](fla::Timeline& into) {
        const std::vector<const fla::Layer*> from(timeline.layers.begin(), timeline.layers.begin() + 3);
        std::vector<fla::Layer*> copies = fla::layers::cloneLayers(from, into);
        fla::layers::untangleCopies(copies, names, into);
        for (size_t i = 0; i < copies.size(); ++i)
        {
            copies[i]->parent = &into;
            into.layers.insert(into.layers.begin() + static_cast<std::ptrdiff_t>(i), copies[i]);
        }
        return copies;
    };
    // Pasted beside the originals, only the layer linked to needs a name of
    // its own.
    const std::vector<fla::Layer*> beside = paste(timeline);
    CHECK(beside[0]->name == "Arm 2" && beside[1]->name == "Rear" && beside[2]->name == "Plain");
    const auto& copy = static_cast<const fla::SymbolInstance&>(*beside[1]->frames[0]->elements[0]);
    CHECK(fla::behaviors::of(copy).at(0).params.at("@link.amount").find("Arm%202") != std::string::npos ||
        linkedValue(copy) == 60.125);
    CHECK(linkedValue(copy) == 60.125 && linkedValue(*user) == 60.125);
    CHECK(attributeOf(*beside[1], "phoenixJointPatch") == "Arm 2");
    CHECK(attributeOf(*rear, "phoenixJointPatch") == "Arm");

    // On a timeline without those names they keep them, and still link.
    fla::Timeline empty(nullptr);
    std::vector<fla::Layer*> originals(timeline.layers.begin() + 3, timeline.layers.end());
    fla::Timeline other(nullptr);
    std::vector<fla::Layer*> moved = fla::layers::cloneLayers({originals.begin(), originals.end()}, other);
    fla::layers::untangleCopies(moved, names, other);
    for (fla::Layer* layer : moved)
    {
        layer->parent = &other;
        other.layers.push_back(layer);
    }
    CHECK(moved[0]->name == "Arm");
    CHECK(linkedValue(static_cast<const fla::SymbolInstance&>(*moved[1]->frames[0]->elements[0])) == 60.125);
}
