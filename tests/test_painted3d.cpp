#include "test_util.h"

#include "../src/paint3d/arrange.h"
#include "../src/paint3d/bare.h"
#include "../src/paint3d/easel.h"
#include "../src/paint3d/edges.h"
#include "../src/paint3d/fill.h"
#include "../src/paint3d/lines.h"
#include "../src/paint3d/painted3d.h"
#include "../src/paint3d/painter.h"
#include "../prototypes/painted3d/village.h"
#include "../src/edit/vector_import.h"
#include "../src/util/png_writer.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace painted3d;

namespace {

/// Rectangles facing +z, each a part of its own: a wall at each depth, with
/// half its width and height.
Model walls(const std::vector<std::pair<double, double>>& given)
{
    Model model;
    model.materials.push_back({"wall", {0.5f, 0.5f, 0.5f}});
    for (const auto& [z, half] : given)
    {
        const uint32_t base = static_cast<uint32_t>(model.positions.size());
        const uint32_t part = static_cast<uint32_t>(model.parts.size());
        for (const auto& [x, y] : {std::pair(-1, -1), std::pair(1, -1), std::pair(1, 1), std::pair(-1, 1)})
            model.positions.push_back({x * half, y * half, z});
        model.parts.push_back({"wall", static_cast<uint32_t>(model.triangles.size()), 2, {}});
        model.triangles.push_back({base, base + 1, base + 2, 0, part});
        model.triangles.push_back({base, base + 2, base + 3, 0, part});
    }
    model.prepare();
    return model;
}

Camera cameraFrom(const Vec3& eye)
{
    Camera camera;
    camera.eye = eye;
    camera.width = 320;
    camera.height = 180;
    return camera;
}

/// A level drag through the middle of a 320 by 180 picture.
std::vector<fla::BrushSample> drag()
{
    std::vector<fla::BrushSample> pen;
    for (int i = 0; i <= 10; ++i)
    {
        fla::BrushSample sample;
        sample.x = 130.0 + i * 6.0;
        sample.y = 90.0;
        sample.time = i * 16.0;
        pen.push_back(sample);
    }
    return pen;
}

fla::BrushSettings roundBrush()
{
    fla::BrushSettings brush = fla::BrushSettings::inkDefaults();
    brush.size = 12.0;
    brush.stabilizer = 0.0;
    brush.smoothing = 0;
    brush.taperStart = brush.taperEnd = 0.0;
    return brush;
}

std::vector<SurfaceStroke> paintedOn(const Model& model, const Camera& view, int part = -1)
{
    PaintOptions options;
    options.part = part;
    return paint(model, view, drag(), roundBrush(), options);
}

int alphaAt(const Picture& picture, int x, int y)
{
    return picture.rgba[(static_cast<size_t>(y) * picture.width + x) * 4 + 3];
}

std::string temporary(const std::string& name)
{
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "phoenix_painted3d_tests";
    std::filesystem::create_directories(folder);
    return (folder / name).string();
}

const Model& village()
{
    static const Model model = [] {
        Model loaded;
        std::string error;
        if (!loadGltf(std::string(PHOENIX_PAINTED3D_DATA) + "/village.glb", loaded, error))
            std::printf("    %s\n", error.c_str());
        return loaded;
    }();
    return model;
}

/// The whole painting, as the fly-through draws it.
const std::vector<SurfaceStroke>& villageStrokes()
{
    static const std::vector<SurfaceStroke> strokes = paintVillage(village());
    return strokes;
}

} // namespace

TEST(painted3d_reads_gltf_with_embedded_data_and_node_transforms)
{
    // One triangle, (0,0,0) (1,0,0) (0,1,0), under a node scaled by two and a
    // parent moved five along x.
    const std::string path = temporary("triangle.gltf");
    std::ofstream(path, std::ios::binary) << R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
        "nodes":[{"translation":[5,0,0],"children":[1]},{"name":"sail","mesh":0,"scale":[2,2,2]}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0},"material":0}]}],
        "materials":[{"name":"cloth","pbrMetallicRoughness":{"baseColorFactor":[1,0.5,0.25,1]}}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}],
        "bufferViews":[{"buffer":0,"byteLength":36}],
        "buffers":[{"byteLength":36,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA"}]})";
    Model model;
    std::string error;
    CHECK(loadGltf(path, model, error));
    CHECK(model.triangles.size() == 1 && model.parts.size() == 1);
    if (model.triangles.size() != 1)
        return;
    CHECK(model.parts[0].name == "sail");
    CHECK(model.materials[model.triangles[0].material].name == "cloth");
    CHECK_NEAR(model.positions[1].x, 7.0);
    CHECK_NEAR(model.positions[2].y, 2.0);
    CHECK_NEAR(model.normal(0).z, 1.0);

    // With a material seen from both sides, a triangle for each.
    std::ifstream in(path, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();
    const std::string cloth = "\"name\":\"cloth\",";
    text.insert(text.find(cloth) + cloth.size(), "\"doubleSided\":true,");
    std::ofstream(path, std::ios::binary) << text;
    Model both;
    CHECK(loadGltf(path, both, error));
    CHECK(both.triangles.size() == 2);
    if (both.triangles.size() == 2)
        CHECK(std::fabs(both.normal(0).z - 1.0) < 1e-9 && std::fabs(both.normal(1).z + 1.0) < 1e-9);
}

TEST(painted3d_faces_seen_from_behind_are_not_there)
{
    // As looking into a room, or a sky, from outside: the wall between faces
    // away, and the paint goes on the one beyond it and shows.
    Model model = walls({{0.0, 3.0}, {2.0, 0.8}});
    for (size_t i = 2; i < 4; ++i)
        std::swap(model.triangles[i].b, model.triangles[i].c);
    model.prepare();
    const Camera view = cameraFrom({0, 0, 5});
    const std::vector<SurfaceStroke> strokes = paintedOn(model, view);
    CHECK(strokes.size() == 1 && strokes[0].part == 0);
    CHECK(render(model, strokes, view, RenderSettings()).size() == 1);
    // The guide shows what the brush would touch: from behind, only the
    // small wall, which faces that way.
    const Camera behind = cameraFrom({0, 0, -5});
    const Picture guide = guidePicture(model, behind);
    CHECK(alphaAt(guide, 160, 90) == 255);
    CHECK(alphaAt(guide, 40, 90) == 0);
    CHECK(alphaAt(guidePicture(model, view), 100, 90) == 255);
}

TEST(painted3d_refuses_damaged_models)
{
    std::ifstream in(std::string(PHOENIX_PAINTED3D_DATA) + "/village.glb", std::ios::binary);
    const std::string whole((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(whole.size() > 1000);
    const std::string path = temporary("damaged.glb");
    for (const size_t size : {size_t(0), size_t(10), size_t(30), whole.size() / 2, whole.size() - 100})
    {
        std::ofstream(path, std::ios::binary).write(whole.data(), static_cast<std::streamsize>(size));
        Model model;
        std::string error;
        CHECK(!loadGltf(path, model, error));
        CHECK(!error.empty());
    }
    // A triangle that uses a point past the end.
    std::ofstream(path, std::ios::binary) << R"({"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},{"bufferView":0,"componentType":5123,"count":18,"type":"SCALAR"}],
        "bufferViews":[{"buffer":0,"byteLength":36}],
        "buffers":[{"byteLength":36,"uri":"data:;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA"}]})";
    Model model;
    std::string error;
    CHECK(!loadGltf(path, model, error));
}

TEST(painted3d_stroke_shows_where_it_was_painted)
{
    const Model model = walls({{0.0, 3.0}});
    const Camera view = cameraFrom({0, 0, 5});
    const std::vector<SurfaceStroke> strokes = paintedOn(model, view);
    CHECK(strokes.size() == 1);
    const std::vector<PaintedShape> shapes = render(model, strokes, view, RenderSettings());
    CHECK(shapes.size() == 1);
    if (shapes.size() != 1)
        return;
    // The drag ran from 130 to 190 at a height of 90 with a brush 12 across.
    CHECK(std::fabs(shapes[0].left - 124.0f) < 1.0f && std::fabs(shapes[0].right - 196.0f) < 1.0f);
    CHECK(std::fabs(shapes[0].top - 84.0f) < 1.0f && std::fabs(shapes[0].bottom - 96.0f) < 1.0f);
    // And from twice as far, half the size.
    const std::vector<PaintedShape> far = render(model, strokes, cameraFrom({0, 0, 10}), RenderSettings());
    CHECK(far.size() == 1 && std::fabs(far[0].right - far[0].left - 36.0f) < 1.0f);
}

TEST(painted3d_model_hides_strokes_but_is_not_drawn)
{
    // A small wall in front of a big one, paint on the big one only.
    const Model model = walls({{0.0, 3.0}, {2.0, 0.8}});
    const std::vector<SurfaceStroke> strokes = paintedOn(model, cameraFrom({0, 0, 5}), 0);
    CHECK(strokes.size() == 1);
    CHECK(render(model, strokes, cameraFrom({0, 0, 5}), RenderSettings()).empty());
    RenderSettings open;
    open.occlusion = false;
    CHECK(render(model, strokes, cameraFrom({0, 0, 5}), open).size() == 1);
    // From the side, past the small wall, it shows; from behind it doesn't.
    CHECK(render(model, strokes, cameraFrom({6, 0, 5}), RenderSettings()).size() == 1);
    CHECK(render(model, strokes, cameraFrom({0, 0, -5}), RenderSettings()).empty());
    // Nothing is painted where there is no paint, walls or not.
    const Picture picture = rasterize(render(model, strokes, cameraFrom({6, 0, 5}), RenderSettings()), 320, 180);
    CHECK(std::count_if(picture.rgba.begin(), picture.rgba.end(), [](uint8_t v) { return v != 0; }) < 320 * 180);
    CHECK(alphaAt(picture, 160, 20) == 0);
}

TEST(painted3d_stroke_comes_from_behind_gradually)
{
    const Model model = walls({{0.0, 3.0}, {2.0, 0.8}});
    const std::vector<SurfaceStroke> strokes = paintedOn(model, cameraFrom({0, 0, 5}), 0);
    double last = 0.0;
    double biggest = 0.0;
    double most = 0.0;
    // A centimeter at a time, in a picture big enough that a pixel's step in
    // the wall's edge is small beside a dab.
    for (int i = 0; i <= 400; ++i)
    {
        Camera camera = cameraFrom({i * 0.01, 0, 5});
        camera.width = 960;
        camera.height = 540;
        const Picture picture = rasterize(render(model, strokes, camera, RenderSettings()), camera.width, camera.height);
        double covered = 0.0;
        for (size_t k = 3; k < picture.rgba.size(); k += 4)
            covered += picture.rgba[k] / 255.0;
        biggest = std::max(biggest, std::fabs(covered - last));
        most = std::max(most, covered);
        last = covered;
    }
    CHECK(most > 2700.0);
    CHECK(biggest < most * 0.08);
    if (biggest >= most * 0.08)
        std::printf("    biggest jump %.1f of %.1f\n", biggest, most);
}

TEST(painted3d_paint_follows_the_model)
{
    Model model = walls({{0.0, 3.0}});
    const Camera view = cameraFrom({0, 0, 5});
    const std::vector<SurfaceStroke> strokes = paintedOn(model, view);
    const std::vector<PaintedShape> before = render(model, strokes, view, RenderSettings());
    for (Vec3& p : model.positions)
        p = p + Vec3{0.5, 0.0, 0.0};
    model.prepare();
    const std::vector<PaintedShape> after = render(model, strokes, view, RenderSettings());
    CHECK(before.size() == 1 && after.size() == 1);
    if (before.size() != 1 || after.size() != 1)
        return;
    // Half a unit, five away.
    const double pixels = 0.5 / 5.0 * 90.0 / std::tan(45.0 * 3.14159265358979 / 360.0);
    CHECK(std::fabs(after[0].left - before[0].left - pixels) < 0.5);
}

TEST(painted3d_objects_never_restack_in_sight)
{
    // Two walls apart: the nearer goes last, from either side.
    const Model apart = walls({{0.0, 1.0}, {-2.0, 3.0}});
    CHECK((objectOrder(apart, {0.0, 0.0, 5.0}) == std::vector<uint32_t>{1, 0}));
    CHECK((objectOrder(apart, {0.0, 0.0, -5.0}) == std::vector<uint32_t>{0, 1}));

    // The village's ground and water run into each other, so whichever goes
    // first has to go first all the way. By their farthest points they
    // changed places in the fourth second and a strip of the picture jumped.
    const Model& model = village();
    const auto named = [&](const std::string& name) {
        return static_cast<uint32_t>(std::find_if(model.parts.begin(), model.parts.end(),
                                         [&](const Part& part) { return part.name == name; })
            - model.parts.begin());
    };
    const uint32_t ground = named("ground");
    const uint32_t water = named("water");
    CHECK(ground < model.parts.size() && water < model.parts.size());
    int groundFirst = 0;
    const int stops = 200;
    for (int i = 0; i <= stops; ++i)
    {
        const std::vector<uint32_t> order = objectOrder(model, cameraAt(villageFlight(), villageFlightLength() * i / stops, 320, 180).eye);
        CHECK(order.size() == model.parts.size());
        groundFirst += std::find(order.begin(), order.end(), ground) < std::find(order.begin(), order.end(), water);
    }
    CHECK(groundFirst == 0 || groundFirst == stops + 1);
}

TEST(painted3d_masks_and_edges)
{
    // Off the edge of a wall 0.4 either side: the stroke ends there, or runs
    // on as far as it is let.
    const Model model = walls({{0.0, 0.4}});
    const Camera view = cameraFrom({0, 0, 5});
    PaintOptions options;
    const std::vector<SurfaceStroke> ends = paint(model, view, drag(), roundBrush(), options);
    options.overshoot = 0.2;
    const std::vector<SurfaceStroke> runs = paint(model, view, drag(), roundBrush(), options);
    CHECK(ends.size() == 1 && runs.size() == 1);
    if (ends.size() == 1 && runs.size() == 1)
        CHECK(render(model, runs, view, RenderSettings())[0].right > render(model, ends, view, RenderSettings())[0].right + 3.0f);
    options.material = 7;
    CHECK(paint(model, view, drag(), roundBrush(), options).empty());
}

/// A level drag by hand at a height in a 320 by 180 picture.
void dragBy(Painting& painting, const Camera& view, const HandBrush& brush, double y)
{
    for (int i = 0; i <= 10; ++i)
    {
        fla::BrushSample sample;
        sample.x = 110.0 + i * 10.0;
        sample.y = y;
        sample.time = i * 16.0;
        i == 0 ? static_cast<void>(painting.begin(view, brush, sample)) : painting.extend(sample);
    }
    painting.finish();
}

TEST(painted3d_hand_painting_undoes_and_redoes)
{
    const Model model = walls({{0.0, 2.0}});
    const Camera view = cameraFrom({0.0, 0.0, 5.0});
    HandBrush brush;
    brush.size = 14.0;
    Painting painting(model);
    CHECK(!painting.canUndo() && !painting.changed());
    // Off the model nothing begins.
    fla::BrushSample away;
    away.x = away.y = 2.0;
    CHECK(!painting.begin(view, brush, away));

    dragBy(painting, view, brush, 80.0);
    dragBy(painting, view, brush, 90.0);
    CHECK(painting.strokes().size() == 2);
    CHECK(painting.undo() == 1 && painting.strokes().size() == 1);
    CHECK(painting.redo() == 1 && painting.strokes().size() == 2 && !painting.canRedo());

    // Where the two cross, only the upper is rubbed out in one rub.
    painting.beginErase();
    CHECK(painting.erase(view, 160.0, 85.0) == 1);
    CHECK(painting.erase(view, 162.0, 85.0) == -1);
    painting.finishErase();
    CHECK(painting.strokes()[1].hidden && !painting.strokes()[0].hidden);
    CHECK(strokeAt(model, painting.strokes(), view, 160.0, 85.0) == 0);
    CHECK(strokeAt(model, painting.strokes(), view, 160.0, 120.0) == -1);
    CHECK(painting.undo() == 1 && !painting.strokes()[1].hidden);
    // Painting on drops what was undone.
    dragBy(painting, view, brush, 100.0);
    CHECK(!painting.canRedo() && painting.strokes().size() == 3);
}

TEST(painted3d_a_kept_painting_shares_its_strokes)
{
    const Model model = walls({{0.0, 2.0}});
    const Camera view = cameraFrom({0.0, 0.0, 5.0});
    Painting painting(model, paintedOn(model, view));
    CHECK(!painting.strokes().empty());
    const auto kept = painting.snapshot();
    const size_t count = kept->size();
    // Going on takes no copy of the dabs, and leaves what was kept alone.
    const std::vector<fla::BrushSample> pen = drag();
    CHECK(painting.begin(view, HandBrush(), pen.front()));
    for (const fla::BrushSample& sample : pen)
        painting.extend(sample);
    painting.finish();
    CHECK(painting.strokes().size() > count && kept->size() == count);
    CHECK(painting.strokes()[0].dabs.data() == (*kept)[0].dabs.data());
    SurfaceStroke changed = (*kept)[0];
    changed.dabs.own()[0].u += 1.0f;
    CHECK(changed.dabs.data() != (*kept)[0].dabs.data() && changed.dabs[0].u != (*kept)[0].dabs[0].u);
    // Fewer dabs along a straight stroke draw the same.
    std::vector<SurfaceStroke> few = *kept;
    size_t before = 0;
    size_t after = 0;
    for (SurfaceStroke& stroke : few)
    {
        before += stroke.dabs.size();
        stroke.dabs = thinned(model, stroke.dabs);
        stroke.bristles = 0;
        after += stroke.dabs.size();
    }
    std::vector<SurfaceStroke> many = *kept;
    for (SurfaceStroke& stroke : many)
        stroke.bristles = 0;
    CHECK(after < before && after >= 2);
    const Picture a = rasterize(render(model, many, view, RenderSettings()), view.width, view.height);
    const Picture b = rasterize(render(model, few, view, RenderSettings()), view.width, view.height);
    double apart = 0.0;
    double all = 0.0;
    for (size_t i = 3; i < a.rgba.size(); i += 4)
    {
        apart += std::abs(a.rgba[i] - b.rgba[i]);
        all += a.rgba[i];
    }
    CHECK(all > 0.0 && apart < 0.02 * all);
}

TEST(painted3d_draws_a_part_of_a_picture)
{
    const Model model = walls({{0.0, 3.0}, {2.0, 0.8}});
    Camera view = cameraFrom({1.0, 0.6, 7.0});
    view.width = 640;
    view.height = 360;
    Painting painting(model);
    HandBrush brush;
    brush.size = 16.0;
    for (double y = 60.0; y < 300.0; y += 20.0)
    {
        painting.begin(view, brush, {200.0, y});
        for (double x = 210.0; x < 460.0; x += 10.0)
            painting.extend({x, y});
        painting.finish();
    }
    const Camera part = view.part(250, 130, 200, 120);
    const Picture all = rasterize(render(model, painting.strokes(), view, RenderSettings()), view.width, view.height);
    const Picture cut = rasterize(render(model, painting.strokes(), part, RenderSettings()), part.width, part.height);
    double apart = 0.0;
    double shown = 0.0;
    for (int y = 2; y < part.height - 2; ++y)
        for (int x = 2; x < part.width - 2; ++x)
        {
            const int whole = all.rgba[(static_cast<size_t>(y + 130) * view.width + x + 250) * 4 + 3];
            const int own = cut.rgba[(static_cast<size_t>(y) * part.width + x) * 4 + 3];
            apart += std::abs(whole - own);
            shown += whole;
        }
    CHECK(shown > 0.0 && apart < 0.02 * shown);
    CHECK(strokeAt(model, painting.strokes(), view, 330.0, 200.0) == strokeAt(model, painting.strokes(), part, 80.0, 70.0));
}

TEST(painted3d_finds_what_the_camera_sees_bare)
{
    const Model model = walls({{0.0, 1.0}});
    const Camera view = cameraFrom({0.0, 0.0, 5.0});
    // The left half painted, more or less.
    Painting painting(model);
    HandBrush brush;
    brush.size = 12.0;
    for (double y = 50.0; y < 131.0; y += 6.0)
    {
        CHECK(painting.begin(view, brush, {130.0, y}));
        painting.extend({145.0, y});
        painting.extend({158.0, y});
        painting.finish();
    }
    const auto look = [&](const std::vector<SurfaceStroke>& strokes) {
        BareSpots spots(model);
        for (const double x : {0.0, 0.3, 0.6})
        {
            const Camera from = cameraFrom({x, 0.0, 5.0});
            spots.look(from, rasterize(render(model, strokes, from, RenderSettings()), from.width, from.height));
        }
        return spots.marks({1.0f, 0.0f, 0.5f});
    };
    std::vector<SurfaceStroke> marks = look(painting.strokes());
    CHECK(marks.size() > 200);
    size_t right = 0;
    for (const SurfaceStroke& mark : marks)
        right += model.at(mark.dabs[0]).x > 0.0;
    CHECK(right > marks.size() * 8 / 10);
    // The same places are marked once, however often they are seen.
    BareSpots again(model);
    for (int i = 0; i < 5; ++i)
        again.look(view, rasterize({}, view.width, view.height));
    CHECK(again.marks({}).size() < 90 * 90);
    // Painting over them takes them away.
    std::vector<SurfaceStroke> over;
    for (double y = 50.0; y < 131.0; y += 6.0)
    {
        painting.begin(view, brush, {162.0, y});
        painting.extend({180.0, y});
        painting.extend({200.0, y});
        painting.finish();
        over.push_back(painting.strokes().back());
    }
    const size_t before = marks.size();
    BareSpots::cover(model, over, marks);
    CHECK(marks.size() < before / 3);
}

TEST(painted3d_paints_above_the_surface_and_in_the_air)
{
    // A wall 2 wide, which is 72 pixels of the picture.
    const Model model = walls({{0.0, 1.0}});
    const Camera view = cameraFrom({0.0, 0.0, 5.0});
    Hit hit = model.nearest({0.25, 0.5, 2.0});
    CHECK(hit.found && std::fabs(hit.distance - 2.0) < 1e-9);
    hit = model.nearest({4.0, 0.5, 4.0});
    CHECK(hit.found && std::fabs(hit.distance - 5.0) < 1e-9);
    CHECK(!model.nearest({4.0, 0.5, 4.0}, 4.9).found);
    SurfaceDab dab;
    model.anchor(dab, 1, {3.0, -2.0, 0.75});
    CHECK(length(model.at(dab) - Vec3{3.0, -2.0, 0.75}) < 1e-6);
    // Above: from over it to past its edge, never farther from it.
    Painting painting(model);
    HandBrush brush;
    brush.size = 10.0;
    brush.on = HandBrush::On::Above;
    brush.height = 1.0;
    const double wide = 10.0 * 5.0 * std::tan(45.0 * 3.14159265358979 / 360.0) / 90.0;
    const double edge = 160.0 + 90.0 / std::tan(45.0 * 3.14159265358979 / 360.0) / 5.0;
    CHECK(painting.begin(view, brush, {160.0, 90.0}));
    for (double x = 164.0; x < 260.0; x += 4.0)
        painting.extend({x, 90.0});
    painting.finish();
    CHECK(painting.strokes().size() == 1);
    double farthest = 0.0;
    for (const SurfaceDab& one : painting.strokes()[0].dabs)
    {
        const Vec3 at = model.at(one);
        CHECK(std::fabs(model.nearest(at).distance - wide) < 0.05 * wide);
        farthest = std::max(farthest, at.x);
    }
    CHECK(farthest > 1.0 + 0.5 * wide && farthest < 1.0 + 1.1 * wide);
    // In the air: from beside it, as far off as it is.
    brush.on = HandBrush::On::Air;
    CHECK(painting.begin(view, brush, {edge + 40.0, 60.0}));
    for (double y = 64.0; y < 110.0; y += 4.0)
        painting.extend({edge + 40.0, y});
    painting.finish();
    CHECK(painting.strokes().size() == 2 && painting.strokes()[1].standing);
    for (const SurfaceDab& one : painting.strokes()[1].dabs)
        CHECK(std::fabs(model.at(one).z) < 0.8 && model.at(one).x > 1.5);
    // It is seen there, and from behind.
    const auto shows = [&](const Camera& from, double x, double y) { return strokeAt(model, painting.strokes(), from, x, y); };
    CHECK(shows(view, edge + 40.0, 85.0) == 1);
    const Camera behind = cameraFrom({0.0, 0.0, -5.0});
    const std::vector<fla::Point> there = seenAlong(model, behind, painting.strokes()[1], 0);
    CHECK(there.size() > 1 && shows(behind, there[there.size() / 2].x, there[there.size() / 2].y) == 1);
    // On the surface there is nothing there to paint on.
    brush.on = HandBrush::On::Surface;
    CHECK(!painting.begin(view, brush, {edge + 40.0, 60.0}));
}

TEST(painted3d_strokes_are_changed_after_they_are_painted)
{
    const Model model = walls({{0.0, 2.0}});
    const Camera view = cameraFrom({0.0, 0.0, 5.0});
    Painting painting(model);
    HandBrush brush;
    brush.size = 10.0;
    for (const double y : {60.0, 90.0, 120.0})
    {
        painting.begin(view, brush, {120.0, y});
        for (double x = 124.0; x <= 200.0; x += 4.0)
            painting.extend({x, y});
        painting.finish();
    }
    const auto at = [&](double x, double y) { return strokeAt(model, painting.strokes(), view, x, y); };
    CHECK(at(160.0, 90.0) == 1);
    // Bent in its middle, its ends stay.
    const SurfaceStroke bent = pulled(model, view, painting.strokes()[1], 0, 160.0, 90.0, 0.0, -20.0, 30.0);
    CHECK(painting.replace({{1, bent}}) == 1);
    CHECK(at(160.0, 70.0) == 1 && at(160.0, 90.0) == -1 && at(124.0, 90.0) == 1 && at(196.0, 90.0) == 1);
    // Moved as a whole.
    painting.replace({{2, pulled(model, view, painting.strokes()[2], 0, 160.0, 120.0, 0.0, 15.0, 0.0)}});
    CHECK(at(124.0, 135.0) == 2 && at(196.0, 135.0) == 2 && at(160.0, 120.0) == -1);
    const std::vector<fla::Point> seen = seenAlong(model, view, painting.strokes()[2], 0);
    CHECK(seen.size() == painting.strokes()[2].dabs.size() && std::fabs(seen.front().y - 135.0) < 0.5);
    SurfaceStroke red = painting.strokes()[0];
    red.color = {1.0f, 0.0f, 0.0f};
    painting.replace({{0, red}});
    CHECK(painting.eraseAll({0, 1}) == 0 && at(160.0, 60.0) == -1);
    CHECK(painting.undo() == 0 && at(160.0, 60.0) == 0 && painting.strokes()[0].color.g == 0.0f);
    CHECK(painting.undo() == 0 && painting.strokes()[0].color.g > 0.0f);
    CHECK(painting.undo() == 2 && at(160.0, 120.0) == 2);
    CHECK(painting.undo() == 1 && at(160.0, 90.0) == 1);
    CHECK(painting.redo() == 1 && painting.redo() == 2 && painting.redo() == 0);
    CHECK(at(160.0, 70.0) == 1 && at(124.0, 135.0) == 2 && painting.strokes()[0].color.g == 0.0f);
}

TEST(painted3d_hand_painting_keeps_to_an_object)
{
    // A small wall before a large one; the drag begins on the small one.
    const Model model = walls({{1.0, 0.6}, {0.0, 3.0}});
    const Camera view = cameraFrom({0.0, 0.0, 6.0});
    HandBrush brush;
    brush.size = 6.0;
    const auto partsOf = [&](bool keep) {
        brush.keepToObject = keep;
        Painting painting(model);
        fla::BrushSample sample;
        sample.y = 90.0;
        for (int i = 0; i <= 10; ++i)
        {
            sample.x = 160.0 + i * 8.0;
            sample.time = i * 16.0;
            i == 0 ? static_cast<void>(painting.begin(view, brush, sample)) : painting.extend(sample);
        }
        painting.finish();
        std::vector<int> found(2, 0);
        for (const SurfaceStroke& stroke : painting.strokes())
            ++found[stroke.part];
        return found;
    };
    CHECK((partsOf(true) == std::vector<int>{1, 0}));
    CHECK(partsOf(false)[1] > 0);
}

TEST(painted3d_paintings_are_saved_and_refuse_damage)
{
    const Model model = walls({{0.0, 2.0}});
    const Camera view = cameraFrom({0.0, 0.0, 5.0});
    HandBrush brush;
    brush.opacity = 0.5f;
    Painting painting(model);
    dragBy(painting, view, brush, 60.0);
    dragBy(painting, view, brush, 90.0);
    painting.beginErase();
    CHECK(painting.erase(view, 160.0, 60.0) == 0);
    painting.finishErase();
    const std::string path = temporary("wall.paint3d");
    std::string error;
    CHECK(painting.changed());
    CHECK(painting.save(path, "wall.glb", error) && !painting.changed());
    std::string modelPath;
    CHECK(Painting::modelOf(path, modelPath, error) && modelPath == "wall.glb");
    Painting again(model);
    CHECK(again.open(path, error) && !again.changed());
    CHECK(again.strokes().size() == 1);
    if (again.strokes().size() == 1)
    {
        const SurfaceStroke& a = painting.strokes()[1];
        const SurfaceStroke& b = again.strokes()[0];
        CHECK(a.seed == b.seed && a.opacity == b.opacity && a.bristles == b.bristles && a.dabs.size() == b.dabs.size());
        CHECK(std::memcmp(a.dabs.data(), b.dabs.data(), a.dabs.size() * sizeof(SurfaceDab)) == 0);
    }
    // Not for another model, and never past the end of a file cut short.
    Painting other(village());
    CHECK(!other.open(path, error));
    std::ifstream in(path, std::ios::binary);
    const std::string whole((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();
    for (size_t size = 0; size < whole.size(); size += 7)
    {
        std::ofstream(path, std::ios::binary).write(whole.data(), static_cast<std::streamsize>(size));
        CHECK(!again.open(path, error));
    }
    CHECK(again.strokes().size() == 1);
}

TEST(painted3d_camera_passes_through_its_keys)
{
    const std::vector<CameraKey> keys = villageFlight();
    for (const CameraKey& key : keys)
    {
        const Camera camera = cameraAt(keys, key.time, 320, 180);
        CHECK(length(camera.eye - key.eye) < 1e-6 && length(camera.target - key.target) < 1e-6);
    }
    // Never a jump, and never into the ground.
    Vec3 last = keys.front().eye;
    for (double time = 0.0; time <= villageFlightLength(); time += 1.0 / 24.0)
    {
        const Camera camera = cameraAt(keys, time, 320, 180);
        CHECK(length(camera.eye - last) < 1.5);
        CHECK(village().raycast(camera.eye, {0.0, -1.0, 0.0}, 0.0, 100.0).found);
        last = camera.eye;
    }
}

TEST(painted3d_village_is_painted_the_same_each_time)
{
    VillagePaint light;
    light.density = 0.05;
    const std::vector<SurfaceStroke> one = paintVillage(village(), light);
    const std::vector<SurfaceStroke> two = paintVillage(village(), light);
    CHECK(!one.empty() && one.size() == two.size());
    bool same = one.size() == two.size();
    for (size_t i = 0; same && i < one.size(); ++i)
        same = one[i].dabs.size() == two[i].dabs.size() && one[i].seed == two[i].seed && one[i].color.r == two[i].color.r
            && std::memcmp(one[i].dabs.data(), two[i].dabs.data(), one[i].dabs.size() * sizeof(SurfaceDab)) == 0;
    CHECK(same);
}

/// The fly-through of the painted village. The model is never drawn, so
/// whatever is in the picture is paint: there has to be paint nearly
/// everywhere, on every kind of surface, and it has to hold still.
/// PHOENIX_PAINTED3D_OUT names a folder to keep the pictures in.
TEST(painted3d_flies_through_the_painted_village)
{
    const Model& model = village();
    const std::vector<SurfaceStroke>& strokes = villageStrokes();
    CHECK(model.parts.size() > 100);
    CHECK(strokes.size() > 100000);
    std::vector<int> painted(model.materials.size(), 0);
    for (const SurfaceStroke& stroke : strokes)
        ++painted[model.triangles[stroke.dabs.front().triangle].material];
    // The last is for triangles with none.
    for (size_t i = 0; i + 1 < painted.size(); ++i)
        CHECK(painted[i] > 0);

    const char* keep = std::getenv("PHOENIX_PAINTED3D_OUT");
    if (keep)
        std::filesystem::create_directories(keep);
    const std::vector<CameraKey> flight = villageFlight();
    const int stops = 10;
    for (int i = 0; i < stops; ++i)
    {
        const double time = villageFlightLength() * i / (stops - 1);
        const Camera camera = cameraAt(flight, time, 640, 360);
        const std::vector<PaintedShape> shapes = render(model, strokes, camera, villageAir());
        const Picture picture = rasterize(shapes, camera.width, camera.height);
        size_t bare = 0;
        for (size_t k = 3; k < picture.rgba.size(); k += 4)
            bare += picture.rgba[k] < 128;
        const double share = static_cast<double>(bare) / (camera.width * camera.height);
        CHECK(share < 0.01);

        // A hundredth of a frame later hardly a pixel may have changed: more
        // would be strokes popping in and out.
        const Camera next = cameraAt(flight, time + (i + 1 < stops ? 1.0 : -1.0) / 2400.0, camera.width, camera.height);
        const Picture after = rasterize(render(model, strokes, next, villageAir()), camera.width, camera.height);
        size_t changed = 0;
        for (size_t k = 0; k < picture.rgba.size(); k += 4)
            changed += std::max({std::abs(picture.rgba[k] - after.rgba[k]), std::abs(picture.rgba[k + 1] - after.rgba[k + 1]),
                           std::abs(picture.rgba[k + 2] - after.rgba[k + 2])})
                > 45;
        const double popped = static_cast<double>(changed) / (camera.width * camera.height);
        CHECK(popped < 0.002);
        if (keep)
        {
            const std::string name = std::string(keep) + "/village" + std::to_string(i);
            CHECK(savePng(picture, name + ".png"));
            std::printf("    stop %d: %zu shapes, %.3f%% bare, %.4f%% changed\n", i, shapes.size(), share * 100.0, popped * 100.0);
        }
    }
}

TEST(painted3d_frames_are_vector_art)
{
    // A small frame goes out as SVG and comes back into Phoenix as shapes.
    const Model& model = village();
    VillagePaint light;
    light.density = 0.05;
    const Camera camera = cameraAt(villageFlight(), 10.0, 320, 180);
    const std::vector<PaintedShape> shapes = render(model, paintVillage(model, light), camera, villageAir());
    CHECK(shapes.size() > 100);
    const auto artwork = fla::vectors::readSvg(toSvg(shapes, camera.width, camera.height));
    CHECK(artwork.paths.size() == shapes.size());
    CHECK_NEAR(artwork.width, 320.0);
}

namespace {

/// A glTF file with its numbers in a file beside it.
struct Gltf
{
    std::string bytes;
    std::string views;
    std::string accessors;
    int count = 0;

    template <typename T>
    int add(const std::vector<T>& values, const char* type, int kind, int width)
    {
        const std::string comma = count ? "," : "";
        while (bytes.size() % 4)
            bytes += '\0';
        views += comma + R"({"buffer":0,"byteOffset":)" + std::to_string(bytes.size()) + R"(,"byteLength":)"
            + std::to_string(values.size() * sizeof(T)) + "}";
        accessors += comma + R"({"bufferView":)" + std::to_string(count) + R"(,"componentType":)" + std::to_string(kind) + R"(,"count":)"
            + std::to_string(values.size() / width) + R"(,"type":")" + type + "\"}";
        bytes.append(reinterpret_cast<const char*>(values.data()), values.size() * sizeof(T));
        return count++;
    }
    int floats(const std::vector<float>& values, const char* type, int width) { return add(values, type, 5126, width); }
    std::string write(const std::string& name, const std::string& rest)
    {
        std::ofstream(temporary(name + ".bin"), std::ios::binary) << bytes;
        const std::string path = temporary(name + ".gltf");
        std::ofstream(path, std::ios::binary) << R"({"asset":{"version":"2.0"},"scene":0,"buffers":[{"byteLength":)" << bytes.size()
            << R"(,"uri":")" << name << R"(.bin"}],"bufferViews":[)" << views << R"(],"accessors":[)" << accessors << "]," << rest << "}";
        return path;
    }
};

/// A square two across, facing +z.
const std::vector<float> kSquare{-1, -1, 0, 1, -1, 0, 1, 1, 0, -1, 1, 0};
const std::vector<uint16_t> kCorners{0, 1, 2, 0, 2, 3};

/// Two squares: one whose node goes ten along x in a second, turns a quarter
/// round z in the next half and doubles in size by a step, and one pulled up
/// at the top by a joint, with a shape that brings it nearer.
bool animated(Model& model)
{
    Gltf file;
    const int square = file.floats(kSquare, "VEC3", 3);
    const int corners = file.add(kCorners, "SCALAR", 5123, 1);
    const int joints = file.add(std::vector<uint8_t>{0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0}, "VEC4", 5121, 4);
    const int pulls = file.floats({1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0}, "VEC4", 4);
    const int nearer = file.floats({0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1}, "VEC3", 3);
    const int second = file.floats({0, 1}, "SCALAR", 1);
    const int later = file.floats({1, 1.5f}, "SCALAR", 1);
    const int along = file.floats({0, 0, 0, 10, 0, 0}, "VEC3", 3);
    const float half = std::sqrt(0.5f);
    const int quarter = file.floats({0, 0, 0, 1, 0, 0, half, half}, "VEC4", 4);
    const int doubled = file.floats({1, 1, 1, 2, 2, 2}, "VEC3", 3);
    const int up = file.floats({0, 0, 0, 0, 2, 0}, "VEC3", 3);
    // The curve through 0 and 1 with no slope at either.
    const int eased = file.floats({0, 0, 0, 0, 1, 0}, "SCALAR", 1);
    const auto n = [](int v) { return std::to_string(v); };
    const std::string path = file.write("animated",
        R"("scenes":[{"nodes":[0,1,2,3]}],"nodes":[{"name":"mover","mesh":0},{"name":"flag","mesh":1,"skin":0},{"name":"low"},{"name":"high"}],
        "skins":[{"joints":[2,3]}],"meshes":[{"primitives":[{"attributes":{"POSITION":)" + n(square) + R"(},"indices":)" + n(corners)
            + R"(}]},{"weights":[0.5],"primitives":[{"attributes":{"POSITION":)" + n(square) + R"(,"JOINTS_0":)" + n(joints) + R"(,"WEIGHTS_0":)"
            + n(pulls) + R"(},"indices":)" + n(corners) + R"(,"targets":[{"POSITION":)" + n(nearer) + R"(}]}]}],
        "animations":[{"name":"go","samplers":[{"input":)" + n(second) + R"(,"output":)" + n(along) + R"(},{"input":)" + n(later)
            + R"(,"output":)" + n(quarter) + R"(},{"input":)" + n(second) + R"(,"output":)" + n(doubled)
            + R"(,"interpolation":"STEP"}],"channels":[{"sampler":0,"target":{"node":0,"path":"translation"}},
            {"sampler":1,"target":{"node":0,"path":"rotation"}},{"sampler":2,"target":{"node":0,"path":"scale"}}]},
        {"samplers":[{"input":)" + n(second) + R"(,"output":)" + n(up) + R"(},{"input":)" + n(second) + R"(,"output":)" + n(eased)
            + R"(,"interpolation":"CUBICSPLINE"}],"channels":[{"sampler":0,"target":{"node":3,"path":"translation"}},
            {"sampler":1,"target":{"node":1,"path":"weights"}}]}])");
    std::string error;
    const bool read = loadGltf(path, model, error);
    if (!read)
        std::printf("    %s\n", error.c_str());
    return read;
}

/// The one item's pose at a time in a clip.
Pose playing(const Model& model, int clip, double time)
{
    ItemPose pose{model.items[0].home, time};
    pose.place.clip = clip;
    return {pose};
}

bool at(const Vec3& a, const Vec3& b)
{
    return length(a - b) < 1e-5;
}

} // namespace

TEST(painted3d_plays_gltf_animation)
{
    Model model;
    CHECK(animated(model));
    CHECK(model.items.size() == 1 && model.items[0].rig && model.items[0].rig->clips.size() == 2);
    if (model.items.size() != 1 || !model.items[0].rig || model.items[0].rig->clips.size() != 2)
        return;
    CHECK(model.items[0].home.clip == 0);
    CHECK(model.items[0].rig->clips[0].name == "go" && model.items[0].rig->clips[1].name == "Animation 2");
    CHECK_NEAR(model.items[0].rig->clips[0].length, 1.5);
    // The square's far corner, (1, 1).
    model.pose(playing(model, 0, 0.5));
    CHECK(at(model.positions[2], {6.0, 1.0, 0.0}));
    CHECK_NEAR(model.stretch(0), 1.0);
    model.pose(playing(model, 0, 1.25));
    CHECK(at(model.positions[2], {10.0, 2.0 * std::sqrt(2.0), 0.0}));
    CHECK_NEAR(model.stretch(0), 2.0);
    model.pose(playing(model, 0, 9.0));
    CHECK(at(model.positions[2], {8.0, 2.0, 0.0}));
    // The skin's top goes up and its foot stays, and its shape comes in.
    model.pose(playing(model, 1, 0.0));
    CHECK(at(model.positions[6], {1.0, 1.0, 0.0}));
    model.pose(playing(model, 1, 0.5));
    CHECK(at(model.positions[6], {1.0, 2.0, 0.5}) && at(model.positions[4], {-1.0, -1.0, 0.5}));
    // With none playing it is as it was made, its shape at the file's half.
    model.pose(playing(model, -1, 0.0));
    CHECK(at(model.positions[6], {1.0, 1.0, 0.5}) && at(model.positions[2], {1.0, 1.0, 0.0}));
    CHECK(model.positions == model.atRest());

    // It can still be searched, and says what moved.
    const uint64_t before = model.moved();
    model.pose(playing(model, 0, 1.0));
    CHECK(model.moved() > before);
    CHECK(model.raycast({10.0, 0.0, 5.0}, {0.0, 0.0, -1.0}, 0.0, 100.0).found);
    CHECK(model.raycast({0.0, 0.0, 5.0}, {0.0, 0.0, -1.0}, 0.0, 100.0, 0).found == false);
    const uint64_t after = model.moved();
    model.pose(playing(model, 0, 1.0));
    CHECK(model.moved() == after);
}

TEST(painted3d_goes_over_from_a_clip_to_another)
{
    Model model;
    CHECK(animated(model));
    const auto mixing = [&](std::vector<Rig::Playing> before, int clip, double time, double share) {
        Pose pose = playing(model, clip, time);
        pose[0].before = std::move(before);
        pose[0].share = share;
        model.pose(pose);
    };
    // Moves are halfway, and what a clip leaves alone is as it was made.
    mixing({{0, 0.5, 1.0}}, 1, 0.5, 0.5);
    CHECK(at(model.positions[2], {3.5, 1.0, 0.0}));
    CHECK(at(model.positions[6], {1.0, 1.5, 0.5}));
    // Half of a quarter turn is an eighth, and the square keeps its shape;
    // its size, 2 against 1, is halfway too.
    mixing({{0, 1.5, 1.0}}, 1, 0.0, 0.5);
    CHECK_NEAR(length(model.positions[2] - model.positions[1]), 3.0);
    CHECK(at(model.positions[2], {5.0, 1.5 * std::sqrt(2.0), 0.0}));
    // At either end it is the one alone, also to and from none.
    for (const int clip : {-1, 0, 1})
        for (const int other : {-1, 0, 1})
        {
            model.pose(playing(model, clip, clip < 0 ? 0.0 : 0.75));
            const std::vector<Vec3> alone = model.positions;
            mixing({{clip, 0.75, 1.0}}, other, 0.25, 0.0);
            for (size_t i = 0; i < alone.size(); ++i)
                CHECK(at(model.positions[i], alone[i]));
            mixing({{other, 0.25, 1.0}}, clip, 0.75, 1.0);
            for (size_t i = 0; i < alone.size(); ++i)
                CHECK(at(model.positions[i], alone[i]));
        }
    // Three: the second takes half of the first's place, the third half of both.
    mixing({{-1, 0.0, 1.0}, {0, 0.8, 0.5}}, -1, 0.0, 0.5);
    CHECK(at(model.positions[2], {3.0, 1.0, 0.0}));
    // One that isn't there is none.
    mixing({{9, 4.0, 1.0}}, 0, 0.5, 0.5);
    CHECK(at(model.positions[2], {3.5, 1.0, 0.0}));
    // The same again moves nothing; another share does.
    const uint64_t before = model.moved();
    mixing({{9, 4.0, 1.0}}, 0, 0.5, 0.5);
    CHECK(model.moved() == before);
    mixing({{9, 4.0, 1.0}}, 0, 0.5, 0.6);
    CHECK(model.moved() > before);
}

TEST(painted3d_paint_goes_with_what_it_is_on)
{
    Model model;
    CHECK(animated(model));
    // Painted while it is twice its size, a dab is kept at the size it has
    // at rest, so it shows on the stage as wide as it was painted.
    model.pose(playing(model, 0, 1.0));
    const Camera there = cameraFrom({10.0, 0.0, 9.0});
    Camera view = there;
    view.target = {10.0, 0.0, 0.0};
    const std::vector<SurfaceStroke> large = paintedOn(model, view, 0);
    model.pose(playing(model, 0, 0.0));
    const std::vector<SurfaceStroke> small = paintedOn(model, cameraFrom({0.0, 0.0, 9.0}), 0);
    CHECK(!large.empty() && !small.empty());
    if (large.empty() || small.empty())
        return;
    CHECK_NEAR(large[0].dabs[5].width * 2.0, small[0].dabs[5].width);
    const auto covered = [&](const std::vector<SurfaceStroke>& strokes, const Camera& camera) {
        const Picture picture = rasterize(render(model, strokes, camera, {}), camera.width, camera.height);
        double sum = 0.0, x = 0.0;
        for (int i = 0; i < picture.width * picture.height; ++i)
        {
            sum += picture.rgba[static_cast<size_t>(i) * 4 + 3] / 255.0;
            x += picture.rgba[static_cast<size_t>(i) * 4 + 3] / 255.0 * (i % picture.width);
        }
        return std::pair(sum, sum > 0.0 ? x / sum : 0.0);
    };
    // On its own model it is where the hand put it, four times as large
    // when the model is twice as big, and gone with a model that is hidden.
    // Measured halfway, where the other square is not before it.
    model.pose(playing(model, 0, 0.5));
    Camera halfway = cameraFrom({5.0, 0.0, 9.0});
    halfway.target = {5.0, 0.0, 0.0};
    const auto one = covered(small, halfway);
    model.pose(playing(model, 0, 1.0));
    const auto two = covered(small, view);
    CHECK(one.first > 100.0);
    CHECK(std::fabs(two.first / one.first - 4.0) < 0.15);
    CHECK(std::fabs(one.second - 160.0) < 2.0 && std::fabs(two.second - 160.0) < 3.0);
    Pose hidden = playing(model, 0, 1.0);
    hidden[0].place.shown = false;
    model.pose(hidden);
    CHECK(covered(small, view).first == 0.0);
    CHECK(!model.raycast(view.eye, {0.0, 0.0, -1.0}, 0.0, 100.0).found);
}

TEST(painted3d_joined_models_are_placed_apart)
{
    const Model wall = walls({{0.0, 2.0}});
    Model moving;
    CHECK(animated(moving));
    Placement home = moving.items[0].home;
    home.at = {5.0, 0.0, 0.0};
    home.scale = 0.5;
    Model both = joined(wall, moving, home);
    CHECK(both.items.size() == 2 && both.parts.size() == 3 && both.triangles.size() == 6);
    CHECK(both.itemOf(0) == 0 && both.itemOf(2) == 1);
    CHECK(both.triangles[0].a == wall.triangles[0].a && both.positions[0] == wall.positions[0]);
    // It stands at home, at the start of its clip.
    CHECK(at(both.positions[6], {5.5, 0.5, 0.0}));
    Pose pose{{both.items[0].home, 0.0}, {home, 0.5}};
    pose[1].place.turn = 90.0;
    both.pose(pose);
    CHECK(at(both.positions[6], {5.0, 0.5, -3.0}));
    CHECK(both.positions[0] == wall.positions[0]);
    // Only what moved is said to have.
    CHECK(both.moved(1) == both.moved() && both.moved(0) < both.moved(1));
    pose[0].place.shown = false;
    both.pose(pose);
    CHECK(both.bounds().low.x > 4.0);

    // All of it is kept, and what is damaged never read past the end.
    std::string bytes = encodeModel(both);
    Model read;
    std::string error;
    CHECK(decodeModel(bytes, read, error));
    CHECK(encodeModel(read) == bytes);
    CHECK(read.items.size() == 2 && read.items[1].home == home && read.items[1].rig);
    read.pose(pose);
    CHECK(at(read.positions[6], both.positions[6]));
    for (size_t cut = 0; cut < bytes.size(); cut += 5)
        CHECK(!decodeModel(std::string_view(bytes).substr(0, cut), read, error));
    for (size_t i = 8; i < bytes.size(); ++i)
        for (const char bad : {'\xff', '\x01'})
        {
            std::string bent = bytes;
            bent[i] = bad;
            if (decodeModel(bent, read, error) && read.items.size() == 2)
                read.pose(pose);
        }
}

TEST(painted3d_reads_models_of_the_first_version)
{
    const Model wall = walls({{0.0, 2.0}, {-1.0, 4.0}});
    std::string bytes = encodeModel(wall);
    // The same, without what is said of its one item at the end: the count,
    // no name, its ranges, ten numbers, the clip and its traits.
    // Before that what is on the surface: no pictures, spots or tints.
    bytes.resize(bytes.size() - (4 + wall.materials.size() * 6 + 4 + 4) - (4 + 4 + 16 + 80 + 4 + 4));
    bytes[7] = '1';
    Model read;
    std::string error;
    CHECK(decodeModel(bytes, read, error));
    CHECK(read.items.size() == 1 && read.items[0].partCount == 2 && read.positions == wall.positions);
}

namespace {

/// A square whose picture is red, green, blue and white in its four
/// quarters, tinted by its material and by the color of its points.
bool pictured(Model& model, const std::string& points = "")
{
    std::vector<uint8_t> rgba;
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x)
        {
            const bool right = x >= 4;
            const bool low = y >= 4;
            for (const bool on : {right == low, right != low ? right : low, low, true})
                rgba.push_back(on ? 255 : 0);
        }
    Gltf file;
    const int square = file.floats(kSquare, "VEC3", 3);
    const int spots = file.floats({0, 1, 1, 1, 1, 0, 0, 0}, "VEC2", 2);
    const int corners = file.add(kCorners, "SCALAR", 5123, 1);
    const int half = file.add(std::vector<uint8_t>(16, 55), "VEC4", 5121, 4);
    const int png = file.add(png::encodeRgba(8, 8, rgba), "SCALAR", 5121, 1);
    const auto n = [](int v) { return std::to_string(v); };
    const std::string path = file.write("pictured" + std::to_string(points.size()),
        R"("scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],"materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}}],
        "textures":[{"source":0,"sampler":0}],"samplers":[{"wrapS":33071,"wrapT":33648}],"images":[{"mimeType":"image/png","bufferView":)"
            + n(png) + R"(}],"meshes":[{"primitives":[{"material":0,"attributes":{"POSITION":)" + n(square) + R"(,"TEXCOORD_0":)" + n(spots)
            + (points.empty() ? "" : R"(,"COLOR_0":)" + n(half)) + R"(},"indices":)" + n(corners) + "}]}]");
    std::string error;
    const bool read = loadGltf(path, model, error);
    if (!read)
        std::printf("    %s\n", error.c_str());
    return read;
}

bool near(const Color& color, double r, double g, double b, double by = 0.02)
{
    return std::fabs(color.r - r) < by && std::fabs(color.g - g) < by && std::fabs(color.b - b) < by;
}

Color pixelAt(const Picture& picture, int x, int y)
{
    const uint8_t* at = &picture.rgba[(static_cast<size_t>(y) * picture.width + x) * 4];
    return {at[0] / 255.0f, at[1] / 255.0f, at[2] / 255.0f};
}

} // namespace

TEST(painted3d_shows_materials_and_textures)
{
    Model model;
    CHECK(pictured(model));
    CHECK(model.images.size() == 1 && model.images[0]->levels.size() == 4 && model.tints.empty());
    if (model.images.size() != 1 || model.images[0]->levels.empty())
        return;
    CHECK(model.materials[0].across == Wrap::Clamp && model.materials[0].down == Wrap::Mirror);
    const auto colorAt = [&](const Model& from, double x, double y, double pixel = 0.0) {
        const Hit hit = from.raycast({x, y, 5.0}, {0.0, 0.0, -1.0}, 0.0, 100.0);
        return hit.found ? from.colorAt(hit.triangle, hit.u, hit.v, pixel) : Color();
    };
    // The picture's top is the square's: red, green, then blue and white.
    CHECK(near(colorAt(model, -0.5, 0.5), 1, 0, 0) && near(colorAt(model, 0.5, 0.5), 0, 1, 0));
    CHECK(near(colorAt(model, -0.5, -0.5), 0, 0, 1) && near(colorAt(model, 0.5, -0.5), 1, 1, 1));
    // From far off, all of it at once.
    CHECK(near(colorAt(model, 0.5, 0.5, 2.0), 0.5, 0.5, 0.5));

    // Drawn as it is, but for a little of the light; as clay without.
    const Camera camera = cameraFrom({0.0, 0.0, 5.0});
    const Picture look = guidePicture(model, camera, Guide::Materials);
    const Color green = pixelAt(look, 180, 70);
    CHECK(green.r < 0.01f && green.g > 0.85f && green.b < 0.01f && alphaAt(look, 180, 70) == 255 && alphaAt(look, 20, 20) == 0);
    const Color clay = pixelAt(guidePicture(model, camera), 180, 70);
    CHECK(clay.r > 0.4f && clay.r >= clay.g && clay.g >= clay.b);
    RenderSettings air;
    air.haze = {1.0f, 0.0f, 0.0f};
    air.hazeHalf = 5.0;
    CHECK(near(pixelAt(guidePicture(model, camera, Guide::Materials, air), 180, 70), 0.5, green.g * 0.5, 0.0));
    // Under the paint, or in its place where there is none.
    std::string error;
    const Picture under = makeCpuPainter(model, {})->render(camera, {}, nullptr, {false, Guide::Materials}, error);
    CHECK(near(pixelAt(under, 180, 70), green.r, green.g, green.b) && alphaAt(under, 20, 20) == 0);

    // The points' own colors, a share of light that is half as bright on a
    // screen, tint it.
    Model tinted;
    CHECK(pictured(tinted, "tinted"));
    CHECK(tinted.tints.size() == 4 && near(colorAt(tinted, 0.5, -0.5), 0.5, 0.5, 0.5));

    // Joined to one with none, each keeps what it has, and is kept so.
    Placement home;
    home.at = {10.0, 0.0, 0.0};
    const Model both = joined(joined(walls({{0.0, 1.0}}), model, home), tinted, {});
    CHECK(both.images.size() == 2 && both.spots.size() == both.positions.size() * 2 && both.tints.size() == both.positions.size());
    CHECK(near(colorAt(both, 10.5, 0.5), 0, 1, 0));
    const std::string bytes = encodeModel(both);
    Model read;
    CHECK(decodeModel(bytes, read, error) && encodeModel(read) == bytes);
    CHECK(near(colorAt(read, 10.5, 0.5), 0, 1, 0));
    for (size_t cut = 0; cut < bytes.size(); cut += 3)
        CHECK(!decodeModel(std::string_view(bytes).substr(0, cut), read, error));
    for (size_t i = 8; i < bytes.size(); ++i)
    {
        std::string bent = bytes;
        bent[i] = '\xff';
        if (decodeModel(bent, read, error))
            for (uint32_t t = 0; t < read.triangles.size(); ++t)
                read.colorAt(t, 0.3, 0.3, 0.1);
    }
}

TEST(painted3d_what_a_picture_cuts_out_is_not_there)
{
    // A card before a wall, its left half cut out.
    Model model = walls({{0.0, 2.0}, {1.5, 1.0}});
    std::vector<uint8_t> rgba;
    for (int i = 0; i < 64; ++i)
        for (const int v : {0, 255, 0, i % 8 < 4 ? 0 : 255})
            rgba.push_back(static_cast<uint8_t>(v));
    model.images.push_back(readImage(png::encodeRgba(8, 8, rgba)));
    model.materials.push_back({"card", {1.0f, 1.0f, 1.0f}, 0, Wrap::Clamp, Wrap::Clamp, 0.5f});
    for (int i = 0; i < 2; ++i)
        for (const float v : {0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f})
            model.spots.push_back(v);
    model.triangles[2].material = model.triangles[3].material = 1;
    const auto at = [](const Model& from, double x) {
        const Hit hit = from.raycast({x, 0.1, 5.0}, {0.0, 0.0, -1.0}, 0.0, 100.0);
        return hit.found ? static_cast<int>(from.triangles[hit.triangle].part) : -1;
    };
    CHECK(at(model, -0.5) == 0 && at(model, 0.5) == 1);
    const Camera camera = cameraFrom({0.0, 0.0, 5.0});
    const std::vector<float> depths = depthBuffer(model, camera);
    CHECK(std::fabs(depths[size_t(90) * 320 + 130] - 0.2) < 1e-6);
    CHECK(std::fabs(depths[size_t(90) * 320 + 190] - 1.0 / 3.5) < 1e-6);
    const Picture look = guidePicture(model, camera, Guide::Materials);
    CHECK(pixelAt(look, 190, 90).g > 0.8f && pixelAt(look, 130, 90).g < 0.6f);
    // A stroke across goes on over the wall there.
    const std::vector<SurfaceStroke> painted = paintedOn(model, camera);
    CHECK(painted.size() == 2 && painted[0].part == 0 && painted[1].part == 1);
    // Kept with the model; one with nothing cut out is as it always was.
    Model again;
    std::string error;
    const std::string bytes = encodeModel(model);
    CHECK(bytes[7] == '5' && decodeModel(bytes, again, error));
    CHECK(again.materials[1].cutoff == 0.5f && at(again, -0.5) == 0 && at(again, 0.5) == 1);
    model.materials[1].cutoff = 0.0f;
    CHECK(encodeModel(model)[7] == '3' && at(model, -0.5) == 1);
}

TEST(painted3d_strokes_take_the_models_color)
{
    Model model;
    CHECK(pictured(model));
    const Camera view = cameraFrom({0.0, 0.0, 5.0});
    HandBrush brush;
    brush.size = 10.0;
    const auto colorOf = [&](double y, bool own) {
        brush.modelColor = own;
        Painting painting(model);
        // From the left half to the right: the color it began on stays.
        for (int i = 0; i <= 10; ++i)
        {
            fla::BrushSample sample;
            sample.x = 135.0 + i * 5.0;
            sample.y = y;
            sample.time = i * 16.0;
            i == 0 ? static_cast<void>(painting.begin(view, brush, sample)) : painting.extend(sample);
        }
        painting.finish();
        return painting.strokes().empty() ? Color() : painting.strokes()[0].color;
    };
    CHECK(near(colorOf(70.0, false), brush.color.r, brush.color.g, brush.color.b));
    const Color top = colorOf(70.0, true);
    const Color low = colorOf(110.0, true);
    CHECK(near(top, 1, 0, 0) && near(low, 0, 0, 1));
    Color taken;
    CHECK(Painting(model).colorAt(view, 180.0, 70.0, taken) && near(taken, 0, 1, 0));
}

TEST(painted3d_finds_the_edges_of_models)
{
    const auto of = [](Shape shape) {
        const Model model = shapeModel(shape, 2.0);
        const ModelEdges edges = edgesOf(model, model.items[0]);
        return std::pair(std::count_if(edges.edges.begin(), edges.edges.end(), [](const auto& e) { return e.hard; }), edges.corners.size());
    };
    // Each corner has a point for every side it is on,
    // and its sides are made of several faces each way.
    CHECK(of(Shape::Box).first % 12 == 0 && of(Shape::Box).second == 8);
    CHECK(of(Shape::Pyramid).second == 5);
    CHECK(of(Shape::Plane).second == 4);
    // Rims, but nothing that sticks out.
    CHECK(of(Shape::Sphere) == std::pair(ptrdiff_t(0), size_t(0)));
    CHECK(of(Shape::Cylinder).first > 20 && of(Shape::Cylinder).second == 0);
    // Coplanar halves of a side meet in an edge that is not hard.
    const Model box = shapeModel(Shape::Box, 2.0);
    const ModelEdges all = edgesOf(box, box.items[0]);
    for (const ModelEdges::Edge& edge : all.edges)
        CHECK(edge.other != ModelEdges::kNone);
}

TEST(painted3d_guide_shows_the_edges_of_triangles)
{
    const Model model = walls({{0.0, 1.0}});
    const Camera view = cameraFrom({0.0, 0.0, 5.0});
    const Picture bare = guidePicture(model, view);
    const Picture wired = guidePicture(model, view, Guide::Clay, {}, 1.0);
    const Picture alone = guidePicture(model, view, Guide::None, {}, 1.0);
    int darker = 0;
    int lines = 0;
    int covered = 0;
    for (size_t i = 0; i < bare.rgba.size(); i += 4)
    {
        darker += wired.rgba[i] + 10 < bare.rgba[i];
        lines += alone.rgba[i + 3] > 20;
        covered += bare.rgba[i + 3] > 0;
        CHECK(wired.rgba[i + 3] == bare.rgba[i + 3]);
    }
    CHECK(darker > 50 && darker < covered / 4);
    CHECK(std::abs(darker - lines) < darker / 3);
}

namespace {

size_t covered(const Model& model, const std::vector<SurfaceStroke>& strokes, const Camera& view, const RenderSettings& settings)
{
    std::string error;
    const Picture picture = makeCpuPainter(model, strokes)->render(view, settings, nullptr, {}, error);
    size_t many = 0;
    for (size_t i = 3; i < picture.rgba.size(); i += 4)
        many += picture.rgba[i] > 127;
    return many;
}

} // namespace

TEST(painted3d_strokes_are_thickened_and_drawn_bit_by_bit)
{
    const Model wall = walls({{0.0, 3.0}});
    const Camera view = cameraFrom({0.0, 0.0, 5.0});
    const std::vector<SurfaceStroke> strokes = paintedOn(wall, view);
    RenderSettings settings;
    const double plain = static_cast<double>(covered(wall, strokes, view, settings));
    CHECK(plain > 400.0);
    settings.thickness = 2.0;
    CHECK(covered(wall, strokes, view, settings) > plain * 1.7);
    settings.thickness = 0.0;
    CHECK(covered(wall, strokes, view, settings) == 0u);
    settings = {};
    settings.drawn = 0.0;
    CHECK(covered(wall, strokes, view, settings) == 0u);
    settings.drawn = 0.5;
    settings.each = 1.0;
    const double half = static_cast<double>(covered(wall, strokes, view, settings));
    CHECK(half > plain * 0.35 && half < plain * 0.7);
    // One after the other: only the first of two.
    std::vector<SurfaceStroke> two = strokes;
    two.push_back(strokes.front());
    for (SurfaceDab& dab : two.back().dabs.own())
        dab.v *= 0.2f;
    settings.each = 0.05;
    settings.drawn = 0.3;
    CHECK(covered(wall, two, view, settings) == static_cast<size_t>(plain));
}

TEST(painted3d_strokes_wobble_and_keep_still_between)
{
    const Model wall = walls({{0.0, 3.0}});
    const Camera view = cameraFrom({0.0, 0.0, 5.0});
    const std::vector<SurfaceStroke> strokes = paintedOn(wall, view);
    const auto drawn = [&](double wobble, uint32_t boil) {
        RenderSettings settings;
        settings.wobble = wobble;
        settings.boil = boil;
        std::string error;
        return makeCpuPainter(wall, strokes)->render(view, settings, nullptr, {}, error).rgba;
    };
    CHECK(drawn(0.0, 0) == drawn(0.0, 5));
    CHECK(drawn(0.6, 1) == drawn(0.6, 1));
    CHECK(drawn(0.6, 1) != drawn(0.6, 2));
    CHECK(drawn(0.6, 1) != drawn(0.0, 1));
}

TEST(painted3d_strokes_show_by_their_light_and_drawing)
{
    const Model wall = walls({{0.0, 3.0}});
    const Camera view = cameraFrom({0.0, 0.0, 5.0});
    std::vector<SurfaceStroke> strokes = paintedOn(wall, view);
    RenderSettings settings;
    settings.light = {0.0, 0.0, 1.0};
    const size_t plain = covered(wall, strokes, view, settings);
    strokes.front().light = SurfaceStroke::Light::Lit;
    CHECK(covered(wall, strokes, view, settings) == plain);
    settings.light = {0.0, 0.0, -1.0};
    CHECK(covered(wall, strokes, view, settings) == 0u);
    strokes.front().light = SurfaceStroke::Light::Shadow;
    CHECK(covered(wall, strokes, view, settings) == plain);

    strokes.front().light = SurfaceStroke::Light::Any;
    strokes.front().drawing = 2;
    CHECK(covered(wall, strokes, view, settings) == 0u);
    CHECK(strokeAt(wall, strokes, view, 160.0, 90.0, nullptr, settings) == -1);
    settings.drawing = 2;
    CHECK(covered(wall, strokes, view, settings) == plain);
    CHECK(strokeAt(wall, strokes, view, 160.0, 90.0, nullptr, settings) == 0);
    // Alone, those in no drawing are left out.
    settings.alone = true;
    CHECK(covered(wall, strokes, view, settings) == plain);
    strokes.front().drawing = 0;
    CHECK(covered(wall, strokes, view, settings) == 0u);
    // Nearer than the wall there is nothing, and farther all of it.
    settings = {};
    settings.nearer = 4.0;
    CHECK(covered(wall, strokes, view, settings) == 0u);
    settings.nearer = 6.0;
    CHECK(covered(wall, strokes, view, settings) == plain);
}

TEST(painted3d_light_and_drawings_are_kept_in_files)
{
    const Model wall = walls({{0.0, 3.0}});
    std::vector<SurfaceStroke> strokes = paintedOn(wall, cameraFrom({0.0, 0.0, 5.0}));
    // As before when none is used, for versions that know nothing of them.
    CHECK(encodePainting(strokes, wall.triangles.size()).substr(0, 8) == std::string("PAINT3D1"));
    strokes.push_back(strokes.front());
    strokes.back().light = SurfaceStroke::Light::Shadow;
    strokes.back().drawing = 7;
    const std::string bytes = encodePainting(strokes, wall.triangles.size());
    CHECK(bytes.substr(0, 8) == std::string("PAINT3D2"));
    std::vector<SurfaceStroke> read;
    std::string error;
    CHECK(decodePainting(bytes, wall, read, error));
    CHECK(read.size() == strokes.size());
    CHECK(read.size() == strokes.size() && read.back().light == SurfaceStroke::Light::Shadow && read.back().drawing == 7
        && read.front().light == SurfaceStroke::Light::Any && read.front().drawing == 0 && read.back().dabs.size() == strokes.back().dabs.size());
}

TEST(painted3d_lines_go_round_models)
{
    Model box = shapeModel(Shape::Box, 2.0);
    const Camera view = cameraFrom({4.0, 3.0, 5.0});
    std::vector<ModelEdges> edges;
    for (const Item& item : box.items)
        edges.push_back(edgesOf(box, item));
    const auto seen = [&](LineOptions options, double nearer = 0.0) {
        RenderSettings settings;
        settings.nearer = nearer;
        double length = 0.0;
        for (const ModelLine& line : linesSeen(box, edges, view, depthBuffer(box, view), options, settings))
            for (size_t i = 1; i < line.points.size(); ++i)
                length += std::hypot(line.points[i].x - line.points[i - 1].x, line.points[i].y - line.points[i - 1].y);
        return length;
    };
    LineOptions options;
    options.creases = false;
    const double round = seen(options);
    CHECK(round > 100.0);
    // And three corners more between the sides that are seen.
    options.creases = true;
    const double all = seen(options);
    CHECK(all > round * 1.2 && all < round * 1.9);
    CHECK(seen(options, 0.5) == 0.0);
    options.without = {0};
    CHECK(seen(options) == 0.0);
}

TEST(painted3d_fills_an_object_with_strokes_like_some)
{
    const Model pillar = shapeModel(Shape::Cylinder, 2.0);
    const Camera view = cameraFrom({0.0, 1.0, 5.0});
    const std::vector<SurfaceStroke> examples = paintedOn(pillar, view);
    CHECK(examples.size() == 1u);
    FillOptions options;
    const std::vector<SurfaceStroke> made = filledLike(pillar, examples, 0, options);
    CHECK(made.size() > 30 && made.size() < 2000);
    // The same again for the same seed.
    const std::vector<SurfaceStroke> again = filledLike(pillar, examples, 0, options);
    CHECK(again.size() == made.size() && again.back().seed == made.back().seed);
    // Round the pillar, on all sides of it, level as the one there is.
    size_t level = 0;
    size_t aside = 0;
    size_t behind = 0;
    for (const SurfaceStroke& stroke : made)
    {
        const Vec3 a = pillar.at(stroke.dabs.front());
        const Vec3 b = pillar.at(stroke.dabs.back());
        if (std::fabs(pillar.normal(stroke.dabs.front().triangle).y) > 0.5)
            continue;
        ++aside;
        level += std::fabs(a.y - b.y) < 0.1;
        behind += a.z < -0.3;
        for (const SurfaceDab& dab : stroke.dabs)
            CHECK(std::fabs(std::hypot(pillar.at(dab).x, pillar.at(dab).z) - 1.0) < 0.02);
    }
    CHECK(level == aside && behind * 4 > aside);
    std::vector<SurfaceStroke> all = examples;
    all.insert(all.end(), made.begin(), made.end());
    const std::vector<float> depths = depthBuffer(pillar, view);
    const size_t model = static_cast<size_t>(std::count_if(depths.begin(), depths.end(), [](float d) { return d > 0.0f; }));
    CHECK(covered(pillar, all, view, {}) > model * 85 / 100);
}

TEST(painted3d_paint_goes_over_to_an_edited_model)
{
    const Camera view = cameraFrom({0.0, 0.0, 5.0});
    Model wall = walls({{0.0, 3.0}, {-4.0, 3.0}});
    wall.parts[1].name = "behind";
    const std::vector<SurfaceStroke> strokes = paintedOn(wall, view);
    // The same wall a little nearer, its objects the other way round and cut
    // into triangles another way.
    Model edited = walls({{-4.0, 3.0}, {0.05, 3.2}});
    edited.parts[0].name = "behind";
    std::swap(edited.triangles[2].a, edited.triangles[2].b);
    std::swap(edited.triangles[2].b, edited.triangles[2].c);
    size_t lost = 9;
    const std::vector<SurfaceStroke> moved = repainted(wall, edited, strokes, &lost);
    CHECK(lost == 0u);
    CHECK(moved.size() == strokes.size());
    if (moved.size() == strokes.size() && !moved.empty())
    {
        CHECK(moved.front().part == 1u);
        for (size_t i = 0; i < moved.front().dabs.size(); ++i)
        {
            const Vec3 by = edited.at(moved.front().dabs[i]) - wall.at(strokes.front().dabs[i]);
            CHECK(std::fabs(by.x) < 1e-3 && std::fabs(by.y) < 1e-3 && std::fabs(by.z - 0.05) < 1e-3);
        }
        const double before = static_cast<double>(covered(wall, strokes, view, {}));
        const double after = static_cast<double>(covered(edited, moved, view, {}));
        CHECK(std::fabs(after - before) < before * 0.05);
    }
    // Nothing is near what is far off.
    const Model away = walls({{40.0, 3.0}});
    CHECK(repainted(wall, away, strokes, &lost).empty() && lost == strokes.size());
}

TEST(painted3d_refuses_a_gltf_that_is_damaged_or_points_elsewhere)
{
    const auto fails = [](const std::string& uri) {
        const std::string path = temporary("bad.gltf");
        std::ofstream(path, std::ios::binary) << "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"byteLength\":36,\"uri\":\""
                                              << uri << "\"}]}";
        Model model;
        std::string error;
        const bool read = loadGltf(path, model, error);
        std::filesystem::remove(path);
        return !read && !error.empty();
    };
    // Bytes that are not text, and files on another computer.
    CHECK(fails("%ff%fe.bin"));
    CHECK(fails("//server/share/model.bin"));
    CHECK(fails("/model.bin"));
}

TEST(painted3d_strokes_go_on_past_the_camera)
{
    // Close up, a stroke wider than the camera is far off fills the picture.
    const Model model = walls({{0.0, 3.0}});
    const std::vector<SurfaceStroke> strokes = paintedOn(model, cameraFrom({0, 0, 5}), 0);
    const float wide = strokes.at(0).dabs.front().width;
    Camera close = cameraFrom({0.0, 0.0, wide * 0.4});
    close.nearest = 0.002;
    CHECK(alphaAt(rasterize(render(model, strokes, close, RenderSettings()), 320, 180), 160, 90) == 255);

    // One of two dabs far apart, both of them out of the picture.
    std::vector<SurfaceStroke> sparse = {strokes[0]};
    sparse[0].dabs = std::vector<SurfaceDab>{strokes[0].dabs.front(), strokes[0].dabs.back()};
    close = cameraFrom({0.0, 0.0, 0.35});
    CHECK(alphaAt(rasterize(render(model, sparse, close, RenderSettings()), 320, 180), 160, 90) == 255);

    // Along the wall, looking the way the stroke goes, from half way along
    // it: the half ahead is there and what is behind the camera is cut off.
    Camera along = cameraFrom({0.0, 0.0, 0.3});
    along.target = {1.0, 0.0, 0.0};
    const Picture picture = rasterize(render(model, strokes, along, RenderSettings()), 320, 180);
    CHECK(alphaAt(picture, 5, 90) == 255 || alphaAt(picture, 314, 90) == 255);
    CHECK(alphaAt(picture, 5, 90) == 0 || alphaAt(picture, 314, 90) == 0);
}
