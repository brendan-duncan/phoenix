#include "test_util.h"

#include "../src/data/document.h"
#include "../src/data/fla_document.h"
#include "../src/data/frame.h"
#include "../src/data/layer.h"
#include "../src/data/timeline.h"
#include "../src/edit/command_stack.h"
#include "../src/edit/function_curves.h"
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

namespace {

const fla::Frame* frameOn(const fla::Layer& layer, int index)
{
    for (const fla::Frame* frame : layer.frames)
        if (frame->index == index)
            return frame;
    return nullptr;
}

/// What the camera does over all of a layer.
std::vector<scene3d::Shot> film(const fla::Layer& layer)
{
    std::vector<scene3d::Shot> shots;
    for (int i = 0; i < 48; ++i)
        shots.push_back(scene3d::shotAt(layer, i * 0.5));
    return shots;
}

} // namespace

TEST(scene3d_models_cross_the_scene)
{
    Made made;
    const Model& model = *made.scene->model;
    fla::Layer& layer = *made.layer;
    // The camera eases from its first keyframe to its last, meanwhile.
    made.key(0, shot(0.0, 10.0, 0.0))->acceleration = -60;
    made.key(20, shot(5.0, 20.0, 90.0), false);
    const std::vector<scene3d::Shot> filmed = film(layer);
    const auto at = [&](double frame) { return scene3d::placementAt(layer, model, 0, frame); };
    const auto put = [&](int frame, double x, double turn) {
        Placement to = at(frame);
        to.at.x = x;
        to.turn = turn;
        scene3d::place(made.stack, layer, model, 0, frame, to);
    };
    const size_t steps = made.stack.index();
    // Without a keyframe it is moved for the whole layer.
    put(6, 1.0, 0.0);
    CHECK(!scene3d::modelKeyed(layer, 0) && layer.frames.size() == 2);
    CLOSE(at(0).at.x, 1.0, 1e-9);
    // With one, placing it elsewhere moves it there, in step.
    scene3d::keyModel(made.stack, layer, model, 0, 4);
    put(12, 9.0, 80.0);
    CHECK(made.stack.index() == steps + 3);
    CHECK(layer.frames.size() == 4 && !scene3d::keyed(*frameOn(layer, 4)) && !scene3d::keyed(*frameOn(layer, 12)));
    CLOSE(at(0).at.x, 1.0, 1e-6);
    CLOSE(at(8).at.x, 5.0, 1e-6);
    CLOSE(at(8).turn, 40.0, 1e-6);
    CLOSE(at(23).at.x, 9.0, 1e-6);
    CLOSE(scene3d::poseAt(layer, model, 6.0, 24.0)[0].place.at.x, 3.0, 1e-6);
    // The camera has no part in it.
    CHECK(film(layer) == filmed);
    // It goes back, turning round without going past.
    put(18, 3.0, 80.0);
    for (double frame = 4; frame <= 18; frame += 0.25)
        CHECK(at(frame).at.x <= 9.0 + 1e-6 && at(frame).at.x >= 1.0 - 1e-6);
    // Held, eased, and in hand.
    scene3d::setModelWay(made.stack, layer, 0, 4, false, 0.0);
    CLOSE(at(11).at.x, 1.0, 1e-9);
    scene3d::setModelWay(made.stack, layer, 0, 4, true, -100.0);
    CHECK(at(8).at.x > 1.0 && at(8).at.x < 4.0);
    scene3d::HeldModel held{&layer, 0, at(8)};
    held.place.at.x = 77.0;
    CLOSE(scene3d::poseAt(layer, model, 8.0, 24.0, &held)[0].place.at.x, 77.0, 1e-9);

    // The camera can be keyframed where only the model was, and goes on.
    bool fresh = false;
    const scene3d::Shot before = scene3d::shotAt(layer, 12);
    fla::Frame* both = scene3d::cameraKeyframe(made.stack, layer, 12, fresh);
    CHECK(fresh && both && scene3d::keyed(*both) && both->tweenType == fla::TweenType::Motion);
    CLOSE(scene3d::shotOf(*both).turn, before.turn, 1e-3);
    CLOSE(at(12).at.x, 9.0, 1e-6);
    scene3d::cameraKeyframe(made.stack, layer, 12, fresh);
    CHECK(!fresh);
    made.stack.undo();
    CHECK(film(layer) == filmed);
    // A keyframe put in by hand leaves the model on its way.
    const double there = at(15).at.x;
    fla::Frame* plain = fla::timeline::insertKeyframe(layer, 14, false);
    CHECK(scene3d::keyed(*plain) && plain->tweenType == fla::TweenType::Motion);
    CLOSE(at(15).at.x, there, 1e-9);
}

TEST(scene3d_models_face_their_way)
{
    Made made;
    const Model& model = *made.scene->model;
    fla::Layer& layer = *made.layer;
    const auto put = [&](int frame, double x, double z) {
        Placement to = scene3d::placementAt(layer, model, 0, frame);
        to.at = {x, 0.0, z};
        scene3d::place(made.stack, layer, model, 0, frame, to);
    };
    const auto turn = [&](double frame) { return scene3d::poseAt(layer, model, frame, 24.0)[0].place.turn; };
    scene3d::setFacesItsWay(layer.extraAttributes, 0, true);
    CLOSE(turn(3), 0.0, 1e-9);
    scene3d::keyModel(made.stack, layer, model, 0, 4);
    // Said of the layer as well, what it is told keeps to itself.
    Placement home = scene3d::placementOf(layer, model, 0);
    home.speed = 2.0;
    scene3d::setPlacement(layer.extraAttributes, 0, home);
    CHECK(scene3d::facesItsWay(layer, 0) && scene3d::placementOf(layer, model, 0) == home);
    CLOSE(turn(3), 0.0, 1e-9);
    // Off along x: its front, z, a quarter round. Also before and after.
    put(10, 6.0, 0.0);
    for (const double frame : {0.0, 4.0, 7.0, 10.0, 20.0})
        CLOSE(turn(frame), 90.0, 1e-6);
    // An ease that starts from rest has it face so all the same.
    scene3d::setModelWay(made.stack, layer, 0, 4, true, -100.0);
    CLOSE(turn(4), 90.0, 1e-6);
    scene3d::setModelWay(made.stack, layer, 0, 4, true, 0.0);
    // Round a bend by degrees, and to a stand facing as it came.
    put(16, 6.0, 6.0);
    CLOSE(turn(20), 0.0, 1.0);
    for (double frame = 4.0; frame < 16.0; frame += 0.5)
        CHECK(turn(frame + 0.5) <= turn(frame) + 1e-6);
    // Its own turn is added, and where it stands is said without.
    Placement to = scene3d::placementAt(layer, model, 0, 4);
    CLOSE(to.turn, 0.0, 1e-9);
    to.turn = 15.0;
    scene3d::place(made.stack, layer, model, 0, 4, to);
    CHECK(turn(4) > 100.0);
    // Without its keyframes it stands turned as it was, until that is undone.
    const double was = turn(7);
    scene3d::unkeyModelWholly(made.stack, layer, model, 0, 7);
    CHECK(!scene3d::facesItsWay(layer, 0) && !scene3d::modelKeyed(layer, 0));
    CLOSE(turn(7), was, 1e-3);
    made.stack.undo();
    CHECK(scene3d::facesItsWay(layer, 0));
    CLOSE(turn(7), was, 1e-3);
    scene3d::setFacesItsWay(layer.extraAttributes, 0, false);
    CLOSE(turn(4), 15.0, 1e-6);
    CHECK(scene3d::placementOf(layer, model, 0) == home);
}

TEST(scene3d_model_keys_are_taken_away)
{
    Made made;
    const Model& model = *made.scene->model;
    fla::Layer& layer = *made.layer;
    const auto at = [&](double frame) { return scene3d::placementAt(layer, model, 0, frame); };
    scene3d::keyModel(made.stack, layer, model, 0, 0);
    Placement to = at(10);
    to.at.z = 8.0;
    scene3d::place(made.stack, layer, model, 0, 10, to);
    // Another model's keyframes are its own.
    scene3d::keyModel(made.stack, layer, model, 1, 10);
    CHECK(scene3d::modelKeyBefore(layer, 1, 9) == nullptr && scene3d::modelKeyBefore(layer, 0, 9)->index == 0);
    // The timeline shows it goes on, while that can't move the camera.
    CHECK(frameOn(layer, 0)->tweenType == fla::TweenType::Motion);
    scene3d::unkeyModel(made.stack, layer, model, 0, 10);
    CHECK(frameOn(layer, 10) != nullptr);
    CLOSE(at(10).at.z, 0.0, 1e-9);
    scene3d::unkeyModel(made.stack, layer, model, 1, 10);
    CHECK(frameOn(layer, 10) == nullptr && layer.frames.size() == 1);
    made.stack.undo();
    made.stack.undo();
    CLOSE(at(5).at.z, 4.0, 1e-6);
    // All at once, it stands as it did there.
    scene3d::unkeyModelWholly(made.stack, layer, model, 0, 5);
    CHECK(!scene3d::modelKeyed(layer, 0) && scene3d::modelKeyed(layer, 1));
    CLOSE(at(20).at.z, 4.0, 1e-6);
    made.stack.undo();
    CLOSE(at(10).at.z, 8.0, 1e-6);
    // Moved in the timeline, its keyframe goes along; and it is all saved.
    CHECK(fla::timeline::moveKeyframe(layer, 10, 20));
    CLOSE(at(10).at.z, 4.0, 1e-6);
    const std::string path = (folder() / "keys.phx").string();
    std::string error, warning;
    bool readOnly = false;
    CHECK(phx::save(*made.document, path, {}, error));
    std::unique_ptr<fla::FLADocument> opened(phx::load(path, error, warning, readOnly));
    CHECK(opened && opened->document);
    if (opened && opened->document)
        CHECK(scene3d::placementAt(*opened->document->timelines[0]->layers[0], model, 0, 7) == at(7));
    // Nonsense is no keyframe.
    fla::Frame odd(nullptr);
    scene3d::ModelKey key;
    for (const char* text : {"0 m", "0 m 1 2", "0 m nan 0 0 0 0 0 1 1 1 0", "0 m 0 0 0 0 0 0 0 1 1 0", ";;0 c x", "0"})
    {
        odd.extraAttributes = {{"phoenixScene3DItems", text}};
        CHECK(!scene3d::modelKeyOf(odd, 0, key) && !scene3d::clipSwitched(odd, 0));
    }
}

TEST(scene3d_models_switch_what_they_play)
{
    Made made;
    Model model = boxes();
    auto rig = std::make_shared<Rig>();
    rig->clips.push_back({"walk", 1.0, {}});
    rig->clips.push_back({"stand", 4.0, {}});
    model.items[0].rig = rig;
    model.items[0].home.clip = 0;
    fla::Layer& layer = *made.layer;
    const auto at = [&](double frame) { return scene3d::poseAt(layer, model, frame, 10.0)[0]; };
    scene3d::switchClip(made.stack, layer, model, 0, 15, true);
    Placement to = scene3d::placementAt(layer, model, 0, 18);
    to.clip = 1;
    scene3d::place(made.stack, layer, model, 0, 18, to);
    CHECK(at(14).place.clip == 0 && at(15).place.clip == 1 && at(20).place.clip == 1);
    CLOSE(at(14).time, 0.4, 1e-9);
    CLOSE(at(20).time, 0.5, 1e-9);
    // One before it is changed for itself, and the later begins with its
    // keyframe wherever that goes.
    to = scene3d::placementAt(layer, model, 0, 3);
    to.speed = 2.0;
    scene3d::place(made.stack, layer, model, 0, 3, to);
    CLOSE(at(4).time, 0.8, 1e-9);
    CLOSE(at(20).time, 0.5, 1e-9);
    CHECK(fla::timeline::moveKeyframe(layer, 15, 18));
    CLOSE(at(20).time, 0.2, 1e-9);
    scene3d::switchClip(made.stack, layer, model, 0, 18, false);
    CHECK(at(20).place.clip == 0 && layer.frames.size() == 1);
}

TEST(scene3d_a_walk_and_a_run_keep_step)
{
    // Hips and two feet that swing against each other: a walk of a second, a
    // run of two strides in 1.2 seconds that begins a quarter stride later
    // and swings further, and a stand that only sways.
    auto rig = std::make_shared<Rig>();
    rig->nodes.resize(3);
    rig->nodes[1].parent = rig->nodes[2].parent = 0;
    const auto clip = [&](const char* name, double length, int strides, double on, double swing, double lift, bool sways) {
        Rig::Clip made{name, length, {}};
        for (uint32_t foot = 0; foot < 3; ++foot)
        {
            Rig::Track track;
            track.node = foot;
            for (int k = 0; k <= 96; ++k)
            {
                const double turn = 2.0 * 3.14159265358979 * (strides * k / 96.0 + on + (foot == 2 && !sways ? 0.5 : 0.0));
                track.times.push_back(static_cast<float>(length * k / 96.0));
                const double z = foot == 0 ? 0.0 : swing * std::sin(turn);
                const double y = foot == 0 ? 0.0 : sways ? 0.0 : lift * std::max(std::cos(turn), 0.0);
                for (const double v : {sways && foot ? z * (foot == 1 ? 1.0 : 0.6) : 0.0, y, sways ? 0.0 : z})
                    track.values.push_back(static_cast<float>(v));
            }
            made.tracks.push_back(track);
        }
        rig->clips.push_back(made);
    };
    clip("walk", 1.0, 1, 0.0, 1.0, 0.2, false);
    clip("run", 1.2, 2, 0.25, 2.0, 0.7, false);
    clip("stand", 3.0, 1, 0.0, 0.1, 0.0, true);

    const auto steps = rig->steps(0, 1);
    CHECK(steps && steps->ofFirst == 1.0 && steps->ofSecond == 2.0 && steps->likeness > 0.9);
    if (!steps)
        return;
    // A quarter stride later is the same moment three quarters on.
    CLOSE(steps->on, 0.75, 0.005);
    CHECK(rig->steps(0, 2) && rig->steps(0, 2)->likeness < 0.3);
    CHECK(!rig->steps(0, -1) && !Rig(*rig).steps(0, 9));

    Made made;
    Model model = boxes();
    model.items[0].rig = rig;
    model.items[0].home.clip = 0;
    fla::Layer& layer = *made.layer;
    const auto at = [&](double frame) { return scene3d::poseAt(layer, model, frame, 24.0)[0]; };
    // Where a clip has the first foot, as a part of its stride.
    const auto walked = [](double time) { return time; };
    const auto ran = [](double time) { return std::fmod(time / 0.6 + 0.25, 1.0); };
    const auto apart = [](double a, double b) { return std::fabs(a - b - std::round(a - b)); };
    const auto play = [&](int frame, int which, double blend) {
        scene3d::switchClip(made.stack, layer, model, 0, frame, true);
        Placement to = scene3d::placementAt(layer, model, 0, frame);
        CHECK(to.inStep);
        to.clip = which;
        to.blend = blend;
        scene3d::place(made.stack, layer, model, 0, frame, to);
    };
    play(31, 1, 12.0);
    CHECK(scene3d::canKeepStep(layer, model, 0, 31) && !scene3d::canKeepStep(layer, model, 0, 30));
    double last = 0.0;
    for (double frame = 31.0; frame < 43.0; frame += 0.5)
    {
        CHECK(at(frame).before.size() == 1);
        CHECK(apart(walked(at(frame).before[0].time), ran(at(frame).time)) < 0.006);
        // Its pace goes over from the walk's to the run's.
        const double gone = apart(ran(at(frame + 0.5).time), ran(at(frame).time)) * 48.0;
        CHECK(gone > std::max(last, 1.0) - 1e-3 && gone < 1.0 / 0.6 + 1e-3);
        last = gone;
    }
    // On from there it is the run's own, and the walk came to the switch
    // as it was.
    CLOSE(apart(at(31.0).before[0].time, at(30.99).time + 0.01 / 24.0), 0.0, 1e-6);
    for (double frame = 43.0; frame < 70.0; frame += 1.0)
        CLOSE(apart(at(frame + 1.0).time / 1.2, at(frame).time / 1.2), 1.0 / 24.0 / 1.2, 1e-6);
    CLOSE(apart(at(43.001).time / 1.2, at(42.999).time / 1.2), 0.002 / 24.0 / 1.2, 1e-5);

    // Back to a walk while that is still going on: all three keep step.
    play(37, 0, 12.0);
    CHECK(at(40).before.size() == 2);
    CHECK(apart(walked(at(40).before[0].time), ran(at(40).before[1].time)) < 0.006);
    CHECK(apart(walked(at(40).time), ran(at(40).before[1].time)) < 0.006);
    // At once, it still falls in with the step.
    Placement cut = scene3d::placementAt(layer, model, 0, 37);
    cut.blend = 0.0;
    scene3d::place(made.stack, layer, model, 0, 37, cut);
    CHECK(at(37).before.empty() && apart(walked(at(37).time), ran(at(36.999).time)) < 0.01);

    // A stand, one that doesn't loop, and one not asked to go by themselves.
    cut.clip = 2;
    scene3d::place(made.stack, layer, model, 0, 37, cut);
    CHECK(!scene3d::canKeepStep(layer, model, 0, 37));
    CLOSE(at(37).time, 0.0, 1e-9);
    cut.clip = 0;
    cut.loop = false;
    scene3d::place(made.stack, layer, model, 0, 37, cut);
    CLOSE(at(49).time, 0.5, 1e-9);
    cut.loop = true;
    cut.inStep = false;
    scene3d::place(made.stack, layer, model, 0, 37, cut);
    CHECK(scene3d::canKeepStep(layer, model, 0, 37));
    CLOSE(at(49).time, 0.5, 1e-9);
}

TEST(scene3d_steps_go_by_the_ground)
{
    // Two legs of one point each, that are drawn back 2 along the ground for
    // half a round and brought forward through the air for the other half: a
    // walk of 4 a round, and half that in the second clip. A head above says
    // how tall it is. The third clip nods.
    auto rig = std::make_shared<Rig>();
    rig->nodes.resize(3);
    rig->points = {0, 0, 0, 0, 0, 0, 0, 5, 0};
    for (uint32_t i = 0; i < 3; ++i)
        rig->bodies.push_back({i, 1, i, -1, {}, {}});
    const auto walk = [&](const char* name, double length, float reach, float ahead) {
        Rig::Clip made{name, length, {}};
        const float l = static_cast<float>(length);
        for (uint32_t foot = 0; foot < 2; ++foot)
        {
            Rig::Track track;
            track.node = foot;
            track.times = {0, l * 0.25f, l * 0.5f, l * 0.75f, l};
            const float f = reach * 0.5f;
            const std::vector<float> down{0, 0, f, 0, 0, 0, 0, 0, -f, 0, 1, 0, 0, 0, f};
            const std::vector<float> up{0, 0, -f, 0, 1, 0, 0, 0, f, 0, 0, 0, 0, 0, -f};
            track.values = foot == 0 ? down : up;
            for (size_t i = 2; i < track.values.size(); i += 3)
                track.values[i] += ahead;
            made.tracks.push_back(track);
        }
        rig->clips.push_back(made);
    };
    walk("walk", 1.0, 2.0f, 0.0f);
    walk("creep", 2.0, 1.0f, 0.0f);
    Rig::Track nod;
    nod.node = 2;
    nod.times = {0, 1, 2};
    nod.values = {0, 0, 0, 0, 0.5f, 0, 0, 0, 0};
    rig->clips.push_back({"nod", 2.0, {nod}});
    CHECK(rig->sound());
    CLOSE(rig->ground(0).z, 4.0, 0.02);
    CLOSE(rig->ground(0).x, 0.0, 1e-6);
    CLOSE(rig->ground(1).z, 2.0, 0.02);
    CHECK(rig->ground(2) == Vec3() && rig->ground(-1) == Vec3() && rig->ground(7) == Vec3());
    // One whose clip carries it along goes as far as that, and stays on the
    // spot when it is to.
    {
        Rig along = *rig;
        for (uint32_t i = 0; i < 3; ++i)
        {
            along.nodes.push_back(along.nodes[i]);
            along.nodes[i + 1].parent = 0;
        }
        along.nodes.resize(4);
        for (uint32_t i = 0; i < 3; ++i)
            along.bodies[i].node = i + 1;
        for (Rig::Clip& clip : along.clips)
            for (Rig::Track& track : clip.tracks)
                ++track.node;
        Rig::Track body;
        body.times = {0, 1};
        body.values = {0, 0, 0, 0, 0, 4};
        along.clips[0].tracks.push_back(body);
        CHECK(along.sound());
        CLOSE(along.ground(0).z, 4.0, 1e-5);
        CLOSE(along.carried(0).z, 4.0, 1e-5);
        CHECK(along.carried(1) == Vec3() && rig->carried(0) == Vec3());
        std::vector<Vec3> as(3), on(3), was(3);
        for (const double time : {0.0, 0.3, 0.8, 0.999})
        {
            along.pose({{0, time}}, as.data());
            along.pose({{0, time, 1.0, true}}, on.data());
            rig->pose({{0, time}}, was.data());
            for (size_t i = 0; i < 3; ++i)
            {
                CLOSE(length(on[i] - was[i]), 0.0, 1e-5);
                CLOSE(as[i].z - on[i].z, 4.0 * time, 1e-5);
            }
        }
        // Half gone over into one on the spot, only its half is taken back.
        along.pose({{0, 0.5, 1.0, true}, {1, 1.0, 0.5, true}}, on.data());
        rig->pose({{0, 0.5}, {1, 1.0, 0.5}}, was.data());
        CLOSE(length(on[2] - was[2]), 0.0, 1e-5);

        // It goes round without jumping back, and steps by the ground.
        Made made;
        Model model = boxes();
        model.items[0].rig = std::make_shared<Rig>(along);
        model.items[0].home.clip = 0;
        const auto pose = scene3d::poseAt(*made.layer, model, 30, 24.0)[0];
        CHECK(pose.onSpot && pose.place.loop);
        Placement once = scene3d::placementOf(*made.layer, model, 0);
        once.loop = false;
        scene3d::place(made.stack, *made.layer, model, 0, 0, once);
        CHECK(!scene3d::poseAt(*made.layer, model, 30, 24.0)[0].onSpot);
    }

    Made made;
    Model model = boxes();
    model.items[0].rig = rig;
    model.items[0].unit = 0.5;
    model.items[0].home.clip = 0;
    model.items[0].home.scale = 3.0;
    fla::Layer& layer = *made.layer;
    const auto at = [&](double frame) { return scene3d::poseAt(layer, model, frame, 24.0)[0]; };
    const auto put = [&](int frame, double x, double z) {
        Placement to = scene3d::placementAt(layer, model, 0, frame);
        to.at = {x, 0.0, z};
        scene3d::place(made.stack, layer, model, 0, frame, to);
    };
    CLOSE(at(6).time, 0.25, 1e-9);
    scene3d::keyModel(made.stack, layer, model, 0, 0);
    CHECK(scene3d::placementAt(layer, model, 0, 0).byGround && !scene3d::canGoByGround(layer, model, 0, 0));
    // With nowhere to go it steps on the spot by the clock.
    CLOSE(at(6).time, 0.25, 1e-9);
    // A round is 4 of its own, 6 in the scene. Where the foot that is down
    // stands in the scene does not change, however the way is eased.
    const auto foot = [&](double frame) {
        const ItemPose now = at(frame);
        std::vector<Vec3> points(3);
        rig->pose(now.place.clip, now.time, points.data());
        const size_t down = points[0].y <= points[1].y ? 0 : 1;
        const double turned = now.place.turn * 3.14159265358979 / 180.0;
        const double z = points[down].z * 1.5;
        return std::pair(down, now.place.at + Vec3{std::sin(turned) * z, 0.0, std::cos(turned) * z});
    };
    const auto slides = [&](double from, double to) {
        double most = 0.0;
        int held = 0;
        for (double frame = from; frame + 0.5 <= to; frame += 0.5)
        {
            const auto a = foot(frame);
            const auto b = foot(frame + 0.5);
            if (a.first == b.first)
            {
                most = std::max(most, length(b.second - a.second));
                ++held;
            }
        }
        CHECK(held > 10);
        return most;
    };
    put(40, 0.0, 18.0);
    CHECK(scene3d::canGoByGround(layer, model, 0, 5));
    CHECK(slides(0, 40) < 0.02);
    CLOSE(at(20).time, 0.5, 0.01);
    scene3d::setModelWay(made.stack, layer, 0, 0, true, -100.0);
    CHECK(slides(0, 40) < 0.02);
    CHECK(at(2).time < 0.02);
    // It stands with the model.
    CLOSE(at(45).time, at(60).time, 1e-9);
    // A slower walk by its speed, and none of it.
    Placement half = scene3d::placementAt(layer, model, 0, 0);
    half.speed = 0.5;
    scene3d::place(made.stack, layer, model, 0, 0, half);
    CHECK(slides(0, 40) > 0.05);
    half.speed = 1.0;
    scene3d::place(made.stack, layer, model, 0, 0, half);
    // Backward: the feet go the other way round.
    put(80, 0.0, 6.0);
    CHECK(at(60).time != at(62).time && slides(41, 80) < 0.05);
    // Facing its way it turns and walks on ahead.
    scene3d::setFacesItsWay(layer.extraAttributes, 0, true);
    CHECK(slides(50, 78) < 0.05);
    CLOSE(at(70).place.turn, 180.0, 1e-6);

    // From a walk into a creep, in step, each going by the ground: once
    // that is through the feet hold again.
    scene3d::switchClip(made.stack, layer, model, 0, 50, true);
    Placement creep = scene3d::placementAt(layer, model, 0, 50);
    CHECK(creep.byGround);
    creep.clip = 1;
    scene3d::place(made.stack, layer, model, 0, 50, creep);
    CHECK(scene3d::canKeepStep(layer, model, 0, 50));
    CHECK(slides(57, 78) < 0.05);
    // A nod goes by the clock again.
    creep.clip = 2;
    scene3d::place(made.stack, layer, model, 0, 50, creep);
    CHECK(!scene3d::canGoByGround(layer, model, 0, 50));
    CLOSE(at(62).time, 0.5, 1e-9);
    // Off, it is the clock's as well.
    Placement off = scene3d::placementAt(layer, model, 0, 0);
    off.byGround = false;
    scene3d::place(made.stack, layer, model, 0, 0, off);
    CLOSE(at(6).time, 0.25, 1e-9);
}

TEST(scene3d_a_walk_and_a_gallop_keep_step)
{
    // Four legs, that in a walk come down one after another and in a gallop
    // two and two; and a dog that sits and wags.
    auto rig = std::make_shared<Rig>();
    rig->nodes.resize(6);
    const auto clip = [&](const char* name, double length, std::vector<double> on, double swing, double wag) {
        Rig::Clip made{name, length, {}};
        for (uint32_t node = 0; node < 6; ++node)
        {
            Rig::Track track;
            track.node = node;
            for (int k = 0; k <= 48; ++k)
            {
                const double turn = 2.0 * 3.14159265358979 * (k / 48.0 + (node < 4 ? on[node] : 0.0));
                track.times.push_back(static_cast<float>(length * k / 48.0));
                const double z = node < 4 ? swing * std::sin(turn) : 0.0;
                const double y = node < 4 ? swing * 0.3 * std::max(std::cos(turn), 0.0) : 0.0;
                for (const double v : {node == 5 ? wag * std::sin(turn) : 0.0, y, z})
                    track.values.push_back(static_cast<float>(v));
            }
            made.tracks.push_back(track);
        }
        rig->clips.push_back(made);
    };
    clip("walk", 1.0, {0.0, 0.5, 0.75, 0.25}, 1.0, 0.0);
    clip("gallop", 0.6, {0.0, 0.1, 0.5, 0.6}, 1.6, 0.0);
    clip("sit", 2.0, {0.0, 0.0, 0.0, 0.0}, 0.0, 1.0);
    const auto steps = rig->steps(0, 1);
    CHECK(steps && steps->likeness > 0.7 && steps->ofFirst == 1.0 && steps->ofSecond == 1.0);
    CHECK(rig->steps(0, 2) && rig->steps(0, 2)->likeness < 0.5);
}

TEST(scene3d_models_blend_into_what_they_play_next)
{
    Made made;
    Model model = boxes();
    auto rig = std::make_shared<Rig>();
    rig->clips.push_back({"walk", 1.0, {}});
    rig->clips.push_back({"stand", 4.0, {}});
    model.items[0].rig = rig;
    model.items[0].home.clip = 0;
    fla::Layer& layer = *made.layer;
    const auto at = [&](double frame) { return scene3d::poseAt(layer, model, frame, 10.0)[0]; };
    const auto play = [&](int frame, int clip, double blend) {
        scene3d::switchClip(made.stack, layer, model, 0, frame, true);
        Placement to = scene3d::placementAt(layer, model, 0, frame);
        to.clip = clip;
        to.blend = blend;
        scene3d::place(made.stack, layer, model, 0, frame, to);
    };
    scene3d::switchClip(made.stack, layer, model, 0, 10, true);
    CHECK(scene3d::placementAt(layer, model, 0, 10).blend == scene3d::kBlend);
    play(10, 1, 8.0);
    CHECK(at(9).before.empty() && at(9).share == 1.0);
    // Both play on meanwhile.
    CHECK(at(10).before.size() == 1 && at(10).share == 0.0);
    CHECK(at(14).before.size() == 1 && at(14).before[0].clip == 0 && at(14).place.clip == 1);
    CLOSE(at(14).share, 0.5, 1e-9);
    CLOSE(at(14).before[0].time, 0.4, 1e-9);
    CLOSE(at(14).time, 0.4, 1e-9);
    CLOSE(at(16).before[0].time, 0.6, 1e-9);
    for (double frame = 10.0; frame < 18.0; frame += 0.5)
        CHECK(at(frame + 0.5).share > at(frame).share);
    CHECK(at(18).before.empty() && at(18).share == 1.0);
    // Switched again before it is through, it goes on from the mixture.
    play(14, -1, 4.0);
    CHECK(at(16).before.size() == 2 && at(16).before[0].clip == 0 && at(16).before[1].clip == 1 && at(16).place.clip == -1);
    CLOSE(at(16).share, 0.5, 1e-9);
    CLOSE(at(16).before[1].share, 0.84375, 1e-9);
    CHECK(at(18).before.empty() && at(18).place.clip == -1);
    // At once with none, and read so from a file that says none.
    play(14, 0, 0.0);
    CHECK(at(14).before.empty() && at(14).place.clip == 0);
    for (fla::Frame* frame : layer.frames)
        for (auto& [name, value] : frame->extraAttributes)
            if (frame->index == 10 && name == "phoenixScene3DItems")
                value = "0 c 1 0 1 1";
    CHECK(at(11).before.empty() && at(11).place.clip == 1);
    // In the hand it shows as well.
    scene3d::HeldModel held{&layer, 0, scene3d::placementAt(layer, model, 0, 16)};
    held.place.blend = 4.0;
    CLOSE(scene3d::poseAt(layer, model, 16, 10.0, &held)[0].share, 0.5, 1e-9);
    // The layer's own has nothing to go over from.
    Placement first = scene3d::placementAt(layer, model, 0, 2);
    first.blend = 5.0;
    scene3d::place(made.stack, layer, model, 0, 2, first);
    CHECK(at(2).before.empty() && scene3d::placementOf(layer, model, 0).blend == 0.0);
}

namespace {

/// What shows at a point of the stage on a frame: where on the models it is.
Hit under(const Made& made, double frame, double x, double y, Vec3& at)
{
    made.scene->model->pose(scene3d::poseAt(*made.layer, *made.scene->model, frame, made.document->frameRate));
    const Camera camera = scene3d::shotAt(*made.layer, frame).camera(320, 180);
    const CameraAxes axes = cameraAxes(camera);
    const double focal = 90.0 / std::tan(camera.fov * 3.14159265358979 / 360.0);
    const Vec3 way = normalized(axes.forward * focal + axes.right * (x - 160.0) + axes.down * (y - 90.0));
    const Hit hit = made.scene->model->raycast(camera.eye, way, 0.0, 1e6, -1, true);
    at = camera.eye + way * hit.distance;
    return hit;
}

fla::Point through(const fla::Transform& t, const fla::Point& p)
{
    return {p.x * t.m11 + p.y * t.m21 + t.tx, p.x * t.m12 + p.y * t.m22 + t.ty};
}

double sizeOf(const fla::Transform& t)
{
    return std::sqrt(std::fabs(t.m11 * t.m22 - t.m12 * t.m21));
}

/// A layer of art over the scene, pinned to what shows at a point.
fla::Layer* pinned(Made& made, double frame, double x, double y)
{
    fla::Layer* art = fla::newLayerFor(*made.timeline, false);
    art->name = "Smoke";
    made.stack.push(fla::CommandPtr(new fla::AddLayerCommand(made.timeline, 0, art, "Insert Layer")));
    scene3d::Pin pin;
    CHECK(scene3d::pinTo(*made.document, *made.layer, frame, {x, y}, fla::Transform(), pin));
    scene3d::setPin(art->extraAttributes, &pin);
    return art;
}

} // namespace

TEST(scene3d_a_pinned_layer_goes_with_its_place)
{
    Made made;
    made.layer->name = "Town";
    made.key(0, shot(0.0, 14.0, 20.0));
    scene3d::Shot last = shot(1.0, 7.0, 50.0);
    last.roll = 25.0;
    made.key(20, last, false);
    CHECK(scene3d::pinnable(*made.layer).empty());
    fla::Layer* art = pinned(made, 5, 170.0, 100.0);
    CHECK(scene3d::pinnedIn(*art) == made.layer);
    CHECK(scene3d::pinnable(*art) == std::vector<const fla::Layer*>{made.layer});
    CHECK(!scene3d::pinnedIn(*made.layer));

    // It stays as drawn on the frame it was pinned on.
    const scene3d::Pinned here = scene3d::pinnedAt(*made.document, *art, 5);
    CLOSE(here.transform.m11, 1.0, 1e-6);
    CLOSE(here.transform.m12, 0.0, 1e-6);
    CLOSE(here.transform.tx, 0.0, 1e-4);
    CLOSE(here.transform.ty, 0.0, 1e-4);
    CHECK(here.shows == 1.0);

    // On the others the same place shows where it went.
    Vec3 place;
    CHECK(under(made, 5, 170.0, 100.0, place).found);
    for (const int frame : {0, 9, 14, 20})
    {
        const fla::Transform moved = scene3d::pinnedAt(*made.document, *art, frame).transform;
        const fla::Point at = through(moved, {170.0, 100.0});
        Vec3 now;
        CHECK(under(made, frame, at.x, at.y, now).found);
        CLOSE(length(now - place), 0.0, 1e-3);
    }
    // Larger from nearer, and turned with the camera.
    const auto farOff = [&](int frame) {
        const Camera camera = scene3d::shotAt(*made.layer, frame).camera(320, 180);
        return dot(place - camera.eye, cameraAxes(camera).forward);
    };
    const fla::Transform end = scene3d::pinnedAt(*made.document, *art, 20).transform;
    CLOSE(sizeOf(end), farOff(5) / farOff(20), 1e-3);
    CHECK(sizeOf(end) > 1.3);
    const double rolled = scene3d::shotAt(*made.layer, 20).roll - scene3d::shotAt(*made.layer, 5).roll;
    CLOSE(std::fabs(std::atan2(end.m12, end.m11)) * 180.0 / 3.14159265358979, rolled, 1e-3);

    // Kept from growing it stays as large as it then is, and goes on from there.
    scene3d::Pin pin;
    CHECK(scene3d::pinOf(*art, pin));
    scene3d::setGrows(*made.document, *art, 20, false, pin);
    scene3d::setPin(art->extraAttributes, &pin);
    CLOSE(sizeOf(scene3d::pinnedAt(*made.document, *art, 20).transform), sizeOf(end), 1e-4);
    CLOSE(sizeOf(scene3d::pinnedAt(*made.document, *art, 0).transform), sizeOf(end), 1e-4);
    scene3d::setGrows(*made.document, *art, 0, true, pin);
    scene3d::setPin(art->extraAttributes, &pin);
    CLOSE(sizeOf(scene3d::pinnedAt(*made.document, *art, 0).transform), sizeOf(end), 1e-4);

    // Pinned to another place it stays where it is on that frame.
    const fla::Transform before = scene3d::pinnedAt(*made.document, *art, 14).transform;
    CHECK(scene3d::pinTo(*made.document, *made.layer, 14, {130.0, 110.0}, before, pin));
    scene3d::setPin(art->extraAttributes, &pin);
    const fla::Transform after = scene3d::pinnedAt(*made.document, *art, 14).transform;
    for (const auto& [a, b] : {std::pair{before.m11, after.m11}, {before.m12, after.m12}, {before.m21, after.m21}, {before.m22, after.m22},
             {before.tx, after.tx}, {before.ty, after.ty}})
        CLOSE(a, b, 1e-3);

    // Its scene's name is followed, and with that gone it shows as drawn.
    for (fla::CommandPtr& command : fla::layers::renameCommands(*made.timeline, *made.layer, "Village"))
        made.stack.push(std::move(command));
    CHECK(scene3d::pinnedIn(*art) == made.layer);
    made.stack.push(fla::CommandPtr(new fla::RemoveLayerCommand(made.timeline, 1, "Delete Layer")));
    CHECK(!scene3d::pinnedIn(*art));
    CHECK(scene3d::pinnedAt(*made.document, *art, 20).transform.m11 == 1.0);
    made.stack.undo();
    scene3d::setPin(art->extraAttributes, nullptr);
    CHECK(!scene3d::pinOf(*art, pin) && !scene3d::pinnedIn(*art));
}

TEST(scene3d_a_pinned_layer_hides_and_rides_on_a_model)
{
    Made made;
    // Round to the other side of the house, from its front wall.
    scene3d::Shot front = shot(0.0, 14.0, 0.0);
    front.rise = 8.0;
    scene3d::Shot back = front;
    back.turn = 180.0;
    made.key(0, front);
    made.key(20, back, false);
    fla::Layer* art = pinned(made, 0, 160.0, 90.0);
    CHECK(scene3d::pinnedAt(*made.document, *art, 0).shows == 1.0);
    CHECK(scene3d::pinnedAt(*made.document, *art, 20).shows == 0.0);
    scene3d::Pin pin;
    CHECK(scene3d::pinOf(*art, pin) && pin.onModel);
    pin.hides = false;
    scene3d::setPin(art->extraAttributes, &pin);
    CHECK(scene3d::pinnedAt(*made.document, *art, 20).shows == 1.0);

    // On the ground before the house, seen low, the ground is not in its way.
    scene3d::Shot low = front;
    low.rise = 2.0;
    made.key(0, low);
    Vec3 ground;
    double y = 95.0;
    while (y < 180.0 && (!under(made, 0, 160.0, y, ground).found || ground.y > 1e-6))
        y += 0.5;
    CHECK(y < 180.0);
    CHECK(scene3d::pinTo(*made.document, *made.layer, 0, {160.0, y}, fla::Transform(), pin));
    pin.hides = true;
    scene3d::setPin(art->extraAttributes, &pin);
    CHECK(scene3d::pinnedAt(*made.document, *art, 0).shows == 1.0);

    // Where there is nothing, a point in the air is followed.
    CHECK(scene3d::pinTo(*made.document, *made.layer, 0, {20.0, 5.0}, fla::Transform(), pin));
    CHECK(!pin.onModel);
    scene3d::setPin(art->extraAttributes, &pin);
    CLOSE(scene3d::pinnedAt(*made.document, *art, 0).transform.tx, 0.0, 1e-3);
    CHECK(scene3d::pinnedAt(*made.document, *art, 10).transform.tx != 0.0);

    // A place on a model goes where the model does, and with one not shown.
    CHECK(scene3d::pinTo(*made.document, *made.layer, 0, {160.0, 90.0}, fla::Transform(), pin));
    scene3d::setPin(art->extraAttributes, &pin);
    const Model& model = *made.scene->model;
    Placement moved = scene3d::placementOf(*made.layer, model, 0);
    Vec3 was;
    under(made, 0, 160.0, 90.0, was);
    moved.at.x += 1.5;
    scene3d::place(made.stack, *made.layer, model, 0, 0, moved);
    const fla::Point at = through(scene3d::pinnedAt(*made.document, *art, 0).transform, {160.0, 90.0});
    Vec3 now;
    under(made, 0, at.x, at.y, now);
    CLOSE(length(now - was - Vec3{1.5, 0.0, 0.0}), 0.0, 1e-3);
    moved.shown = false;
    scene3d::place(made.stack, *made.layer, model, 0, 0, moved);
    CHECK(scene3d::pinnedAt(*made.document, *art, 0).shows == 0.0);
}

TEST(scene3d_a_pinned_layer_goes_behind_what_is_before_it)
{
    using Object = RenderSettings::Object;
    Made made;
    scene3d::Shot front = shot(0.0, 14.0, 0.0);
    front.rise = 12.0;
    scene3d::Shot back = front;
    back.turn = 180.0;
    made.key(0, front);
    made.key(20, back, false);
    // On the ground before the house, which is behind it from the front and
    // before it from the other side.
    Vec3 at;
    double y = 95.0;
    while (y < 180.0 && (!under(made, 0, 160.0, y, at).found || at.y > 1e-6))
        y += 0.5;
    CHECK(y < 180.0);
    fla::Layer* art = pinned(made, 0, 160.0, y + 1.0);
    // One from before this fades as it did.
    CHECK(!scene3d::cutsPinned(*art));
    scene3d::Pin pin;
    CHECK(scene3d::pinOf(*art, pin) && pin.hides && !pin.cut);
    CHECK(scene3d::pinnedAt(*made.document, *art, 20).shows == 0.0);
    pin.cut = true;
    scene3d::setPin(art->extraAttributes, &pin);
    scene3d::Pin read;
    CHECK(scene3d::pinOf(*art, read) && read.cut && read.hides);
    CHECK(scene3d::cutsPinned(*art));
    CHECK(scene3d::pinnedAt(*made.document, *art, 20).shows == 1.0);
    const auto objects = [&](double frame) {
        made.scene->model->pose(scene3d::poseAt(*made.layer, *made.scene->model, frame, made.document->frameRate));
        RenderSettings settings;
        CHECK(scene3d::beforePlace(*made.document, *art, frame, settings));
        CHECK(settings.nearer > 0.0);
        return settings.objects;
    };
    CHECK((objects(0) == std::vector<Object>{Object::None, Object::None}));
    CHECK((objects(20) == std::vector<Object>{Object::None, Object::Whole}));
    // Stays in front.
    pin.hides = false;
    pin.cut = false;
    scene3d::setPin(art->extraAttributes, &pin);
    CHECK(!scene3d::cutsPinned(*art) && scene3d::pinnedAt(*made.document, *art, 20).shows == 1.0);
}

TEST(scene3d_pins_are_kept_in_phoenix_documents_only)
{
    Made made;
    made.layer->name = "Town, by \"the\" sea";
    made.key(0, shot(0.0, 14.0, 20.0));
    fla::Layer* art = pinned(made, 0, 170.0, 100.0);
    scene3d::Pin pin;
    CHECK(scene3d::pinOf(*art, pin));
    pin.grows = false;
    pin.angle = -12.5;
    scene3d::setPin(art->extraAttributes, &pin);
    CHECK(fla::features::ids(fla::features::used(*made.document)) == (std::vector<std::string>{"painted-3d", "3d-pins"}));
    const std::string path = (folder() / "pin.phx").string();
    std::string error, warning;
    bool readOnly = false;
    CHECK(phx::save(*made.document, path, {}, error));
    std::unique_ptr<fla::FLADocument> opened(phx::load(path, error, warning, readOnly));
    CHECK(opened && opened->document);
    if (!opened || !opened->document)
        return;
    scene3d::Pin read;
    CHECK(scene3d::pinOf(*opened->document->timelines[0]->layers[0], read));
    CHECK(read.layer == pin.layer && read.onModel && read.triangle == pin.triangle && !read.grows && read.hides);
    CLOSE(read.angle, -12.5, 1e-9);
    CHECK(scene3d::pinnedIn(*opened->document->timelines[0]->layers[0]) == opened->document->timelines[0]->layers[1]);

    const std::string other = (folder() / "pin.fla").string();
    fla::FLAWriter writer;
    CHECK(writer.write(*made.document, other));
    FLAParser parser;
    std::unique_ptr<fla::FLADocument> fla(parser.parse(other));
    CHECK(fla && fla->document && !scene3d::pinOf(*fla->document->timelines[0]->layers[0], read));

    // Damaged ones are not pins, and one past the model's end does no harm.
    for (const char* bad : {"", "m 1 0", "x 1 0 0 0 0 1 0 1 1", "m -4 0 0 0 0 1 0 1 1", "m 1 nan 0 0 0 1 0 1 1", "p 0 0 0 0 0 0 0 1 1"})
    {
        for (auto& [name, value] : art->extraAttributes)
            if (name == "phoenixScene3DPinAt")
                value = bad;
        CHECK(!scene3d::pinOf(*art, read));
    }
    pin.triangle = 4000000000u;
    scene3d::setPin(art->extraAttributes, &pin);
    CHECK(scene3d::pinnedAt(*made.document, *art, 0).transform.m11 == 1.0);
}

// Laying out ----------------------------------------------------------------

namespace {

/// The scene as its layer shows it on a frame, as a picture.
Picture shownOn(Made& made, double frame)
{
    made.scene->model->pose(scene3d::poseAt(*made.layer, *made.scene->model, frame, 24.0));
    const Camera view = scene3d::shotAt(*made.layer, frame).camera(320, 180);
    const Color paper{1.0f, 1.0f, 1.0f};
    return rasterize(render(*made.scene->model, made.scene->painting.strokes(), view, {}), 320, 180, &paper);
}

/// How many pixels of two pictures are not nearly the same.
int apart(const Picture& a, const Picture& b)
{
    int count = 0;
    for (size_t i = 0; i < a.rgba.size() && i < b.rgba.size(); i += 4)
        count += std::abs(a.rgba[i] - b.rgba[i]) + std::abs(a.rgba[i + 1] - b.rgba[i + 1]) + std::abs(a.rgba[i + 2] - b.rgba[i + 2]) > 24;
    return count;
}

size_t strokesOn(const Made& made, size_t item)
{
    size_t count = 0;
    for (const SurfaceStroke& stroke : made.scene->painting.strokes())
        count += !stroke.hidden && made.scene->model->itemOf(stroke.part) == item;
    return count;
}

/// All that is kept of the scene and its layer.
std::string kept(const Made& made)
{
    std::string all = encodeModel(*made.scene->model) + encodePainting(made.scene->painting.strokes(), 0);
    for (const auto& entry : made.layer->extraAttributes)
        all += entry.first + "=" + entry.second + "\n";
    for (const fla::Frame* frame : made.layer->frames)
        for (const auto& entry : frame->extraAttributes)
            all += std::to_string(frame->index) + entry.first + "=" + entry.second + "\n";
    return all;
}

} // namespace

TEST(scene3d_shapes_face_outward_and_stand_on_their_foot)
{
    for (int i = 0; i < kShapes; ++i)
    {
        const Shape kind = static_cast<Shape>(i);
        const Model shape = shapeModel(kind, 4.0);
        const Bounds box = shape.bounds();
        CLOSE(box.high.x - box.low.x, 4.0, 1e-5);
        CLOSE(box.high.x + box.low.x, 0.0, 1e-5);
        if (kind != Shape::Sky)
            CLOSE(box.low.y, 0.0, 1e-5);
        // Seen from all round, and the sky from inside.
        int seen = 0;
        for (int k = 0; k < 12; ++k)
        {
            const double angle = k * 0.5236 + 0.05;
            const Vec3 out{std::sin(angle), 0.45, std::cos(angle)};
            const Vec3 middle = mix(box.low, box.high, 0.5) + Vec3{0.03, -0.3, 0.01};
            const Vec3 aim = kind == Shape::Ring ? Vec3{1.8 * std::sin(angle), 0.2, 1.8 * std::cos(angle)} : middle;
            const Vec3 eye = kind == Shape::Sky ? Vec3{0.0, 0.5, 0.0} : aim + out * 20.0;
            seen += shape.raycast(eye, kind == Shape::Sky ? out : out * -1.0, 0.0, 1e3, -1, true).found;
        }
        CHECK(seen == 12);
        // A closed one has as much facing one way as the other.
        if (kind != Shape::Plane && kind != Shape::Sky)
        {
            Vec3 sum;
            for (const Triangle& t : shape.triangles)
                sum = sum + cross(shape.positions[t.b] - shape.positions[t.a], shape.positions[t.c] - shape.positions[t.a]);
            CLOSE(length(sum), 0.0, 1e-4);
        }
    }
}

TEST(scene3d_a_placement_turns_about_any_axis)
{
    Placement place;
    place.at = {3.0, 1.0, -2.0};
    place.turn = 750.0;
    place.tilt = 20.0;
    place.lean = -35.0;
    place.scale = 1.5;
    place.stretch = {1.0, 2.0, 0.5};
    const Vec3 pivot{1.0, 0.5, 0.0};
    const Vec3 axis = normalized({0.3, 0.8, -0.5});
    const Placement turnedOnce = rotated(place, pivot, axis, 70.0);
    CHECK(std::fabs(turnedOnce.turn - place.turn) < 181.0);
    // Points keep their distance from the pivot and from each other, and
    // turning back brings them home.
    const Vec3 point{0.7, -0.4, 1.1};
    const Vec3 was = placed(place).map(point);
    CLOSE(length(placed(turnedOnce).map(point) - pivot), length(was - pivot), 1e-6);
    CLOSE(dot(placed(turnedOnce).map(point) - pivot, axis), dot(was - pivot, axis), 1e-6);
    CLOSE(length(placed(rotated(turnedOnce, pivot, axis, -70.0)).map(point) - was), 0.0, 1e-5);
    CLOSE(length(placed(resized(place, pivot, 2.0)).map(point) - (pivot + (was - pivot) * 2.0)), 0.0, 1e-9);
    // Straight up is no trouble.
    const Placement up = rotated(Placement(), {}, {1.0, 0.0, 0.0}, -90.0);
    CLOSE(length(placed(up).map({0.0, 0.0, 1.0}) - Vec3{0.0, 1.0, 0.0}), 0.0, 1e-6);
}

TEST(scene3d_a_stretch_is_kept_and_tweened)
{
    Made made;
    const Model& model = *made.scene->model;
    Placement wall = model.items[0].home;
    wall.stretch = {4.0, 1.0, 0.25};
    scene3d::setPlacement(made.layer->extraAttributes, 0, wall);
    CHECK(scene3d::placementOf(*made.layer, model, 0) == wall);
    scene3d::keyModel(made.stack, *made.layer, model, 0, 0);
    Placement plain = wall;
    plain.stretch = {1.0, 1.0, 1.0};
    scene3d::place(made.stack, *made.layer, model, 0, 12, plain);
    CHECK(scene3d::placementAt(*made.layer, model, 0, 0) == wall);
    CLOSE(scene3d::placementAt(*made.layer, model, 0, 6).stretch.x, 2.0, 1e-6);
    CLOSE(scene3d::placementAt(*made.layer, model, 0, 12).stretch.z, 1.0, 1e-9);
    made.scene->model->pose(scene3d::poseAt(*made.layer, model, 0, 24.0));
    const Bounds box = made.scene->model->bounds();
    CLOSE(box.high.x - box.low.x, 32.0, 1e-4);
    CLOSE(box.high.z - box.low.z, 2.0, 1e-4);
}

TEST(scene3d_paths_are_shaped_by_hand)
{
    Made made;
    const Model& model = *made.scene->model;
    const auto frameAt = [&](int index) {
        for (fla::Frame* each : made.layer->frames)
            if (each && each->index == index)
                return each;
        return static_cast<fla::Frame*>(nullptr);
    };
    // A model's, from one place to another two frames of ten on.
    scene3d::keyModel(made.stack, *made.layer, model, 0, 0);
    Placement there = scene3d::placementAt(*made.layer, model, 0, 0);
    const Vec3 from = there.at;
    there.at = from + Vec3{10.0, 0.0, 0.0};
    scene3d::place(made.stack, *made.layer, model, 0, 20, there);
    std::vector<scene3d::Knot> knots = scene3d::modelKnots(*made.layer, 0);
    CHECK(knots.size() == 2 && !knots[0].bent && knots[0].after == 20 && knots[0].before == 0 && knots[1].before == 20);
    CLOSE(knots[0].way.x, 0.5, 1e-9);
    CLOSE(length(scene3d::placementAt(*made.layer, model, 0, 10).at - from - Vec3{5.0, 0.0, 0.0}), 0.0, 1e-9);
    scene3d::bendModelKnot(*frameAt(0), 0, Vec3{0.5, 0.0, 2.0});
    knots = scene3d::modelKnots(*made.layer, 0);
    CHECK(knots[0].bent && !knots[1].bent);
    const auto at = [&](double frame) { return scene3d::placementAt(*made.layer, model, 0, frame).at; };
    CLOSE(at(10).z - from.z, 5.0, 1e-6);
    CLOSE((at(0.001).z - from.z) * 1000.0, 2.0, 1e-2);
    CLOSE(length(at(20) - there.at), 0.0, 1e-9);
    // A key put in between two that were shaped leaves the path as it was.
    scene3d::bendModelKnot(*frameAt(20), 0, Vec3{1.0, 0.0, 0.0});
    std::vector<Vec3> before;
    for (int i = 0; i <= 80; ++i)
        before.push_back(at(i * 0.25));
    scene3d::keyModel(made.stack, *made.layer, model, 0, 7);
    CHECK(scene3d::modelKnots(*made.layer, 0).size() == 3);
    for (int i = 0; i <= 80; ++i)
        CLOSE(length(at(i * 0.25) - before[static_cast<size_t>(i)]), 0.0, 1e-3);
    // And by itself again it is straight.
    scene3d::bendModelKnot(*frameAt(0), 0, std::nullopt);
    scene3d::bendModelKnot(*frameAt(7), 0, std::nullopt);
    CHECK(!scene3d::modelKnots(*made.layer, 0)[0].bent);

    // The camera's.
    scene3d::Shot shot = scene3d::shotAt(*made.layer, 0);
    scene3d::key(made.stack, *made.layer, 0, shot);
    shot.turn += 40.0;
    scene3d::key(made.stack, *made.layer, 23, shot);
    const Vec3 eye = scene3d::shotAt(*made.layer, 0).camera(1, 1).eye;
    scene3d::moveCameraKnot(frameAt(0)->extraAttributes, {0.0, 3.0, 1.0});
    CLOSE(length(scene3d::shotAt(*made.layer, 0).camera(1, 1).eye - eye - Vec3{0.0, 3.0, 1.0}), 0.0, 1e-4);
    CLOSE(length(scene3d::shotAt(*made.layer, 0).target - shot.target), 0.0, 1e-5);
    scene3d::moveCameraTarget(frameAt(0)->extraAttributes, {0.5, 0.0, 0.0});
    CLOSE(length(scene3d::shotAt(*made.layer, 0).camera(1, 1).eye - eye - Vec3{0.0, 3.0, 1.0}), 0.0, 1e-4);
    scene3d::bendCameraKnot(frameAt(0)->extraAttributes, Vec3{0.0, 1.5, 0.0});
    scene3d::bendCameraKnot(frameAt(23)->extraAttributes, Vec3{0.2, 0.0, 0.0});
    const auto eyeAt = [&](double frame) { return scene3d::shotAt(*made.layer, frame).camera(1, 1).eye; };
    CLOSE((eyeAt(0.01).y - eyeAt(0.0).y) * 100.0, 1.5, 0.05);
    const std::vector<scene3d::Knot> filmed = scene3d::cameraKnots(*made.layer);
    CHECK(filmed.size() == 2 && filmed[0].bent && filmed[0].after == 23);
    CLOSE(length(filmed[1].at - eyeAt(23)), 0.0, 1e-9);
    const Vec3 middle = eyeAt(15);
    bool put = false;
    scene3d::cameraKeyframe(made.stack, *made.layer, 9, put);
    CHECK(put && scene3d::cameraKnots(*made.layer).size() == 3);
    CLOSE(length(eyeAt(15) - middle), 0.0, 0.02);
}

TEST(scene3d_function_curves_show_the_camera)
{
    Made made;
    scene3d::Shot shot = scene3d::shotAt(*made.layer, 0);
    scene3d::key(made.stack, *made.layer, 0, shot);
    shot.turn += 90.0;
    scene3d::key(made.stack, *made.layer, 12, shot);
    const fla::curves::Context context;
    CHECK(fla::curves::propertiesOf(*made.layer).size() == 8);
    const std::vector<fla::curves::Key> keys = fla::curves::keys(*made.layer, "turn", context);
    CHECK(keys.size() == 2 && keys[1].frame == 12);
    CLOSE(keys[1].value - keys[0].value, 90.0, 1e-4);
    double value = 0.0;
    CHECK(fla::curves::valueAt(*made.layer, 6, "turn", context, value));
    CLOSE(value - keys[0].value, 45.0, 1e-4);
    made.stack.push(fla::curves::setKey(*made.layer, 12, "rise", 200.0, context));
    CLOSE(scene3d::shotAt(*made.layer, 12).rise, 89.0, 1e-9);
    made.stack.undo();
    CLOSE(scene3d::shotAt(*made.layer, 12).rise, shot.rise, 1e-4);
    CHECK(!fla::curves::setKey(*made.layer, 5, "rise", 0.0, context) && !fla::curves::valueAt(*made.layer, 5, "x", context, value));
}

TEST(scene3d_a_model_stays_on_the_ground)
{
    Made made;
    // A ramp, and a box that goes up it.
    const auto put = [&](Shape shape, double size, const Vec3& at) {
        made.stack.push(fla::CommandPtr(new scene3d::AddModelCommand(made.document, made.scene, scene3d::withShape(*made.scene, shape, size, at))));
        return made.scene->model->items.size() - 1;
    };
    const size_t ramp = put(Shape::Ramp, 10.0, {50.0, 0.0, 0.0});
    const size_t box = put(Shape::Box, 1.0, {50.0, 0.0, 0.0});
    const Model& model = *made.scene->model;
    const auto footAt = [&](double frame) {
        const Pose pose = scene3d::poseAt(*made.layer, model, frame, 24.0);
        return placed(pose[box].place).map(scene3d::footOf(model, box));
    };
    CLOSE(footAt(0).y, 0.0, 1e-6);
    CHECK(scene3d::canBeGround(model, ramp) && !scene3d::canBeGround(model, 99));
    scene3d::setGround(made.layer->extraAttributes, box, static_cast<int>(ramp));
    CHECK(scene3d::groundOf(*made.layer, box) == static_cast<int>(ramp) && scene3d::groundOf(*made.layer, ramp) == -1);
    made.scene->model->pose(scene3d::poseAt(*made.layer, model, 0, 24.0));
    const Hit hit = model.raycast({50.0, 100.0, 0.0}, {0.0, -1.0, 0.0}, 0.0, 1e3, static_cast<int>(model.items[ramp].firstPart), true);
    CHECK(hit.found);
    CHECK(footAt(0).y > 0.5);
    CLOSE(footAt(0).y, 100.0 - hit.distance, 1e-6);
    // Wherever it stood when it was last posed.
    Placement moved = scene3d::placementAt(*made.layer, model, ramp, 0);
    moved.at.y += 4.0;
    moved.turn = 180.0;
    const double before = footAt(0).y;
    scene3d::place(made.stack, *made.layer, model, ramp, 0, moved);
    CLOSE(footAt(0).y, before + 4.0, 1e-6);
    made.scene->model->pose(scene3d::poseAt(*made.layer, model, 0, 24.0));
    CLOSE(footAt(0).y, before + 4.0, 1e-6);
    // Its copies too.
    const std::vector<size_t> copies = scene3d::duplicate(made.stack, *made.document, made.scene, {{box, {1.0, 0.0, 0.0}}});
    CHECK(copies.size() == 1 && scene3d::groundOf(*made.layer, copies[0]) == static_cast<int>(ramp));
}

TEST(scene3d_copies_lean_as_they_are_told)
{
    Made made;
    const Vec3 up = normalized({1.0, 2.0, 0.5});
    scene3d::Copy copy{0, {0.0, 0.0, 9.0}, 40.0, 1.5, up};
    const std::vector<size_t> copies = scene3d::duplicate(made.stack, *made.document, made.scene, {copy});
    CHECK(copies.size() == 1);
    const Model& model = *made.scene->model;
    const Matrix to = turned(scene3d::placementAt(*made.layer, model, 1, 0.0));
    CLOSE(length(Vec3{to.m[4], to.m[5], to.m[6]} - up), 0.0, 1e-6);
    // Its foot goes where it is sent all the same.
    const Vec3 foot = scene3d::footOf(model, 0);
    const Vec3 was = placed(scene3d::placementAt(*made.layer, model, 0, 0.0)).map(foot);
    const Vec3 is = placed(scene3d::placementAt(*made.layer, model, 1, 0.0)).map(foot);
    CLOSE(length(is - was - Vec3{0.0, 0.0, 9.0}), 0.0, 1e-6);
}

TEST(scene3d_copies_have_the_paint_and_the_keyframes)
{
    Made made;
    made.paint(90.0);
    made.paint(100.0);
    const std::string before = kept(made);
    const size_t strokes = strokesOn(made, 0);
    CHECK(strokes > 0);
    scene3d::keyModel(made.stack, *made.layer, *made.scene->model, 0, 0);
    Placement there = scene3d::placementAt(*made.layer, *made.scene->model, 0, 0);
    there.at.x += 5.0;
    scene3d::place(made.stack, *made.layer, *made.scene->model, 0, 12, there);
    const std::string moving = kept(made);

    const std::vector<size_t> copies = scene3d::duplicate(made.stack, *made.document, made.scene, {{0, {0.0, 0.0, 9.0}}, {0, {0.0, 0.0, 18.0}, 90.0, 2.0}});
    CHECK((copies == std::vector<size_t>{1, 2}));
    const Model& model = *made.scene->model;
    CHECK(strokesOn(made, 0) == strokes && strokesOn(made, 1) == strokes && strokesOn(made, 2) == strokes);
    CHECK(model.items[1].name != model.items[2].name && model.materials.size() == 1);
    for (const double frame : {0.0, 7.0, 12.0})
    {
        const Vec3 one = scene3d::placementAt(*made.layer, model, 0, frame).at;
        CLOSE(length(scene3d::placementAt(*made.layer, model, 1, frame).at - one - Vec3{0.0, 0.0, 9.0}), 0.0, 1e-6);
        const Placement two = scene3d::placementAt(*made.layer, model, 2, frame);
        CLOSE(two.at.z - one.z, 18.0, 1e-6);
        CLOSE(two.scale, 2.0, 1e-9);
        CLOSE(two.turn, 90.0, 1e-9);
    }
    // Paint after it, then all the way back and forth.
    made.paint(95.0);
    const std::string after = kept(made);
    made.stack.undo();
    made.stack.undo();
    CHECK(kept(made) == moving);
    made.stack.undo();
    made.stack.undo();
    CHECK(kept(made) == before);
    for (int i = 0; i < 4; ++i)
        made.stack.redo();
    CHECK(kept(made) == after);

    std::string error;
    const std::string path = (folder() / "copies.phx").string();
    CHECK(phx::save(*made.document, path, {}, error));
    std::string warning;
    bool readOnly = false;
    std::unique_ptr<fla::FLADocument> opened(phx::load(path, error, warning, readOnly));
    CHECK(opened && opened->document);
    if (!opened || !opened->document)
        return;
    const scene3d::ScenePtr scene = scene3d::find(*opened->document, *opened->document->timelines[0]->layers[0]);
    CHECK(scene && same(scene->painting.strokes(), made.scene->painting.strokes()) && scene->model->items.size() == 3);
}

TEST(scene3d_a_layer_goes_into_another_document)
{
    Made from;
    Made to;
    Placement moved = scene3d::placementOf(*from.layer, *from.scene->model, 0);
    moved.at = {3.0, 0.0, 1.0};
    scene3d::place(from.stack, *from.layer, *from.scene->model, 0, 0, moved);
    scene3d::setFollowed(from.layer->extraAttributes, "Another");
    fla::Layer plain(from.timeline);
    CHECK(scene3d::portable({&plain}).empty() && scene3d::portable({from.layer, &plain}).size() == 1);
    const auto held = scene3d::hold(*from.document, {from.layer, from.layer});
    CHECK(held.size() == 1);
    // What is done to it later doesn't count.
    moved.at = {9.0, 0.0, 0.0};
    const std::vector<fla::Layer*> copies = fla::layers::cloneLayers({from.layer}, *to.timeline);
    scene3d::place(from.stack, *from.layer, *from.scene->model, 0, 0, moved);
    const size_t files = to.document->extraFiles.size();
    std::string error;
    to.stack.beginMacro("Paste Layers");
    CHECK(scene3d::bring(to.stack, *to.document, held, copies, error));
    to.stack.push(fla::CommandPtr(new fla::AddLayerCommand(to.timeline, 0, copies[0], "Paste Layers")));
    to.stack.endMacro();
    const scene3d::ScenePtr scene = scene3d::find(*to.document, *copies[0]);
    CHECK(scene && scene != to.scene && scene->name != to.scene->name);
    if (!scene)
        return;
    CHECK(scene->model->triangles.size() == from.scene->model->triangles.size());
    CHECK(scene->painting.strokes().size() == from.scene->painting.strokes().size());
    CHECK(scene3d::placementOf(*copies[0], *scene->model, 0).at == Vec3(3.0, 0.0, 1.0));
    CHECK(scene3d::followedBy(*copies[0]).empty());
    CHECK(to.document->extraFiles.size() == files + 2);
    to.stack.undo();
    CHECK(to.document->extraFiles.size() == files && to.timeline->layers.size() == 1);
    to.stack.redo();
    CHECK(scene3d::find(*to.document, *to.timeline->layers[0]) == scene);
}

TEST(scene3d_copies_share_one_paint)
{
    Made made;
    made.paint(90.0);
    made.paint(100.0);
    const std::vector<scene3d::Copy> places{{0, {0.0, 0.0, 9.0}, 40.0, 0.8}, {0, {4.0, 0.0, -6.0}, -70.0, 1.2}};
    // They look as copies with paint of their own do.
    scene3d::duplicate(made.stack, *made.document, made.scene, places);
    const Picture own = shownOn(made, 0);
    const size_t owned = made.scene->painting.strokes().size();
    const size_t ownBytes = encodeModel(*made.scene->model).size();
    made.stack.undo();
    const std::string single = kept(made);
    const size_t strokes = made.scene->painting.strokes().size();
    CHECK(owned == strokes * 3);
    scene3d::duplicate(made.stack, *made.document, made.scene, places, "Copy", true);
    CHECK(made.scene->painting.strokes().size() == strokes);
    CHECK(made.scene->model->items[1].like == 0 && made.scene->model->items[2].like == 0);
    CHECK(apart(shownOn(made, 0), own) == 0);
    CHECK(encodeModel(*made.scene->model).size() < ownBytes);

    // A copy of a copy, and a model added since, know whose paint it is.
    CHECK((scene3d::duplicate(made.stack, *made.document, made.scene, {{2, {-9.0, 0.0, 0.0}}}, "Copy", true) == std::vector<size_t>{3}));
    CHECK(made.scene->model->items[3].like == 0);
    made.stack.push(fla::CommandPtr(new scene3d::AddModelCommand(
        made.document, made.scene, scene3d::withShape(*made.scene, Shape::Box, 1.0, {0.0, 0.0, 30.0}))));
    CHECK(made.scene->model->items[3].like == 0 && made.scene->model->items[4].like == -1);
    std::string error;
    Model read;
    CHECK(decodeModel(encodeModel(*made.scene->model), read, error));
    const Model& model = *made.scene->model;
    CHECK(read.triangles.size() == model.triangles.size() && read.atRest().size() == model.atRest().size() && read.parts.size() == model.parts.size());
    bool alike = true;
    for (size_t i = 0; i < std::min(read.triangles.size(), model.triangles.size()); ++i)
        alike = alike && read.triangles[i].a == model.triangles[i].a && read.triangles[i].c == model.triangles[i].c
            && read.triangles[i].part == model.triangles[i].part && read.triangles[i].material == model.triangles[i].material;
    for (size_t i = 0; i < std::min(read.atRest().size(), model.atRest().size()); ++i)
        alike = alike && length(read.atRest()[i] - model.atRest()[i]) < 1e-4;
    for (size_t i = 0; i < read.items.size(); ++i)
        alike = alike && read.items[i].like == model.items[i].like && read.items[i].partCount == model.items[i].partCount;
    CHECK(alike && encodeModel(read) == encodeModel(model));
    // Cut short, it is refused.
    const std::string bytes = encodeModel(model);
    for (size_t size = 0; size < bytes.size(); size += 97)
        CHECK(!decodeModel(std::string_view(bytes).substr(0, size), read, error));

    // With the first gone the next has the paint, and the rest share that.
    made.scene->model->pose(scene3d::poseAt(*made.layer, *made.scene->model, 0, 24.0));
    const std::string before = kept(made);
    const Picture was = shownOn(made, 0);
    CHECK(scene3d::remove(made.stack, *made.document, made.scene, {0}));
    CHECK(made.scene->model->items[1].like == -1 && made.scene->model->items[2].like == 1 && made.scene->model->items[3].like == 1);
    CHECK(strokesOn(made, 1) == strokes && made.scene->painting.strokes().size() == strokes);
    const Picture without = shownOn(made, 0);
    CHECK(apart(without, was) > 0);
    made.stack.undo();
    CHECK(kept(made) == before && apart(shownOn(made, 0), was) == 0);
    made.stack.redo();
    CHECK(apart(shownOn(made, 0), without) == 0);
    made.stack.undo();

    // Paint of its own looks the same and is apart from the others'.
    CHECK(!scene3d::unsharePaint(made.stack, *made.document, made.scene, {4}));
    CHECK(scene3d::unsharePaint(made.stack, *made.document, made.scene, {2}));
    CHECK(made.scene->model->items[2].like == -1 && made.scene->model->items[3].like == 0 && strokesOn(made, 2) == strokes);
    CHECK(apart(shownOn(made, 0), was) == 0);
    made.stack.undo();
    CHECK(scene3d::unsharePaint(made.stack, *made.document, made.scene, {0}));
    CHECK(made.scene->model->items[0].like == -1 && made.scene->model->items[2].like == 1 && strokesOn(made, 0) == strokes && strokesOn(made, 1) == strokes);
    CHECK(apart(shownOn(made, 0), was) == 0);
    made.stack.undo();
    // Joined, it takes the paint along.
    const std::vector<size_t> one = scene3d::join(made.stack, *made.document, made.scene, {0, 1});
    CHECK(one.size() == 1 && strokesOn(made, one[0]) == strokes * 2 && made.scene->model->items[3].like == 2);
    CHECK(apart(shownOn(made, 0), was) < 40);
    for (int i = 0; i < 4; ++i)
        made.stack.undo();
    CHECK(kept(made) == single);
}

TEST(scene3d_copies_come_to_share_again)
{
    Made made;
    made.paint(90.0);
    // Two that share, two with paint of their own, and another model.
    scene3d::duplicate(made.stack, *made.document, made.scene, {{0, {9.0, 0.0, 0.0}}}, "Copy", true);
    scene3d::duplicate(made.stack, *made.document, made.scene, {{0, {0.0, 0.0, -9.0}}, {0, {9.0, 0.0, -9.0}}});
    made.stack.push(fla::CommandPtr(new scene3d::AddModelCommand(
        made.document, made.scene, scene3d::withShape(*made.scene, Shape::Box, 1.0, {0.0, 0.0, 30.0}))));
    const size_t strokes = strokesOn(made, 0);
    // Others paint the first two, and it goes with the last picked.
    made.scene->model->pose(scene3d::poseAt(*made.layer, *made.scene->model, 0, 24.0));
    made.paint(110.0);
    CHECK(strokesOn(made, 0) + strokesOn(made, 1) + strokesOn(made, 2) + strokesOn(made, 3) > strokes * 3);
    const std::string before = kept(made);
    const size_t on0 = strokesOn(made, 0);
    const size_t on3 = strokesOn(made, 3);
    CHECK(!scene3d::sharePaint(made.stack, *made.document, made.scene, {0, 1}));
    CHECK(!scene3d::sharePaint(made.stack, *made.document, made.scene, {4, 0}));
    // The first leaves its copy, which keeps the paint they had. What they
    // share may come after them.
    CHECK(scene3d::sharePaint(made.stack, *made.document, made.scene, {0, 2, 3}));
    const Model& model = *made.scene->model;
    CHECK(model.items[0].like == 3 && model.items[1].like == -1 && model.items[2].like == 3 && model.items[3].like == -1);
    CHECK(strokesOn(made, 0) == 0 && strokesOn(made, 1) == on0 && strokesOn(made, 2) == 0 && strokesOn(made, 3) == on3);
    std::string error;
    Model read;
    CHECK(decodeModel(encodeModel(model), read, error) && read.items[0].like == 3 && read.triangles.size() == model.triangles.size());
    CHECK(encodeModel(read) == encodeModel(model));
    std::vector<SurfaceStroke> again;
    CHECK(decodePainting(encodePainting(made.scene->painting.strokes(), model.triangles.size()), read, again, error) && again.size() == on0 + on3);
    const Picture shared = shownOn(made, 0);
    const std::string after = kept(made);
    made.stack.undo();
    CHECK(kept(made) == before);
    made.stack.redo();
    CHECK(kept(made) == after && apart(shownOn(made, 0), shared) == 0);
    // And taken out again, whoever has the paint.
    CHECK(scene3d::remove(made.stack, *made.document, made.scene, {3}));
    CHECK(made.scene->model->items[0].like == -1 && made.scene->model->items[2].like == 0 && strokesOn(made, 0) == on3);

    std::string newer = encodeModel(*made.scene->model);
    newer[7] = '7';
    CHECK(!decodeModel(newer, read, error) && error.find("newer version") != std::string::npos);
}

TEST(scene3d_painting_a_copy_paints_them_all)
{
    Made made;
    scene3d::duplicate(made.stack, *made.document, made.scene, {{0, {30.0, 0.0, 0.0}, 90.0}}, "Copy", true);
    Model& model = *made.scene->model;
    model.pose(scene3d::poseAt(*made.layer, model, 0, 24.0));
    const auto facing = [&](size_t item) {
        const Bounds box = model.bounds(model.items[item]);
        Orbit orbit;
        orbit.target = mix(box.low, box.high, 0.5);
        orbit.distance = 25.0;
        orbit.turn = item ? 90.0 : 0.0;
        return orbit.camera(320, 180);
    };
    Painting& painting = made.scene->painting;
    HandBrush brush;
    brush.keepToObject = false;
    CHECK(painting.begin(facing(1), brush, {150.0, 90.0}));
    for (double x = 152.0; x < 175.0; x += 2.0)
        painting.extend({x, 90.0});
    painting.finish();
    CHECK(!painting.strokes().empty());
    for (const SurfaceStroke& stroke : painting.strokes())
    {
        CHECK(model.itemOf(stroke.part) == 0);
        for (const SurfaceDab& dab : stroke.dabs)
            CHECK(model.itemOf(model.triangles[dab.triangle].part) == 0);
    }
    // It is seen on both, and rubbed out of both from either.
    for (const size_t item : {size_t(0), size_t(1)})
    {
        uint32_t part = 0;
        CHECK(strokeAt(model, painting.strokes(), facing(item), 160.0, 90.0, &part) >= 0 && model.itemOf(part) == item);
    }
    painting.beginErase();
    CHECK(painting.erase(facing(1), 160.0, 90.0) >= 0 && painting.finishErase());
    CHECK(strokeAt(model, painting.strokes(), facing(0), 160.0, 90.0) == -1);
}

TEST(scene3d_a_model_is_taken_out_for_good)
{
    Made made;
    made.paint(90.0);
    // One behind the camera and one far to the side.
    scene3d::duplicate(made.stack, *made.document, made.scene, {{0, {0.0, 0.0, 90.0}}, {0, {30.0, 0.0, 0.0}}});
    scene3d::keyModel(made.stack, *made.layer, *made.scene->model, 1, 6);
    auto* art = new fla::Layer(made.timeline);
    art->name = "art";
    made.stack.push(fla::CommandPtr(new fla::AddLayerCommand(made.timeline, 0, art, "Layer")));
    const uint32_t each = static_cast<uint32_t>(made.scene->model->triangles.size()) / 3;
    scene3d::Pin pin;
    pin.layer = made.layer->name;
    pin.onModel = true;
    pin.triangle = each * 2 + 3;
    pin.u = pin.v = 0.25;
    scene3d::setPin(art->extraAttributes, &pin);
    made.scene->model->pose(scene3d::poseAt(*made.layer, *made.scene->model, 0, 24.0));
    const std::string before = kept(made);
    const Picture was = shownOn(made, 0);

    CHECK(!scene3d::remove(made.stack, *made.document, made.scene, {0, 1, 2}));
    CHECK(scene3d::remove(made.stack, *made.document, made.scene, {1}));
    const Model& model = *made.scene->model;
    CHECK(model.items.size() == 3 && !present(model.items[1]) && model.triangles.size() == each * 2);
    CHECK(strokesOn(made, 1) == 0 && strokesOn(made, 2) == strokesOn(made, 0) && strokesOn(made, 0) > 0);
    CHECK(!scene3d::modelKeyed(*made.layer, 1) && !frameOn(*made.layer, 6));
    CHECK(apart(shownOn(made, 0), was) == 0);
    scene3d::Pin now;
    CHECK(scene3d::pinOf(*art, now) && now.onModel && now.triangle == each + 3);
    // What is pinned to one that goes stays where it was.
    const Triangle t = model.triangles[now.triangle];
    const Vec3 at = model.positions[t.a] + (model.positions[t.b] - model.positions[t.a]) * 0.25 + (model.positions[t.c] - model.positions[t.a]) * 0.25;
    CHECK(scene3d::remove(made.stack, *made.document, made.scene, {2}));
    CHECK(scene3d::pinOf(*art, now) && !now.onModel);
    CLOSE(length(now.at - at), 0.0, 1e-5);
    std::string error;
    Model read;
    CHECK(decodeModel(encodeModel(*made.scene->model), read, error) && read.items.size() == 3);
    const std::string after = kept(made);
    made.stack.undo();
    made.stack.undo();
    CHECK(kept(made) == before);
    CHECK(scene3d::pinOf(*art, now) && now.triangle == pin.triangle);
    CHECK(apart(shownOn(made, 0), was) == 0);
    made.stack.redo();
    made.stack.redo();
    CHECK(kept(made) == after);
}

TEST(scene3d_models_are_joined_and_parted_as_they_look)
{
    Made made;
    made.paint(90.0);
    made.paint(70.0);
    // Two of them, stretched and turned.
    scene3d::duplicate(made.stack, *made.document, made.scene, {{0, {1.0, 0.3, 2.0}, 25.0, 0.7}});
    Placement place = scene3d::placementOf(*made.layer, *made.scene->model, 1);
    place.tilt = 15.0;
    place.scale = 0.8;
    place.stretch = {1.0, 1.4, 1.4};
    scene3d::setPlacement(made.layer->extraAttributes, 1, place);
    const Picture was = shownOn(made, 0);
    const std::string before = kept(made);
    const size_t strokes = strokesOn(made, 0) + strokesOn(made, 1);

    const std::vector<size_t> one = scene3d::join(made.stack, *made.document, made.scene, {0, 1});
    CHECK(one == std::vector<size_t>{2});
    CHECK(made.scene->model->items[2].partCount == 4 && strokesOn(made, 2) == strokes);
    CHECK(apart(shownOn(made, 0), was) < 40);
    const std::vector<size_t> four = scene3d::separate(made.stack, *made.document, made.scene, 2);
    CHECK((four == std::vector<size_t>{3, 4, 5, 6}));
    CHECK(made.scene->model->items[4].name == "house" && made.scene->model->items[6].name == "house 2");
    CHECK(apart(shownOn(made, 0), was) < 40);
    CLOSE(scene3d::footOf(*made.scene->model, 5).y, 0.0, 1e-5);
    made.stack.undo();
    made.stack.undo();
    CHECK(kept(made) == before);
    // Not what is moved over time, nor what has only one object.
    CHECK(scene3d::separate(made.stack, *made.document, made.scene, 7).empty());
    scene3d::keyModel(made.stack, *made.layer, *made.scene->model, 1, 0);
    CHECK(!scene3d::canRegroup(*made.document, *made.scene, 1) && scene3d::join(made.stack, *made.document, made.scene, {0, 1}).empty());
}

TEST(scene3d_a_model_is_replaced_under_its_paint)
{
    Made made;
    made.paint(90.0);
    made.paint(100.0);
    // One that shares the paint and one after it that has its own.
    scene3d::duplicate(made.stack, *made.document, made.scene, {{0, {9.0, 0.0, 0.0}}}, "Copy", true);
    scene3d::duplicate(made.stack, *made.document, made.scene, {{0, {-9.0, 0.0, 0.0}}});
    scene3d::keyModel(made.stack, *made.layer, *made.scene->model, 1, 6);
    made.scene->model->pose(scene3d::poseAt(*made.layer, *made.scene->model, 0, 24.0));
    const Model& model = *made.scene->model;
    const uint32_t each = static_cast<uint32_t>(model.triangles.size()) / 3;
    const auto pinOn = [&](size_t item) {
        auto* art = new fla::Layer(made.timeline);
        art->name = "art";
        made.stack.push(fla::CommandPtr(new fla::AddLayerCommand(made.timeline, 0, art, "Layer")));
        scene3d::Pin pin;
        pin.layer = made.layer->name;
        pin.onModel = true;
        pin.triangle = each * static_cast<uint32_t>(item) + 15;
        pin.u = pin.v = 0.25;
        scene3d::setPin(art->extraAttributes, &pin);
        return art;
    };
    fla::Layer* const pins[] = {pinOn(0), pinOn(1), pinOn(2)};
    const auto placeOf = [&](const fla::Layer& art) {
        scene3d::Pin pin;
        CHECK(scene3d::pinOf(art, pin) && pin.onModel);
        const Model& now = *made.scene->model;
        const Triangle& t = now.triangles[pin.triangle];
        const Vec3 a = now.positions[t.a];
        return a + (now.positions[t.b] - a) * pin.u + (now.positions[t.c] - a) * pin.v;
    };
    Vec3 places[3];
    for (int i = 0; i < 3; ++i)
        places[i] = placeOf(*pins[i]);
    const std::string before = kept(made);
    const Picture was = shownOn(made, 0);
    const size_t strokes = strokesOn(made, 0);
    CHECK(strokes >= 2 && strokesOn(made, 2) == strokes);

    // The house is first now, and there is a chimney on it. Asked of the
    // copy, it is done to both.
    Model edited = boxes();
    std::swap(edited.parts[0].name, edited.parts[1].name);
    for (size_t i = 0; i < 8; ++i)
        std::swap(edited.positions[i], edited.positions[i + 8]);
    const uint32_t top = static_cast<uint32_t>(edited.positions.size());
    for (const Vec3& p : {Vec3{0.2, 1.9, 0.2}, Vec3{0.2, 2.6, 0.2}, Vec3{0.6, 1.9, 0.2}})
        edited.positions.push_back(p);
    edited.triangles.push_back({top, top + 1, top + 2, 0, 2});
    Part chimney;
    chimney.name = "chimney";
    chimney.firstTriangle = each;
    chimney.triangleCount = 1;
    edited.parts.push_back(chimney);
    edited.items.clear();
    edited.prepare();
    size_t lost = 9;
    std::string error;
    CHECK(scene3d::replaceModel(made.stack, *made.document, made.scene, 1, edited, lost, error));
    CHECK(lost == 0);
    made.scene->model->pose(scene3d::poseAt(*made.layer, *made.scene->model, 0, 24.0));
    CHECK(made.scene->model->items.size() == 3 && made.scene->model->triangles.size() == each * 3 + 2);
    CHECK(made.scene->model->items[1].like == 0 && made.scene->model->items[2].like < 0);
    CHECK(strokesOn(made, 0) == strokes && strokesOn(made, 2) == strokes);
    CHECK(scene3d::modelKeyed(*made.layer, 1));
    CHECK(apart(shownOn(made, 0), was) < 40);
    for (int i = 0; i < 3; ++i)
        CLOSE(length(placeOf(*pins[i]) - places[i]), 0.0, 1e-4);
    Model read;
    CHECK(decodeModel(encodeModel(*made.scene->model), read, error) && read.items.size() == 3);
    const std::string after = kept(made);

    // It can be painted on, and all of it undone and done again.
    made.paint(95.0);
    CHECK(strokesOn(made, 0) > strokes);
    const std::string more = kept(made);
    made.stack.undo();
    CHECK(kept(made) == after);
    made.stack.undo();
    CHECK(kept(made) == before);
    made.scene->model->pose(scene3d::poseAt(*made.layer, *made.scene->model, 0, 24.0));
    for (int i = 0; i < 3; ++i)
        CLOSE(length(placeOf(*pins[i]) - places[i]), 0.0, 1e-6);
    made.stack.redo();
    made.stack.redo();
    CHECK(kept(made) == more);

    // Something else, far too large and far off, comes to the same place.
    Model other = shapeModel(Shape::Box, 900.0);
    std::vector<Vec3> far = other.atRest();
    for (Vec3& p : far)
        p.x += 5000.0f;
    other.positions = std::move(far);
    other.prepare();
    const Bounds had = made.scene->model->bounds(made.scene->model->items[2]);
    CHECK(scene3d::replaceModel(made.stack, *made.document, made.scene, 2, other, lost, error));
    made.scene->model->pose(scene3d::poseAt(*made.layer, *made.scene->model, 0, 24.0));
    const Bounds has = made.scene->model->bounds(made.scene->model->items[2]);
    CLOSE(length(has.high - has.low), length(had.high - had.low), 1e-2);
    CLOSE(has.low.y, had.low.y, 1e-3);
    CLOSE(has.low.x + has.high.x, had.low.x + had.high.x, 1e-2);
    CHECK(!scene3d::replaceModel(made.stack, *made.document, made.scene, 7, other, lost, error) && !error.empty());
}

TEST(scene3d_a_model_gets_another_name)
{
    Made made;
    made.paint(90.0);
    scene3d::duplicate(made.stack, *made.document, made.scene, {{0, {9.0, 0.0, 0.0}}}, "Copy", true);
    const std::string before = kept(made);
    const std::string was = made.scene->model->items[1].name;
    const std::shared_ptr<Model> model = made.scene->model;
    const uint64_t revision = made.scene->revision();
    // What was asked for before keeps the name it had then.
    const auto file = [&] {
        for (const auto& [name, bytes] : made.document->extraFiles)
            if (name.ends_with(".model"))
                return bytes;
        return fla::LazyBytes();
    };
    const auto nameIn = [&](const fla::LazyBytes& bytes) {
        Model read;
        std::string error;
        const std::vector<uint8_t>& all = bytes.get();
        CHECK(decodeModel({reinterpret_cast<const char*>(all.data()), all.size()}, read, error));
        return read.items.size() > 1 ? read.items[1].name : std::string();
    };
    const fla::LazyBytes saving = file();
    CHECK(!scene3d::renameModel(made.stack, *made.document, made.scene, 1, ""));
    CHECK(!scene3d::renameModel(made.stack, *made.document, made.scene, 1, was));
    CHECK(!scene3d::renameModel(made.stack, *made.document, made.scene, 7, "none"));
    CHECK(scene3d::renameModel(made.stack, *made.document, made.scene, 1, "old mill"));
    // Nothing of it is made again.
    CHECK(made.scene->model == model && made.scene->revision() == revision && model->items[1].name == "old mill");
    CHECK(model->items[0].name != "old mill" && kept(made) != before);
    CHECK(nameIn(saving) == was && nameIn(file()) == "old mill");
    const std::string after = kept(made);
    // It goes along when the scene is laid out some more, and back.
    scene3d::duplicate(made.stack, *made.document, made.scene, {{1, {0.0, 0.0, 9.0}}});
    CHECK(made.scene->model->items[1].name == "old mill" && made.scene->model->items[2].name == "old mill 2");
    CHECK(scene3d::renameModel(made.stack, *made.document, made.scene, 1, "new mill"));
    made.stack.undo();
    made.stack.undo();
    CHECK(kept(made) == after);
    made.stack.undo();
    CHECK(kept(made) == before && made.scene->model->items[1].name == was);
    made.stack.redo();
    CHECK(kept(made) == after);
    made.stack.redo();
    made.stack.redo();
    CHECK(made.scene->model->items[1].name == "new mill");
}

TEST(scene3d_locks_go_with_their_model)
{
    Made made;
    scene3d::duplicate(made.stack, *made.document, made.scene, {{0, {9.0, 0.0, 0.0}}});
    scene3d::setModelLocked(made.layer->extraAttributes, 1, true);
    Placement moved = scene3d::placementOf(*made.layer, *made.scene->model, 1);
    moved.at.x += 1.0;
    scene3d::setPlacement(made.layer->extraAttributes, 1, moved);
    CHECK(scene3d::modelLocked(*made.layer, 1) && !scene3d::modelLocked(*made.layer, 0));
    CHECK(scene3d::placementOf(*made.layer, *made.scene->model, 1) == moved);
    CHECK(scene3d::remove(made.stack, *made.document, made.scene, {1}));
    CHECK(!scene3d::modelLocked(*made.layer, 1));
    made.stack.undo();
    CHECK(scene3d::modelLocked(*made.layer, 1));
}

TEST(scene3d_stroke_looks_are_keyframed)
{
    Made made;
    scene3d::StrokeLook look;
    CHECK(scene3d::strokeLookAt(*made.layer, 5.0) == look);
    look.drawn = 0.0;
    look.thickness = 2.0;
    scene3d::keyStrokes(made.stack, *made.layer, 0, look);
    look.drawn = 1.0;
    look.thickness = 1.0;
    scene3d::keyStrokes(made.stack, *made.layer, 10, look);
    CHECK_NEAR(scene3d::strokeLookAt(*made.layer, 5.0).drawn, 0.5, 1e-9);
    CHECK_NEAR(scene3d::settingsAt(*made.layer, 5.0).thickness, 1.5, 1e-9);
    CHECK_NEAR(scene3d::strokeLookAt(*made.layer, 20.0).drawn, 1.0, 1e-9);
    // The camera's keyframe between leaves it going.
    scene3d::Shot shot;
    shot.distance = 7.0;
    scene3d::key(made.stack, *made.layer, 5, shot);
    CHECK_NEAR(scene3d::strokeLookAt(*made.layer, 5.0).drawn, 0.5, 1e-9);
    CHECK_NEAR(scene3d::strokeLookAt(*made.layer, 7.0).drawn, 0.7, 1e-6);
    // Or it stays until the next.
    look = scene3d::strokeLookAt(*made.layer, 0.0);
    look.moves = false;
    scene3d::keyStrokes(made.stack, *made.layer, 0, look);
    CHECK_NEAR(scene3d::strokeLookAt(*made.layer, 3.0).drawn, 0.0, 1e-9);
    made.stack.undo();
    made.stack.undo();
    made.stack.undo();
    made.stack.undo();
    CHECK(scene3d::strokeLookAt(*made.layer, 5.0) == scene3d::StrokeLook());
    CHECK(made.layer->frames.size() == 1u);
}

TEST(scene3d_strokes_boil_every_few_frames)
{
    Made made;
    scene3d::StrokeLook look;
    look.wobble = 0.5;
    scene3d::keyStrokes(made.stack, *made.layer, 0, look);
    CHECK(scene3d::settingsAt(*made.layer, 1.0) == scene3d::settingsAt(*made.layer, 9.0));
    scene3d::StrokeMotion motion;
    motion.boil = 3;
    motion.together = true;
    scene3d::setStrokeMotion(made.layer->extraAttributes, motion);
    CHECK(scene3d::settingsAt(*made.layer, 0.0) == scene3d::settingsAt(*made.layer, 2.0));
    CHECK(!(scene3d::settingsAt(*made.layer, 2.0) == scene3d::settingsAt(*made.layer, 3.0)));
    CHECK_NEAR(scene3d::settingsAt(*made.layer, 0.0).each, 1.0, 1e-9);
}

TEST(scene3d_drawings_show_in_turn)
{
    Made made;
    made.paint(90.0);
    CHECK(scene3d::drawingAt(*made.layer, 0.0) == 0u);
    const int first = scene3d::freshDrawing(*made.layer, made.scene->painting.strokes());
    CHECK(first == 1);
    scene3d::keyDrawing(made.stack, *made.layer, 4, first, "New 3D Drawing");
    const int second = scene3d::freshDrawing(*made.layer, made.scene->painting.strokes());
    CHECK(second == 2);
    scene3d::keyDrawing(made.stack, *made.layer, 8, second, "New 3D Drawing");
    scene3d::keyDrawing(made.stack, *made.layer, 12, 0, "No 3D Drawing");
    CHECK(scene3d::drawingAt(*made.layer, 3.0) == 0u);
    CHECK(scene3d::drawingAt(*made.layer, 7.0) == 1u);
    CHECK(scene3d::drawingAt(*made.layer, 8.0) == 2u);
    CHECK(scene3d::drawingAt(*made.layer, 15.0) == 0u);
    CHECK(scene3d::drawingBefore(*made.layer, 9.0) == 1u);
    CHECK(scene3d::drawingAfter(*made.layer, 5.0) == 2u);
    CHECK(scene3d::drawingAfter(*made.layer, 9.0) == 0u);
    CHECK(scene3d::settingsAt(*made.layer, 9.0).drawing == 2u);
    // An ordinary keyframe put in between begins none.
    CHECK(fla::timeline::insertKeyframe(*made.layer, 6, false) != nullptr);
    CHECK(scene3d::drawingAt(*made.layer, 7.0) == 1u);
}

TEST(scene3d_line_styles_are_kept)
{
    Made made;
    CHECK(!scene3d::lineStyleOf(*made.layer).any());
    scene3d::LineStyle style;
    style.outlines = true;
    style.width = 4.5;
    style.color = {1.0f, 0.0f, 0.2f};
    style.brush = "C46C6478-314C-4182-8CDA-194E518FF857";
    scene3d::setLineStyle(made.layer->extraAttributes, style);
    CHECK(scene3d::lineStyleOf(*made.layer) == style);
    const scene3d::Shot shot = scene3d::shotAt(*made.layer, 0);
    const Camera view = shot.camera(320, 180);
    const size_t brushed = scene3d::drawLines(*made.document, *made.scene, view, style, {}).size();
    CHECK(brushed > 0);
    style.brush.clear();
    const std::vector<fla::PaintBrushArt::Piece> penned = scene3d::drawLines(*made.document, *made.scene, view, style, {});
    CHECK(!penned.empty() && penned.front().color[0] == 255 && !penned.front().rings.empty());
    // A model may have none.
    for (size_t i = 0; i < made.scene->model->items.size(); ++i)
        scene3d::setModelLined(made.layer->extraAttributes, i, false);
    CHECK(!scene3d::modelLined(*made.layer, 0));
    CHECK(scene3d::drawLines(*made.document, *made.scene, view, scene3d::lineStyleOf(*made.layer), {}).empty());
    scene3d::setModelLined(made.layer->extraAttributes, 0, true);
    CHECK(!scene3d::drawLines(*made.document, *made.scene, view, scene3d::lineStyleOf(*made.layer), {}).empty());
    scene3d::setLineStyle(made.layer->extraAttributes, {});
    CHECK(!scene3d::lineStyleOf(*made.layer).any());
}
