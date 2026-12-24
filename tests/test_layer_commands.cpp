#include "test_util.h"

#include "../src/data/frame.h"
#include "../src/data/layer.h"
#include "../src/data/shape.h"
#include "../src/data/timeline.h"
#include "../src/gui/layer_role.h"
#include "../src/edit/command_stack.h"
#include <memory>
#include <string>
#include "../src/edit/layer_commands.h"

#include <cmath>
#include <memory>

namespace {

/// A timeline with a folder holding one layer, and a plain layer under
/// them: [Folder 1, Layer 1 (in folder), Layer 2].
std::unique_ptr<fla::Timeline> timelineWithFolder()
{
    std::unique_ptr<fla::Timeline> timeline(new fla::Timeline(nullptr));
    fla::Layer* folder = new fla::Layer(timeline.get());
    folder->name = "Folder_1";
    folder->layerType = fla::Layer::Type::Folder;
    fla::Layer* inside = new fla::Layer(timeline.get());
    inside->name = "Layer_1";
    inside->parentLayerIndex = 0;
    inside->parentLayer = folder;
    fla::Frame* frame = new fla::Frame(inside);
    frame->index = 0;
    frame->duration = 12;
    inside->frames.push_back(frame);
    fla::Layer* plain = new fla::Layer(timeline.get());
    plain->name = "Layer_2";
    plain->selected = true;
    fla::Frame* other = new fla::Frame(plain);
    other->index = 0;
    other->duration = 5;
    plain->frames.push_back(other);
    timeline->layers = {folder, inside, plain};
    return timeline;
}

} // namespace

TEST(layer_icons_follow_roles_even_when_names_and_base_types_match)
{
    fla::Timeline timeline(nullptr);
    fla::Layer plain(&timeline);
    plain.name = "Camera";
    CHECK(layerRole(plain) == LayerRole::Artwork);
    plain.otherLayerType = "camera";
    CHECK(layerRole(plain) == LayerRole::Camera);

    std::unique_ptr<fla::Layer> camera(fla::camera::newCameraLayer(timeline, 12, 640, 480));
    camera->name = "Shot";
    CHECK(layerRole(*camera) == LayerRole::Camera);
    std::unique_ptr<fla::Layer> notes(fla::review::newNotesLayer(timeline));
    CHECK(layerRole(*notes) == LayerRole::Notes);
    std::unique_ptr<fla::Layer> effect(fla::effects::newEffectLayer(timeline, plain, {}));
    CHECK(layerRole(*effect) == LayerRole::Effect);

    fla::Layer parent(&timeline), child(&timeline);
    child.parentLayer = &parent;
    parent.layerType = fla::Layer::Type::Folder;
    CHECK(layerRole(parent) == LayerRole::Folder && layerRole(child) == LayerRole::Artwork);
    parent.layerType = fla::Layer::Type::Guide;
    CHECK(layerRole(parent) == LayerRole::Guide && layerRole(child) == LayerRole::Guided);
    parent.layerType = fla::Layer::Type::Mask;
    CHECK(layerRole(parent) == LayerRole::Mask && layerRole(child) == LayerRole::Masked);
    child.parentLayer = nullptr;
    child.layerType = fla::Layer::Type::Masked;
    CHECK(layerRole(child) == LayerRole::Masked);
}

TEST(layer_icons_update_when_artwork_or_compositing_changes)
{
    fla::Layer layer(nullptr);
    auto* frame = new fla::Frame(&layer);
    layer.frames.push_back(frame);
    frame->name = "Launch";
    CHECK(layerRole(layer) == LayerRole::Labels);
    frame->extraAttributes.emplace_back("soundName", "Score.wav");
    CHECK(layerRole(layer) == LayerRole::Sound);
    auto* drawing = new fla::Frame(&layer);
    layer.frames.push_back(drawing);
    drawing->elements.push_back(new fla::Shape(drawing));
    CHECK(layerRole(layer) == LayerRole::Artwork);
    layer.extraAttributes.emplace_back("phoenixLineArt", "Ink");
    CHECK(layerRole(layer) == LayerRole::ColorArt);
    layer.extraAttributes = fla::compositing::withMatte(layer, fla::compositing::Matte::Alpha);
    CHECK(layerRole(layer) == LayerRole::Matte);
    layer.extraAttributes = fla::compositing::withAdjustment(layer, true);
    CHECK(layerRole(layer) == LayerRole::Adjustment);
}

TEST(new_layer_spans_the_longest_layer_and_takes_the_next_name)
{
    std::unique_ptr<fla::Timeline> timeline = timelineWithFolder();
    std::unique_ptr<fla::Layer> layer(fla::newLayerFor(*timeline, false));
    CHECK(layer->name == "Layer_3");
    CHECK(layer->frames.size() == 1);
    CHECK(layer->frames.size() == 1 && layer->frames[0]->duration == 12);
    std::unique_ptr<fla::Layer> folder(fla::newLayerFor(*timeline, true));
    CHECK(folder->name == "Folder_2");
    CHECK(folder->frames.empty());
}

TEST(adding_a_layer_renumbers_folder_links_and_makes_it_current)
{
    std::unique_ptr<fla::Timeline> timeline = timelineWithFolder();
    fla::CommandStack stack;
    fla::Layer* added = fla::newLayerFor(*timeline, false);
    stack.push(fla::CommandPtr(new fla::AddLayerCommand(timeline.get(), 0, added, "New Layer")));

    CHECK(timeline->layers.size() == 4);
    CHECK(timeline->layers[0] == added);
    CHECK(added->selected);
    CHECK(!timeline->layers[3]->selected);
    // The layer inside the folder still points at the folder, now at 1.
    CHECK(timeline->layers[2]->parentLayerIndex == 1);

    stack.undo();
    CHECK(timeline->layers.size() == 3);
    CHECK(timeline->layers[1]->parentLayerIndex == 0);
    CHECK(timeline->layers[2]->selected);

    stack.redo();
    CHECK(timeline->layers.size() == 4 && timeline->layers[0] == added);
}

TEST(removing_a_folder_takes_its_layers_and_undo_puts_them_back)
{
    std::unique_ptr<fla::Timeline> timeline = timelineWithFolder();
    fla::Layer* folder = timeline->layers[0];
    fla::Layer* inside = timeline->layers[1];
    fla::CommandStack stack;

    const std::vector<int> going = fla::RemoveLayerCommand::affectedIndices(*timeline, 0);
    CHECK(going.size() == 2 && going[0] == 0 && going[1] == 1);

    stack.push(fla::CommandPtr(new fla::RemoveLayerCommand(timeline.get(), 0, "Delete Layer")));
    CHECK(timeline->layers.size() == 1);
    CHECK(timeline->layers[0]->name == "Layer_2");
    CHECK(timeline->layers[0]->parentLayerIndex == -1);

    stack.undo();
    CHECK(timeline->layers.size() == 3);
    CHECK(timeline->layers[0] == folder && timeline->layers[1] == inside);
    CHECK(inside->parentLayerIndex == 0 && inside->parentLayer == folder);
}

TEST(removing_the_current_layer_makes_a_neighbor_current)
{
    std::unique_ptr<fla::Timeline> timeline = timelineWithFolder();
    fla::CommandStack stack;
    stack.push(fla::CommandPtr(new fla::RemoveLayerCommand(timeline.get(), 2, "Delete Layer")));
    CHECK(timeline->layers.size() == 2);
    // The folder cannot be current, so the layer inside it is.
    CHECK(timeline->layers[1]->selected);
    stack.undo();
    CHECK(timeline->layers.size() == 3 && timeline->layers[2]->selected && !timeline->layers[1]->selected);
}

TEST(a_locked_folder_locks_the_layers_in_it)
{
    fla::Layer folder(nullptr);
    folder.layerType = fla::Layer::Type::Folder;
    fla::Layer inner(nullptr);
    inner.parentLayer = &folder;
    fla::Layer deeper(nullptr);
    deeper.parentLayer = &inner;
    CHECK(!deeper.isLocked());
    folder.locked = true;
    CHECK(inner.isLocked());
    // Only folders pass their lock on.
    CHECK(!deeper.isLocked());
    inner.layerType = fla::Layer::Type::Folder;
    CHECK(deeper.isLocked());
}

TEST(a_hidden_folder_does_not_hide_layers_that_show)
{
    // Hiding a folder hides each layer in it; a file whose folder alone is
    // hidden shows what is inside.
    fla::Layer folder(nullptr);
    folder.layerType = fla::Layer::Type::Folder;
    folder.visible = false;
    fla::Layer inner(nullptr);
    inner.parentLayer = &folder;
    CHECK(!folder.isVisible());
    CHECK(inner.isVisible());
    inner.visible = false;
    CHECK(!inner.isVisible());
}

namespace {

/// A timeline of layers named by the letters given, top first, none linked.
std::unique_ptr<fla::Timeline> lettered(const char* names)
{
    std::unique_ptr<fla::Timeline> timeline(new fla::Timeline(nullptr));
    for (const char* c = names; *c; ++c)
    {
        fla::Layer* layer = new fla::Layer(timeline.get());
        layer->name = std::string(1, *c);
        timeline->layers.push_back(layer);
    }
    return timeline;
}

std::string order(const fla::Timeline& timeline)
{
    std::string names;
    for (const fla::Layer* layer : timeline.layers)
        names += layer->name;
    return names;
}

fla::Layer* named(const fla::Timeline& timeline, char name)
{
    for (fla::Layer* layer : timeline.layers)
    {
        if (layer->name[0] == name)
            return layer;
    }
    return nullptr;
}

} // namespace

TEST(moving_a_folder_takes_its_layers_and_undoes_in_one_step)
{
    std::unique_ptr<fla::Timeline> timeline = lettered("FabC");
    fla::Layer* folder = named(*timeline, 'F');
    folder->layerType = fla::Layer::Type::Folder;
    named(*timeline, 'a')->parentLayer = folder;
    named(*timeline, 'b')->parentLayer = folder;

    fla::LayerSnapshot after = fla::snapshotLayers(*timeline);
    // To the bottom, under nothing: its layers go with it.
    CHECK(fla::layers::moveLayer(after, folder, nullptr, nullptr));
    fla::CommandStack stack;
    stack.push(fla::CommandPtr(new fla::LayerEditCommand(timeline.get(), fla::snapshotLayers(*timeline), after, "Move Layer")));
    CHECK(order(*timeline) == "CFab");
    CHECK(named(*timeline, 'a')->parentLayerIndex == 1);
    stack.undo();
    CHECK(order(*timeline) == "FabC");
    CHECK(named(*timeline, 'b')->parentLayerIndex == 0);

    // A layer into a folder, and a folder never into itself.
    after = fla::snapshotLayers(*timeline);
    CHECK(fla::layers::moveLayer(after, named(*timeline, 'C'), named(*timeline, 'a'), folder));
    CHECK(!fla::layers::moveLayer(after, folder, nullptr, named(*timeline, 'a')));
    fla::LayerEditCommand::apply(*timeline, after);
    CHECK(order(*timeline) == "FCab" && named(*timeline, 'C')->parentLayer == folder);
}

TEST(a_layer_becomes_masked_under_the_mask_above_and_a_mask_lets_go)
{
    std::unique_ptr<fla::Timeline> timeline = lettered("MxY");
    fla::Layer* mask = named(*timeline, 'M');
    fla::LayerSnapshot after = fla::snapshotLayers(*timeline);
    // No mask above yet.
    CHECK(!fla::layers::setKind(after, named(*timeline, 'Y'), fla::layers::Kind::Masked));
    CHECK(fla::layers::setKind(after, mask, fla::layers::Kind::Mask));
    CHECK(fla::layers::setKind(after, named(*timeline, 'Y'), fla::layers::Kind::Masked));
    fla::LayerEditCommand::apply(*timeline, after);
    // Y moves up to sit right under the mask, ahead of the plain layer x.
    CHECK(order(*timeline) == "MYx");
    CHECK(named(*timeline, 'Y')->layerType == fla::Layer::Type::Masked);
    CHECK(named(*timeline, 'Y')->parentLayer == mask);
    CHECK(fla::layers::kindOf(after, named(*timeline, 'Y')) == fla::layers::Kind::Masked);

    // The mask goes back to normal and its layer with it.
    after = fla::snapshotLayers(*timeline);
    CHECK(fla::layers::setKind(after, mask, fla::layers::Kind::Normal));
    fla::LayerEditCommand::apply(*timeline, after);
    CHECK(named(*timeline, 'Y')->parentLayer == nullptr);
    CHECK(named(*timeline, 'Y')->layerType == fla::Layer::Type::Normal);
}

TEST(a_layer_just_below_a_guide_goes_under_it_without_changing_place)
{
    std::unique_ptr<fla::Timeline> timeline = lettered("GtX");
    fla::Layer* guide = named(*timeline, 'G');
    guide->layerType = fla::Layer::Type::Guide;
    fla::LayerSnapshot after = fla::snapshotLayers(*timeline);
    CHECK(fla::layers::moveLayer(after, named(*timeline, 't'), named(*timeline, 'X'), guide));
    fla::LayerEditCommand::apply(*timeline, after);
    CHECK(order(*timeline) == "GtX");
    CHECK(named(*timeline, 't')->parentLayer == guide);
    CHECK(named(*timeline, 'X')->parentLayer == nullptr);
    CHECK(fla::layers::kindOf(after, named(*timeline, 't')) == fla::layers::Kind::Guided);
}

#include "../src/edit/camera.h"

TEST(multiplane_camera_pans_near_layers_more_than_far)
{
    fla::Timeline timeline(nullptr);
    fla::Layer* camera = fla::camera::newCameraLayer(timeline, 10, 400.0, 300.0);
    timeline.layers.push_back(camera);
    CHECK(fla::camera::isCamera(*camera) && fla::camera::cameraOf(timeline) == camera);
    CHECK(camera->layerType == fla::Layer::Type::Guide);

    // At rest every depth shows as drawn.
    fla::camera::State state = fla::camera::stateAt(timeline, 3, 400.0, 300.0);
    CHECK(state.x == 200.0 && state.y == 150.0 && state.zoom == 100.0);
    fla::Transform t;
    CHECK(fla::camera::view(state, 3000.0, 400.0, 300.0, t));
    CHECK(std::fabs(t.m11 - 1.0) < 1e-9 && std::fabs(t.tx) < 1e-9 && std::fabs(t.ty) < 1e-9);

    // Panning 100 px right moves the stage plane 100 px left, a layer a
    // focal length behind half that.
    state.x += 100.0;
    CHECK(fla::camera::view(state, 0.0, 400.0, 300.0, t) && std::fabs(t.tx + 100.0) < 1e-9);
    CHECK(fla::camera::view(state, fla::camera::kFocal, 400.0, 300.0, t) && std::fabs(t.tx + 50.0) < 1e-9);

    // At 200% the stage plane doubles; a far layer grows less.
    state.x = 200.0;
    state.zoom = 200.0;
    CHECK(fla::camera::view(state, 0.0, 400.0, 300.0, t) && std::fabs(t.m11 - 2.0) < 1e-9);
    CHECK(fla::camera::view(state, fla::camera::kFocal, 400.0, 300.0, t) && t.m11 > 1.0 && t.m11 < 2.0);
    // A layer the camera has moved past is not seen.
    CHECK(!fla::camera::view(state, -600.0, 400.0, 300.0, t));

    // Keyframes tween.
    fla::Frame* first = camera->frames.front();
    first->duration = 5;
    first->tweenType = fla::TweenType::Motion;
    fla::Frame* second = new fla::Frame(camera);
    second->index = 5;
    second->duration = 5;
    fla::camera::State moved;
    moved.x = 300.0;
    moved.y = 150.0;
    moved.zoom = 400.0;
    fla::camera::set(second->extraAttributes, moved);
    camera->frames.push_back(second);
    const fla::camera::State half = fla::camera::stateAt(timeline, 2, 400.0, 300.0);
    CHECK(half.x > 200.0 && half.x < 300.0);
    CHECK(std::fabs(fla::camera::stateAt(timeline, 7, 400.0, 300.0).zoom - 400.0) < 1e-9);

    // The color effect is kept only where it is not at rest, and tweens.
    CHECK(fla::camera::stateAt(timeline, 2, 400.0, 300.0).color.isIdentity());
    moved.color.brightness = -1.0;
    moved.color.tintMultiplier = 0.5;
    moved.color.tintColor[0] = 255;
    moved.color.alphaMultiplier = 0.25;
    moved.color.redOffset = 40;
    fla::camera::set(second->extraAttributes, moved);
    const fla::ColorTransform kept = fla::camera::stateOf(*second, 400.0, 300.0).color;
    CHECK(kept.brightness == -1.0 && kept.tintMultiplier == 0.5 && kept.tintColor[0] == 255 &&
          kept.tintColor[1] == 0 && kept.alphaMultiplier == 0.25 && kept.redOffset == 40);
    const fla::ColorTransform between = fla::camera::stateAt(timeline, 2, 400.0, 300.0).color;
    CHECK(between.brightness < 0.0 && between.brightness > -1.0);
    CHECK(between.alphaMultiplier > 0.25 && between.alphaMultiplier < 1.0);
    moved.color = fla::ColorTransform();
    fla::camera::set(second->extraAttributes, moved);
    CHECK(second->extraAttributes.size() == 4);

    fla::Layer layer(nullptr);
    fla::camera::setDepth(layer.extraAttributes, 250.0);
    CHECK(fla::camera::depthOf(layer) == 250.0);
    fla::camera::setDepth(layer.extraAttributes, 0.0);
    CHECK(layer.extraAttributes.empty());
}

TEST(layers_copy_with_their_folders_and_rigs_and_fade)
{
    std::unique_ptr<fla::Timeline> timeline = timelineWithFolder();
    // The folder picked takes its layer along.
    CHECK((fla::layers::withContents(*timeline, {0}) == std::vector<int>{0, 1}));
    CHECK((fla::layers::withContents(*timeline, {2, 1}) == std::vector<int>{1, 2}));

    // A parenting rig: Layer_2 follows Layer_1.
    timeline->layers[1]->extraAttributes.emplace_back("layerRiggingIndex", "0");
    timeline->layers[2]->extraAttributes.emplace_back("layerRiggingIndex", "1");
    timeline->layers[2]->frames[0]->extraAttributes.emplace_back("parentLayerIndex", "0");

    std::vector<fla::Layer*> copies = fla::layers::cloneLayers(
        {timeline->layers[0], timeline->layers[1], timeline->layers[2]}, *timeline);
    CHECK(copies.size() == 3);
    CHECK(copies[1]->parentLayer == copies[0] && copies[2]->parentLayer == nullptr);
    CHECK(copies[1]->frames.size() == 1 && copies[1]->frames[0] != timeline->layers[1]->frames[0]);
    CHECK(copies[1]->frames[0]->duration == 12 && copies[1]->frames[0]->parent == copies[1]);
    // New rigs, after the timeline's, and the child follows the copied parent.
    CHECK(copies[1]->extraAttributes.back().second == "2" && copies[2]->extraAttributes.back().second == "3");
    CHECK(copies[2]->frames[0]->extraAttributes.back().second == "2");
    for (fla::Layer* copy : copies)
        delete copy;

    // Copied alone, the child still follows the original parent.
    std::vector<fla::Layer*> alone = fla::layers::cloneLayers({timeline->layers[2]}, *timeline);
    CHECK(alone[0]->frames[0]->extraAttributes.back().second == "0");
    delete alone[0];

    fla::Layer& layer = *timeline->layers[2];
    CHECK(fla::layers::transparencyOf(layer) == 0);
    layer.extraAttributes = fla::layers::withTransparency(layer, 40);
    CHECK(fla::layers::transparencyOf(layer) == 40);
    layer.extraAttributes = fla::layers::withTransparency(layer, 0);
    CHECK(fla::layers::transparencyOf(layer) == 0 && layer.extraAttributes.size() == 1);
}

TEST(layer_parents_in_a_circle_do_not_hang)
{
    // A damaged file: a mask under a guide that is under the mask. Finding
    // the folder they are in goes round the circle a bounded number of times.
    std::unique_ptr<fla::Timeline> timeline(new fla::Timeline(nullptr));
    fla::Layer* mask = new fla::Layer(timeline.get());
    mask->layerType = fla::Layer::Type::Mask;
    fla::Layer* guide = new fla::Layer(timeline.get());
    guide->layerType = fla::Layer::Type::Guide;
    mask->parentLayer = guide;
    guide->parentLayer = mask;
    timeline->layers = {mask, guide};
    fla::LayerSnapshot snapshot = fla::snapshotLayers(*timeline);
    fla::layers::setKind(snapshot, mask, fla::layers::Kind::Normal);
    fla::layers::setKind(snapshot, guide, fla::layers::Kind::Masked);
    CHECK(snapshot.size() == 2);
}

namespace {

/// A parent's transform built as translate * rotate * skew * scale * flip,
/// the skew a slant of y along x, the flip a mirror across the y axis.
fla::Transform parentMatrix(double degrees, double sx, double sy, double slant, bool flip, double tx = 0.0,
    double ty = 0.0)
{
    const double r = degrees * 3.14159265358979323846 / 180.0;
    const double cosine = std::cos(r);
    const double sine = std::sin(r);
    const double f = flip ? -1.0 : 1.0;
    return fla::Transform(f * sx * cosine, f * sx * sine, slant * sy * cosine - sy * sine,
        slant * sy * sine + sy * cosine, tx, ty);
}

void checkSame(const fla::Transform& a, const fla::Transform& b)
{
    CHECK_NEAR(a.m11, b.m11);
    CHECK_NEAR(a.m12, b.m12);
    CHECK_NEAR(a.m21, b.m21);
    CHECK_NEAR(a.m22, b.m22);
    CHECK_NEAR(a.tx, b.tx);
    CHECK_NEAR(a.ty, b.ty);
}

fla::layers::ParentPropagation follows(bool scale, bool skew, bool flip)
{
    fla::layers::ParentPropagation propagation;
    propagation.scale = scale;
    propagation.skew = skew;
    propagation.flip = flip;
    return propagation;
}

} // namespace

TEST(parent_propagation_settings_round_trip)
{
    fla::Layer layer(nullptr);
    layer.extraAttributes = {{"layerRiggingIndex", "0"}};
    CHECK(fla::layers::propagationOf(layer).all());
    layer.extraAttributes = fla::layers::withPropagation(layer.extraAttributes, follows(false, true, false));
    const fla::layers::ParentPropagation read = fla::layers::propagationOf(layer);
    CHECK(!read.scale && read.skew && !read.flip);
    CHECK(layer.extraAttributes.size() == 3 && layer.extraAttributes[1].first == "phoenixParentScale");
    // Everything followed again writes nothing.
    layer.extraAttributes = fla::layers::withPropagation(layer.extraAttributes, follows(true, true, true));
    CHECK(layer.extraAttributes.size() == 1 && fla::layers::propagationOf(layer).all());
}

TEST(parent_propagation_leaves_out_what_is_off)
{
    const fla::Transform full = parentMatrix(30.0, 2.0, 3.0, 0.5, true, 40.0, -7.0);

    // Everything followed: the parent's transform exactly.
    checkSame(fla::layers::propagatedTransform(full, follows(true, true, true)), full);
    // Each part left out on its own, the rest kept.
    checkSame(fla::layers::propagatedTransform(full, follows(false, true, true)),
        parentMatrix(30.0, 1.0, 1.0, 0.5, true, 40.0, -7.0));
    checkSame(fla::layers::propagatedTransform(full, follows(true, false, true)),
        parentMatrix(30.0, 2.0, 3.0, 0.0, true, 40.0, -7.0));
    checkSame(fla::layers::propagatedTransform(full, follows(true, true, false)),
        parentMatrix(30.0, 2.0, 3.0, 0.5, false, 40.0, -7.0));
    // Only position and rotation.
    checkSame(fla::layers::propagatedTransform(full, follows(false, false, false)),
        parentMatrix(30.0, 1.0, 1.0, 0.0, false, 40.0, -7.0));

    // A parent with no flip is the same with flips left out.
    const fla::Transform plain = parentMatrix(-120.0, 0.5, 1.5, -0.25, false, 3.0, 4.0);
    checkSame(fla::layers::propagatedTransform(plain, follows(true, true, false)), plain);
    // Nor one of scale 1 with scale left out.
    const fla::Transform unscaled = parentMatrix(75.0, 1.0, 1.0, 0.3, true);
    checkSame(fla::layers::propagatedTransform(unscaled, follows(false, true, true)), unscaled);

    // Flipped top to bottom: a side to side flip turned half round, so with
    // flips left out the child still turns half round.
    checkSame(fla::layers::propagatedTransform(fla::Transform(1.0, 0.0, 0.0, -1.0, 0.0, 0.0),
                  follows(true, true, false)),
        fla::Transform(-1.0, 0.0, 0.0, -1.0, 0.0, 0.0));
    // A collapsed parent is left as it is.
    const fla::Transform collapsed(0.0, 0.0, 0.0, 0.0, 5.0, 6.0);
    checkSame(fla::layers::propagatedTransform(collapsed, follows(false, false, false)), collapsed);
}

TEST(a_child_of_an_animate_rig_turns_with_its_parent_but_keeps_its_size)
{
    // template_bike_girl.fla, frame 1: the upper arm, flipped and at half
    // size, keyed with the rotation its forearm turns with.
    fla::Frame keyed(nullptr);
    keyed.extraAttributes = {{"rigPropagationMatrix", R"({"a":-54656,"b":35983,"c":-35983,"d":-54656,"tx":0,"ty":0})"}};
    fla::Transform turn;
    CHECK(fla::layers::rigPropagationOf(keyed, turn));
    CHECK_NEAR(turn.m11, -54656.0 / 65536.0);
    CHECK_NEAR(turn.m21, -35983.0 / 65536.0);
    CHECK(!fla::layers::rigPropagationOf(fla::Frame(nullptr), turn));

    const fla::Transform upperArm(-0.41082763671875, 0.271484375, 0.305877685546875, 0.46282958984375, 834.0, 329.95);
    const fla::Transform forearm(-0.351516723632812, 0.34588623046875, -0.34588623046875, -0.351516723632812, 0.6, 199.75);
    const fla::Point elbow(0.1, 0.5);
    const fla::Transform after = fla::layers::riggedTransform(upperArm, turn, forearm, elbow);
    // The forearm as shown: forearm, then what parenting adds.
    const auto map = [](const fla::Transform& t, double x, double y) {
        return std::make_pair(t.m11 * x + t.m21 * y + t.tx, t.m12 * x + t.m22 * y + t.ty);
    };
    const auto [x0, y0] = map(after, forearm.tx, forearm.ty);
    const auto [x1, y1] = map(after, forearm.m11 + forearm.tx, forearm.m12 + forearm.ty);
    const auto [x2, y2] = map(after, forearm.m21 + forearm.tx, forearm.m22 + forearm.ty);
    const double a = x1 - x0, b = y1 - y0, c = x2 - x0, d = y2 - y0;
    // Its own size (as near as the stored turn, 0.998, keeps it), not the
    // parent's half of it, and not flipped.
    CHECK_NEAR(std::hypot(a, b), std::hypot(forearm.m11, forearm.m12) * std::hypot(turn.m11, turn.m12));
    CHECK(a * d - b * c > 0.0);
    // Turned by the parent's rotation.
    const double turned = std::atan2(b, a) - std::atan2(forearm.m12, forearm.m11) - std::atan2(upperArm.m12, upperArm.m11);
    CHECK_NEAR(std::remainder(turned, 4.0 * std::acos(0.0)), 0.0);
    // And its elbow where the whole upper arm puts it.
    const auto [ex, ey] = map(forearm, elbow.x, elbow.y);
    const auto [wx, wy] = map(upperArm, ex, ey);
    const auto [sx, sy] = map(after, ex, ey);
    CHECK_NEAR(sx, wx);
    CHECK_NEAR(sy, wy);
}

TEST(layer_properties_edit_undoes_layer_settings)
{
    std::unique_ptr<fla::Timeline> timeline(new fla::Timeline(nullptr));
    fla::Layer* layer = new fla::Layer(timeline.get());
    timeline->layers = {layer};
    fla::LayerSnapshot after = fla::snapshotLayers(*timeline);
    after[0].extraAttributes = fla::layers::withPropagation(after[0].extraAttributes, follows(true, false, true));
    fla::CommandStack stack;
    stack.push(fla::CommandPtr(new fla::LayerEditCommand(timeline.get(), fla::snapshotLayers(*timeline), after,
        "Layer Properties")));
    CHECK(!fla::layers::propagationOf(*layer).skew);
    stack.undo();
    CHECK(fla::layers::propagationOf(*layer).all() && layer->extraAttributes.empty());
    stack.redo();
    CHECK(!fla::layers::propagationOf(*layer).skew);
}

TEST(camera_matches_tracked_translation_turn_and_zoom)
{
    fla::camera::State camera;
    const fla::Transform match(0, 2, -2, 0, 42, 58);
    CHECK(fla::camera::matchView(match, 1280, 720, camera));
    fla::Transform actual;
    CHECK(fla::camera::view(camera, 0, 1280, 720, actual));
    CHECK_NEAR(actual.tx, match.tx);
    CHECK_NEAR(actual.ty, match.ty);
    CHECK_NEAR(actual.m12, match.m12);
    CHECK_NEAR(actual.m21, match.m21);
    CHECK(!fla::camera::matchView(fla::Transform(1, 0, 0, -1, 0, 0), 1280, 720, camera));
}
