#include "test_util.h"

#include "../src/data/document.h"
#include "../src/data/fla_document.h"
#include "../src/data/frame.h"
#include "../src/data/layer.h"
#include "../src/data/timeline.h"
#include "../src/edit/command_stack.h"
#include "../src/edit/layer_commands.h"
#include "../src/edit/layer_references.h"
#include "../src/edit/phoenix_features.h"
#include "../src/edit/scene3d.h"
#include "../src/edit/timeline_edit.h"
#include "../src/parser/fla_parser.h"
#include "../src/phx/phx_document.h"
#include "../src/writer/fla_writer.h"
#include "../src/writer/xfl_content.h"

#include <cmath>
#include <filesystem>
#include <memory>

namespace {

namespace fs = std::filesystem;
namespace scene3d = fla::scene3d;
using namespace painted3d;

#define CLOSE(a, b, by) CHECK(std::fabs((a) - (b)) <= (by))

/// A box of two objects, one on the other.
Model boxes()
{
    Model model;
    model.materials.push_back({"clay", {0.8f, 0.4f, 0.2f}});
    const auto box = [&model](const char* name, Vec3 low, Vec3 high) {
        Part part;
        part.name = name;
        part.firstTriangle = static_cast<uint32_t>(model.triangles.size());
        part.triangleCount = 12;
        const uint32_t base = static_cast<uint32_t>(model.positions.size());
        for (int i = 0; i < 8; ++i)
            model.positions.push_back({i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z});
        static const uint32_t quads[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
        const uint32_t index = static_cast<uint32_t>(model.parts.size());
        for (const auto& q : quads)
        {
            model.triangles.push_back({base + q[0], base + q[1], base + q[2], 0, index});
            model.triangles.push_back({base + q[0], base + q[2], base + q[3], 0, index});
        }
        model.parts.push_back(part);
    };
    box("ground", {-4.0, -0.5, -4.0}, {4.0, 0.0, 4.0});
    box("house", {-1.0, 0.0, -1.0}, {1.0, 2.0, 1.0});
    model.prepare();
    return model;
}

struct Made
{
    std::unique_ptr<fla::FLADocument> fla = std::make_unique<fla::FLADocument>(nullptr);
    fla::Document* document = nullptr;
    fla::Timeline* timeline = nullptr;
    fla::Layer* layer = nullptr;
    scene3d::ScenePtr scene;
    fla::CommandStack stack;

    Made()
    {
        document = new fla::Document(fla.get());
        fla->document = document;
        document->width = 320;
        document->height = 180;
        timeline = new fla::Timeline(document);
        timeline->name = "Scene 1";
        document->timelines.push_back(timeline);
        std::string error;
        scene = scene3d::make(*document, boxes(), {}, error);
        if (!scene)
            return;
        layer = scene3d::newSceneLayer(*timeline, *scene, 24);
        stack.beginMacro("Add 3D Scene");
        stack.push(fla::CommandPtr(new scene3d::AddSceneCommand(document, scene)));
        stack.push(fla::CommandPtr(new fla::AddLayerCommand(timeline, 0, layer, "Add 3D Scene")));
        stack.endMacro();
    }
    /// A stroke across the picture, as the painting window makes one.
    void paint(double y)
    {
        const Camera view = scene3d::shotAt(*layer, 0).camera(320, 180);
        fla::BrushSample sample;
        sample.pressure = 1.0;
        sample.x = 140.0;
        sample.y = y;
        if (!scene->painting.begin(view, HandBrush(), sample))
            return;
        for (int i = 1; i <= 10; ++i)
        {
            sample.x = 140.0 + i * 4.0;
            sample.time = i * 8.0;
            scene->painting.extend(sample);
        }
        const size_t first = scene->painting.strokeStart();
        scene->painting.finish();
        scene->changed(first);
        stack.push(fla::CommandPtr(new scene3d::PaintSceneCommand(document, scene, "Paint 3D")));
        stack.breakMergeChain();
    }
    fla::Frame* key(int at, const scene3d::Shot& shot, bool tween = true)
    {
        fla::Frame* frame = fla::timeline::insertKeyframe(*layer, at, false);
        scene3d::setShot(frame->extraAttributes, shot);
        frame->tweenType = tween ? fla::TweenType::Motion : fla::TweenType::None;
        return frame;
    }
};

scene3d::Shot shot(double x, double distance, double turn)
{
    scene3d::Shot made;
    made.target = {x, 1.0, 0.0};
    made.distance = distance;
    made.turn = turn;
    return made;
}

fs::path folder()
{
    const fs::path at = fs::temp_directory_path() / "phoenix_scene3d_tests";
    fs::create_directories(at);
    return at;
}

bool has(const fla::Document& document, const std::string& ending)
{
    for (const auto& file : document.extraFiles)
        if (file.first.size() >= ending.size() && file.first.compare(file.first.size() - ending.size(), ending.size(), ending) == 0)
            return true;
    return false;
}

bool same(const std::vector<SurfaceStroke>& a, const std::vector<SurfaceStroke>& b)
{
    return !a.empty() && encodePainting(a, 1) == encodePainting(b, 1);
}

} // namespace

TEST(scene3d_camera_attributes_round_trip)
{
    scene3d::Shot made = shot(1.25, 12.5, 400.0);
    made.rise = -12.0;
    made.roll = 5.5;
    made.fov = 60.0;
    fla::Frame frame(nullptr);
    CHECK(!scene3d::keyed(frame));
    scene3d::setShot(frame.extraAttributes, made);
    scene3d::setShot(frame.extraAttributes, made);
    CHECK(frame.extraAttributes.size() == 1);
    CHECK(scene3d::keyed(frame));
    CHECK(scene3d::shotOf(frame) == made);

    fla::Layer layer(nullptr);
    RenderSettings air;
    CHECK(scene3d::airOf(layer).hazeHalf == 0.0);
    air.haze = {1.0f, 0.0f, 0.2f};
    air.hazeHalf = 35.0;
    scene3d::setAir(layer.extraAttributes, air);
    CHECK(scene3d::airOf(layer).hazeHalf == 35.0);
    CLOSE(scene3d::airOf(layer).haze.b, 0.2, 1e-6);

    const size_t held = layer.extraAttributes.size();
    for (const scene3d::ModelLook look : {scene3d::ModelLook::Drawn, scene3d::ModelLook::Materials, scene3d::ModelLook::Plain})
    {
        scene3d::setLook(layer.extraAttributes, look);
        CHECK(scene3d::lookOf(layer) == look);
    }
    CHECK(layer.extraAttributes.size() == held);
}

TEST(scene3d_camera_tweens_smoothly_through_its_keys)
{
    Made made;
    CHECK(made.scene != nullptr);
    made.key(0, shot(0.0, 10.0, 0.0));
    made.key(8, shot(4.0, 10.0, 90.0));
    made.key(16, shot(8.0, 40.0, 180.0), false);
    const auto at = [&](double frame) { return scene3d::shotAt(*made.layer, frame); };
    // On its keys, and held after the last.
    CLOSE(at(8).turn, 90.0, 1e-4);
    CLOSE(at(16).distance, 40.0, 1e-3);
    CLOSE(at(20).target.x, 8.0, 1e-4);
    // An even move stays even, and the way through a key has no corner.
    CLOSE(at(4).target.x, 2.0, 1e-4);
    CLOSE(at(8.01).turn - at(8.0).turn, at(8.0).turn - at(7.99).turn, 1e-3);
    // The distance goes by ratio, and starts from rest where it was held.
    CLOSE(at(4).distance, 10.0, 1e-3);
    CHECK(at(9).distance < 10.5);
    for (int frame = 0; frame < 16; ++frame)
        CHECK(at(frame + 1).distance >= at(frame).distance - 1e-6 && at(frame + 1).distance < 40.01);
}

TEST(scene3d_two_keys_tween_as_eased)
{
    Made made;
    made.key(0, shot(0.0, 10.0, 0.0));
    made.key(10, shot(10.0, 10.0, 720.0), false);
    CLOSE(scene3d::shotAt(*made.layer, 5).turn, 360.0, 1e-3);
    CLOSE(scene3d::shotAt(*made.layer, 3).target.x, 3.0, 1e-3);
    made.layer->frames.front()->acceleration = 100;
    CHECK(scene3d::shotAt(*made.layer, 3).target.x > 3.5);
}

TEST(scene3d_keyframe_in_a_tween_keeps_the_camera)
{
    Made made;
    made.key(0, shot(0.0, 10.0, 0.0));
    made.key(12, shot(6.0, 10.0, 60.0), false);
    const scene3d::Shot before = scene3d::shotAt(*made.layer, 5);
    fla::Frame* key = fla::timeline::insertKeyframe(*made.layer, 5, false);
    CHECK(scene3d::keyed(*key));
    CLOSE(scene3d::shotOf(*key).turn, before.turn, 1e-3);
    CHECK(key->tweenType == fla::TweenType::Motion);
    CLOSE(scene3d::shotAt(*made.layer, 9).target.x, 4.5, 1e-3);
}

TEST(scene3d_travels_and_looks_round_from_where_it_stands)
{
    const auto apart = [](const Vec3& a, const Vec3& b) { return length(a - b); };
    const auto eye = [](const scene3d::Shot& at) { return at.camera(1, 1).eye; };
    const scene3d::Shot start = shot(0.0, 10.0, 30.0);
    // Ahead by the distance is where it looked, and it still looks ahead.
    const scene3d::Shot there = start.traveled(10.0, 0.0);
    CLOSE(apart(eye(there), start.target), 0.0, 1e-9);
    CLOSE(there.distance, 10.0, 1e-9);
    CLOSE(there.turn, 30.0, 1e-9);
    CLOSE(dot(start.traveled(0.0, 3.0).target - start.target, start.target - eye(start)), 0.0, 1e-9);
    CHECK(apart(eye(start.traveled(0.0, 3.0)), eye(start)) > 2.999);

    // Tweened, a look round stays on its spot, however far off it looked.
    Made made;
    const scene3d::Shot far = shot(0.0, 500.0, 0.0);
    made.key(0, far);
    made.key(12, far.looking(120.0, 10.0), false);
    for (int frame = 0; frame <= 12; ++frame)
        CLOSE(apart(eye(scene3d::shotAt(*made.layer, frame)), eye(far)), 0.0, 0.05);
    CLOSE(scene3d::shotAt(*made.layer, 6).turn, 60.0, 1e-3);
    // And one round a point keeps looking at the point.
    made.key(12, shot(0.0, 500.0, 120.0), false);
    CLOSE(apart(scene3d::shotAt(*made.layer, 6).target, far.target), 0.0, 1e-6);

    // Slower near a wall than out in the open.
    const Model model = boxes();
    Orbit orbit = shot(0.0, 3.0, 0.0).orbit();
    orbit.rise = 0.0;
    const double open = orbit.pace(model);
    orbit.distance = 1.2;
    CHECK(orbit.pace(model) < 0.5 * open);
}

TEST(scene3d_layers_share_a_camera)
{
    Made made;
    made.layer->name = "Town";
    std::string error;
    const auto add = [&](const char* name) {
        const scene3d::ScenePtr scene = scene3d::make(*made.document, boxes(), {}, error);
        fla::Layer* layer = scene3d::newSceneLayer(*made.timeline, *scene, 24);
        layer->name = name;
        made.stack.push(fla::CommandPtr(new scene3d::AddSceneCommand(made.document, scene)));
        made.stack.push(fla::CommandPtr(new fla::AddLayerCommand(made.timeline, 0, layer, "Add 3D Scene")));
        return layer;
    };
    fla::Layer* boat = add("Boat");
    fla::Layer* bird = add("Bird");
    CHECK(scene3d::followable(*boat).size() == 2);
    CHECK(&scene3d::cameraLayer(*boat) == boat);
    scene3d::setFollowed(boat->extraAttributes, "Town");
    scene3d::setFollowed(bird->extraAttributes, "Boat");
    CHECK(&scene3d::cameraLayer(*boat) == made.layer && &scene3d::cameraLayer(*bird) == made.layer);
    // Not one that would lead back to it; and one that does is passed over.
    CHECK(scene3d::followable(*made.layer).empty());
    scene3d::setFollowed(made.layer->extraAttributes, "Bird");
    CHECK(&scene3d::cameraLayer(*boat) == boat);
    scene3d::setFollowed(made.layer->extraAttributes, "");
    CHECK(scene3d::followedBy(*made.layer).empty());

    // A new name is followed, and a layer that is gone leaves each its own.
    for (fla::CommandPtr& command : fla::layers::renameCommands(*made.timeline, *made.layer, "Village"))
        made.stack.push(std::move(command));
    CHECK(scene3d::followedBy(*boat) == "Village" && &scene3d::cameraLayer(*bird) == made.layer);
    made.stack.push(fla::CommandPtr(new fla::RemoveLayerCommand(made.timeline, 2, "Delete Layer")));
    CHECK(&scene3d::cameraLayer(*boat) == boat);
    made.stack.undo();
    CHECK(&scene3d::cameraLayer(*boat) == made.layer);
}

TEST(scene3d_turns_the_near_way_to_a_view)
{
    Orbit orbit;
    orbit.turn = -170.0;
    CLOSE(shot(0.0, 10.0, 180.0).from(orbit).turn, 190.0, 1e-9);
    orbit.turn = 10.0;
    CLOSE(shot(0.0, 10.0, 725.0).from(orbit).turn, 730.0, 1e-9);
}

TEST(scene3d_painting_is_undone_with_the_document)
{
    Made made;
    CHECK(made.scene != nullptr);
    CHECK(has(*made.document, ".model") && has(*made.document, ".paint"));
    made.paint(90.0);
    const size_t one = made.scene->painting.strokes().size();
    made.paint(110.0);
    const size_t two = made.scene->painting.strokes().size();
    CHECK(one > 0 && two > one);
    const std::vector<SurfaceStroke> painted = made.scene->painting.strokes();
    made.stack.undo();
    CHECK(made.scene->painting.strokes().size() == one);
    CHECK(made.scene->unseen <= one);
    // What a save would write follows.
    const auto stored = [&] {
        for (const auto& file : made.document->extraFiles)
            if (file.first == "bin/" + made.scene->name + ".paint")
            {
                const std::vector<uint8_t>& bytes = file.second.get();
                std::vector<SurfaceStroke> strokes;
                std::string error;
                decodePainting({reinterpret_cast<const char*>(bytes.data()), bytes.size()}, *made.scene->model, strokes, error);
                return strokes;
            }
        return std::vector<SurfaceStroke>();
    };
    CHECK(stored().size() == one);
    made.stack.redo();
    CHECK(same(made.scene->painting.strokes(), painted));
    CHECK(same(stored(), painted));
    made.stack.undo();
    made.stack.undo();
    made.stack.undo();
    CHECK(made.timeline->layers.empty());
    CHECK(!has(*made.document, ".model") && !has(*made.document, ".paint"));
    // Its name is not given to another while a redo could bring it back.
    std::string error;
    CHECK(scene3d::make(*made.document, boxes(), {}, error)->name != made.scene->name);
    made.stack.redo();
    made.stack.redo();
    made.stack.redo();
    CHECK(same(made.scene->painting.strokes(), painted));
    CHECK(scene3d::find(*made.document, *made.layer) == made.scene);
}

TEST(scene3d_is_kept_in_a_phoenix_document)
{
    Made made;
    made.key(0, shot(0.0, 10.0, 0.0));
    made.key(12, shot(6.0, 14.0, 60.0), false);
    made.paint(90.0);
    made.paint(100.0);
    const std::string path = (folder() / "scene.phx").string();
    std::string error, warning;
    CHECK(phx::save(*made.document, path, {}, error));
    bool readOnly = false;
    std::unique_ptr<fla::FLADocument> opened(phx::load(path, error, warning, readOnly));
    CHECK(opened && opened->document);
    if (!opened || !opened->document)
        return;
    const fla::Layer& layer = *opened->document->timelines[0]->layers[0];
    CHECK(scene3d::isScene(layer));
    CLOSE(scene3d::shotAt(layer, 6).turn, scene3d::shotAt(*made.layer, 6).turn, 1e-6);
    const scene3d::ScenePtr scene = scene3d::find(*opened->document, layer);
    CHECK(scene != nullptr);
    if (!scene)
        return;
    CHECK(same(scene->painting.strokes(), made.scene->painting.strokes()));
    CHECK(encodeModel(*scene->model) == encodeModel(*made.scene->model));
    CHECK(scene == scene3d::find(*opened->document, layer));

    // It draws the same.
    const Camera camera = scene3d::shotAt(layer, 6).camera(160, 90);
    std::string why;
    const Picture a = makeCpuPainter(*scene->model, scene->painting.strokes())->render(camera, {}, nullptr, {}, why);
    const Picture b = makeCpuPainter(*made.scene->model, made.scene->painting.strokes())->render(camera, {}, nullptr, {}, why);
    CHECK(!a.rgba.empty() && a.rgba == b.rgba);
    bool clear = false, covered = false;
    for (size_t i = 3; i < a.rgba.size(); i += 4)
    {
        clear = clear || a.rgba[i] == 0;
        covered = covered || a.rgba[i] == 255;
    }
    CHECK(clear && covered);

    // A scene no layer shows any more is gone once saved and read again.
    made.stack.push(fla::CommandPtr(new fla::RemoveLayerCommand(made.timeline, 0, "Delete Layer")));
    CHECK(phx::save(*made.document, path, {}, error));
    std::unique_ptr<fla::FLADocument> without(phx::load(path, error, warning, readOnly));
    CHECK(without && without->document && !has(*without->document, ".model"));
}

TEST(scene3d_stays_out_of_fla_files)
{
    Made made;
    made.paint(90.0);
    bool said = false;
    for (const std::string& lost : fla::unsupportedContent(*made.document))
        said = said || lost.find("Painted 3D") != std::string::npos;
    CHECK(said);
    CHECK(fla::features::ids(fla::features::used(*made.document)) == std::vector<std::string>{"painted-3d"});
    const std::string path = (folder() / "scene.fla").string();
    fla::FLAWriter writer;
    CHECK(writer.write(*made.document, path));
    FLAParser parser;
    std::unique_ptr<fla::FLADocument> opened(parser.parse(path));
    CHECK(opened && opened->document && opened->document->timelines[0]->layers.size() == 1);
    if (!opened || !opened->document)
        return;
    CHECK(!scene3d::isScene(*opened->document->timelines[0]->layers[0]));
    CHECK(!has(*opened->document, ".model") && !has(*opened->document, ".paint"));
    CHECK(fla::features::used(*opened->document).empty());
}

TEST(scene3d_damaged_files_are_refused)
{
    Made made;
    made.paint(90.0);
    const std::string model = encodeModel(*made.scene->model);
    const std::string paint = encodePainting(made.scene->painting.strokes(), made.scene->model->triangles.size());
    Model read;
    std::string error;
    CHECK(decodeModel(model, read, error));
    std::vector<SurfaceStroke> strokes;
    for (size_t cut = 0; cut < model.size(); cut += 7)
        CHECK(!decodeModel(std::string_view(model).substr(0, cut), read, error));
    for (size_t cut = 0; cut < paint.size(); cut += 13)
        CHECK(!decodePainting(std::string_view(paint).substr(0, cut), *made.scene->model, strokes, error));
    // Any byte changed is read or refused, never trusted past the end.
    for (size_t at = 8; at < model.size(); ++at)
    {
        std::string bent = model;
        bent[at] = static_cast<char>(0xff);
        decodeModel(bent, read, error);
    }
    // The document opens without the scene.
    for (auto& file : made.document->extraFiles)
        if (file.first == "bin/" + made.scene->name + ".model")
            file.second = std::vector<uint8_t>(10, 1);
    made.document->scenes3d.clear();
    CHECK(scene3d::find(*made.document, *made.layer) == nullptr);
}

TEST(scene3d_models_are_placed_by_the_layer)
{
    Made made;
    const Model& model = *made.scene->model;
    CHECK(scene3d::placementOf(*made.layer, model, 0) == model.items[0].home);
    Placement moved;
    moved.at = {1.5, -2.25, 3.0};
    moved.turn = 400.0;
    moved.tilt = -12.5;
    moved.lean = 3.0;
    moved.scale = 0.125;
    moved.shown = false;
    moved.clip = 2;
    moved.start = 11.0;
    moved.speed = -0.5;
    moved.loop = false;
    scene3d::setPlacement(made.layer->extraAttributes, 0, moved);
    Placement other = moved;
    other.turn = 5.0;
    scene3d::setPlacement(made.layer->extraAttributes, 10, other);
    scene3d::setPlacement(made.layer->extraAttributes, 1, other);
    scene3d::setPlacement(made.layer->extraAttributes, 0, moved);
    CHECK(scene3d::placementOf(*made.layer, model, 0) == moved);
    CHECK(scene3d::placementOf(*made.layer, model, 1) == other && scene3d::placementOf(*made.layer, model, 10) == other);
    // What makes no sense is passed over.
    for (auto& [name, value] : made.layer->extraAttributes)
        if (name == "phoenixScene3DItems")
            value = "0 1 2 3;0 nan 0 0 0 0 0 1 1 0 0 1 1;0 0 0 0 0 0 0 -1 1 0 0 1 1;;x";
    CHECK(scene3d::placementOf(*made.layer, model, 0) == model.items[0].home);
}

TEST(scene3d_clips_play_with_the_frames)
{
    Made made;
    Model model = boxes();
    auto rig = std::make_shared<Rig>();
    rig->clips.push_back({"walk", 2.0, {}});
    model.items[0].rig = rig;
    Placement place;
    place.clip = 0;
    place.start = 10.0;
    const auto time = [&](double frame) {
        scene3d::setPlacement(made.layer->extraAttributes, 0, place);
        return scene3d::poseAt(*made.layer, model, frame, 10.0)[0].time;
    };
    // Held until it begins, then round again every two seconds.
    CLOSE(time(4), 0.0, 1e-9);
    CLOSE(time(15), 0.5, 1e-9);
    CLOSE(time(35), 0.5, 1e-9);
    place.speed = 2.0;
    CLOSE(time(15), 1.0, 1e-9);
    place.loop = false;
    CLOSE(time(35), 2.0, 1e-9);
    // Backward, from its end.
    place.speed = -1.0;
    CLOSE(time(10), 2.0, 1e-9);
    CLOSE(time(15), 1.5, 1e-9);
    CLOSE(time(50), 0.0, 1e-9);
    place.loop = true;
    CLOSE(time(35), 1.5, 1e-9);
    place.clip = 7;
    CLOSE(time(35), 0.0, 1e-9);
}

TEST(scene3d_a_model_is_added_and_taken_back)
{
    Made made;
    made.paint(90.0);
    const std::vector<SurfaceStroke> painted = made.scene->painting.strokes();
    const std::string was = encodeModel(*made.scene->model);
    const auto stored = [&](const char* ending) {
        for (const auto& file : made.document->extraFiles)
            if (file.first == "bin/" + made.scene->name + ending)
                return std::string(file.second.get().begin(), file.second.get().end());
        return std::string();
    };
    // Of a size that suits the view it keeps it, and otherwise is given one.
    std::string error;
    const auto width = [&](double view) {
        const auto model = scene3d::withModel(*made.scene, boxes(), {3.0, 1.0, 2.0}, view, error);
        const Bounds box = model->bounds(model->items[1]);
        CLOSE(box.low.y, 1.0, 1e-5);
        CLOSE((box.low.x + box.high.x) * 0.5, 3.0, 1e-5);
        return box.high.x - box.low.x;
    };
    CLOSE(width(30.0), 8.0, 1e-5);
    CHECK(width(5.0) < 2.0 && width(5000.0) > 500.0);
    CHECK(!scene3d::withModel(*made.scene, Model(), {}, 10.0, error));

    const std::shared_ptr<Model> both = scene3d::withModel(*made.scene, boxes(), {3.0, 1.0, 2.0}, 30.0, error);
    made.stack.push(fla::CommandPtr(new scene3d::AddModelCommand(made.document, made.scene, both)));
    CHECK(made.scene->model == both && same(made.scene->painting.strokes(), painted));
    CHECK(stored(".model") == encodeModel(*both));
    std::vector<SurfaceStroke> strokes;
    CHECK(decodePainting(stored(".paint"), *both, strokes, error) && same(strokes, painted));
    made.paint(100.0);
    CHECK(made.scene->painting.strokes().size() > painted.size());
    made.stack.undo();
    made.stack.undo();
    CHECK(stored(".model") == was && same(made.scene->painting.strokes(), painted));
    CHECK(decodePainting(stored(".paint"), *made.scene->model, strokes, error) && same(strokes, painted));
    // And back once more, saved, with each where the layer has it.
    made.stack.redo();
    made.stack.redo();
    Placement place = both->items[1].home;
    place.turn = 45.0;
    scene3d::setPlacement(made.layer->extraAttributes, 1, place);
    const std::string path = (folder() / "models.phx").string();
    CHECK(phx::save(*made.document, path, {}, error));
    std::string warning;
    bool readOnly = false;
    std::unique_ptr<fla::FLADocument> opened(phx::load(path, error, warning, readOnly));
    CHECK(opened && opened->document);
    if (!opened || !opened->document)
        return;
    const fla::Layer& layer = *opened->document->timelines[0]->layers[0];
    const scene3d::ScenePtr scene = scene3d::find(*opened->document, layer);
    CHECK(scene && scene->model->items.size() == 2 && same(scene->painting.strokes(), made.scene->painting.strokes()));
    CHECK(scene && scene3d::placementOf(layer, *scene->model, 1) == place);
}
