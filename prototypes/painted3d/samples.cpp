#include "../../src/data/document.h"
#include "../../src/data/fla_document.h"
#include "../../src/data/frame.h"
#include "../../src/data/layer.h"
#include "../../src/data/timeline.h"
#include "../../src/edit/command_stack.h"
#include "../../src/edit/scene3d.h"
#include "../../src/edit/timeline_edit.h"
#include "../../src/phx/phx_document.h"
#include "village.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

/// Paints, poses and films the two 3D samples on the website. Run by
/// tools/build_3d_samples.py, which draws what is 2D in them:
///
///     painted3d_samples <village|lighthouse|lighthouse-start> <village.glb>
///         <models folder> [--where file.json] [--art in.phx --out out.phx]
///
/// --where says where some places in the scene are on the stage on every
/// frame, for 2D art to be pinned to. --art is a document with the 2D layers
/// and one named "3D", which the scene is put in the place of.
namespace {

using namespace painted3d;
namespace scene3d = fla::scene3d;

constexpr double kPi = 3.14159265358979323846;
constexpr int kWidth = 1280;
constexpr int kHeight = 720;
constexpr double kRate = 24.0;

/// A place in the scene that 2D art goes with: the layer named is pinned to
/// it, or with none it moves, and the art is keyed to where --where says.
struct Place
{
    std::string name;
    std::function<Vec3(double frame)> at;
    std::string layer;
    /// How far above where the art stands that is, in meters: a place inside
    /// a model would be hidden by it.
    double above = 0.0;
};

/// Pinned art is drawn about the middle of the stage, this large.
constexpr double kPixelsToMeter = 100.0;

struct Sample
{
    std::string layer;
    int frames = 0;
    std::shared_ptr<Model> model;
    std::vector<SurfaceStroke> strokes;
    RenderSettings air;
    scene3d::ModelLook look = scene3d::ModelLook::Plain;
    std::vector<std::pair<int, scene3d::Shot>> shots;
    std::vector<Place> places;
    /// Keys the models, once the scene is on a layer.
    std::function<void(fla::CommandStack&, fla::Layer&, const Model&)> act;
};

bool read(const std::string& path, Model& model)
{
    std::string error;
    const bool good = loadGltf(path, model, error);
    if (!good)
        std::printf("%s\n", error.c_str());
    return good;
}

/// The strokes with fewer dabs. A stroke is drawn as the brush swept from
/// each dab to the next, so those along a straight, even run say nothing.
/// Some stay all the same, as what hides a stroke is asked at each dab.
std::vector<SurfaceStroke> sparser(const Model& model, std::vector<SurfaceStroke> strokes)
{
    size_t before = 0;
    size_t after = 0;
    for (SurfaceStroke& stroke : strokes)
    {
        before += stroke.dabs.size();
        const auto place = [&](const SurfaceDab& dab) {
            const Triangle& t = model.triangles[dab.triangle];
            const Vec3& a = model.positions[t.a];
            return a + (model.positions[t.b] - a) * dab.u + (model.positions[t.c] - a) * dab.v + model.normal(dab.triangle) * dab.lift;
        };
        std::vector<SurfaceDab> kept{stroke.dabs.front()};
        for (size_t i = 0; i + 1 < stroke.dabs.size();)
        {
            const SurfaceDab& a = stroke.dabs[i];
            size_t next = i + 1;
            for (size_t j = i + 2; j < stroke.dabs.size(); ++j)
            {
                const SurfaceDab& b = stroke.dabs[j];
                const Vec3 from = place(a);
                const Vec3 to = place(b);
                bool even = length(to - from) < 2.5 * std::min(a.width, b.width);
                for (size_t k = i + 1; k < j && even; ++k)
                {
                    const SurfaceDab& c = stroke.dabs[k];
                    const Vec3 at = place(c);
                    const double whole = dot(to - from, to - from);
                    const double t = whole > 0.0 ? std::clamp(dot(at - from, to - from) / whole, 0.0, 1.0) : 0.0;
                    const double off = 0.05 * c.width;
                    even = length(from + (to - from) * t - at) < off && std::fabs(a.width + (b.width - a.width) * t - c.width) < off
                        && std::fabs(a.height + (b.height - a.height) * t - c.height) < off;
                }
                if (!even)
                    break;
                next = j;
            }
            kept.push_back(stroke.dabs[next]);
            i = next;
        }
        // No finer than can be seen, which packs better.
        const auto rough = [](float v, float parts) { return std::round(v * parts) / parts; };
        for (SurfaceDab& dab : kept)
        {
            const Triangle& t = model.triangles[dab.triangle];
            const double wide = std::max(length(model.positions[t.b] - model.positions[t.a]), length(model.positions[t.c] - model.positions[t.a]));
            const float parts = static_cast<float>(std::exp2(std::ceil(std::log2(std::max(wide / (0.02 * dab.width), 16.0)))));
            const float sizes = static_cast<float>(std::exp2(std::ceil(std::log2(50.0 / dab.width))));
            dab.u = rough(dab.u, parts);
            dab.v = rough(dab.v, parts);
            dab.lift = rough(dab.lift, sizes);
            dab.width = rough(dab.width, sizes);
            dab.height = rough(dab.height, sizes);
            dab.angle = rough(dab.angle, 64.0f);
        }
        for (float* v : {&stroke.color.r, &stroke.color.g, &stroke.color.b})
            *v = rough(*v, 256.0f);
        stroke.dabs = std::move(kept);
        after += stroke.dabs.size();
    }
    std::printf("%zu strokes; %zu dabs of %zu kept\n", strokes.size(), after, before);
    return strokes;
}

/// What is highest at a place: a roof's ridge, for smoke to rise from.
Vec3 onRoof(const Model& village, double x, double z)
{
    const Hit hit = village.raycast({x, 40.0, z}, {0.0, -1.0, 0.0}, 0.0, 60.0);
    return {x, hit.found ? 40.0 - hit.distance : 0.0, z};
}

/// Where a person's feet are at a place: on what is highest there that isn't
/// a roof over it.
Vec3 onGround(const Model& village, double x, double z)
{
    const Hit hit = village.raycast({x, 1.7, z}, {0.0, -1.0, 0.0}, 0.0, 10.0);
    return {x, hit.found ? 1.7 - hit.distance : 0.0, z};
}

// --- The village -------------------------------------------------------------

bool village(const std::string& modelPath, const std::string& folder, bool paint, Sample& sample)
{
    Model model;
    if (!read(modelPath, model))
        return false;
    sample.layer = "Village";
    sample.air = villageAir();
    // As the prototype's flight, but slower among the people.
    const std::vector<CameraKey> flight{
        {0.0, {92, 24, 58}, {8, 3, -4}, 0, 46},
        {3.4, {62, 9.5, 31}, {20, 4, 4}, -3, 48},
        {6.2, {46.0, 4.6, 6.6}, {12, 2.6, 4}, -2, 52},
        {9.2, {25, 3.2, 6.2}, {0, 1.7, 2.5}, 0, 50},
        {12.4, {10.2, 2.4, 8.4}, {0.0, 1.3, 3.6}, 2, 48},
        {15.2, {4.6, 2.1, 4.6}, {-1.6, 1.9, -9}, 1, 52},
        {17.6, {0.6, 2.8, -10}, {0.0, 3.6, -38}, 0, 54},
        {19.4, {0.5, 4.8, -20}, {0.5, 5.2, -46}, 0, 52},
        {21.4, {-10, 17, -16}, {8, 3.5, -34}, -3, 52},
        {24.0, {-36, 27, 24}, {10, 1, -4}, 0, 50},
    };
    sample.frames = static_cast<int>(flight.back().time * kRate) + 1;
    scene3d::Shot last;
    for (int at = 0; at < sample.frames; at += 24)
    {
        const Camera camera = cameraAt(flight, at / kRate, kWidth, kHeight);
        const Vec3 away = camera.eye - camera.target;
        Orbit orbit;
        orbit.target = camera.target;
        orbit.distance = length(away);
        orbit.turn = std::atan2(away.x, away.z) * 180.0 / kPi;
        orbit.rise = std::asin(away.y / orbit.distance) * 180.0 / kPi;
        orbit.fov = camera.fov;
        last = last.from(orbit);
        last.roll = camera.roll;
        sample.shots.emplace_back(at, last);
    }

    // Who is in it: where they walk from and to, on which frames, and what
    // they do when they are there.
    const Vec3 fire{1.0, 0.0, 4.0};
    struct Person
    {
        const char* file;
        double scale;
        std::vector<std::pair<int, Vec3>> way;
        const char* after;
    };
    const std::vector<Person> people{
        {"villager_blue", 1.0, {{0, {-3.0, 0, -9.5}}, {150, {-2.4, 0, -3.4}}, {270, {0.1, 0, 1.75}}}, "Warm hands"},
        {"villager_red", 0.96, {{40, {-9.4, 0, 6.2}}, {160, {-5.0, 0, 6.6}}, {262, {-1.15, 0, 5.05}}}, "Warm hands"},
        {"villager_green", 1.02, {{0, {33.0, 0, 4.0}}, {190, {25.4, 0, 3.9}}, {420, {15.8, 0, 3.6}}}, "Stand"},
        {"villager_gold", 0.62, {{0, {0.6, 0, 6.1}}}, "Warm hands"},
    };
    Model all = model;
    for (const Person& person : people)
    {
        Model one;
        if (!read(folder + "/" + person.file + ".glb", one))
            return false;
        Placement home = one.items[0].home;
        const auto& [x, y, z] = person.way.front().second;
        home.at = onGround(model, x, z);
        home.scale = person.scale;
        home.clip = -1;
        if (person.way.size() == 1)
            home.turn = std::atan2(fire.x - x, fire.z - z) * 180.0 / kPi;
        all = joined(all, one, home);
        all.items.back().name = person.file;
    }
    if (paint)
    {
        VillagePaint settings;
        settings.density = 0.42;
        sample.strokes = paintVillage(all, settings);
        // The fire is drawn by hand.
        std::erase_if(sample.strokes, [&](const SurfaceStroke& stroke) {
            return all.materials[all.triangles[stroke.dabs[0].triangle].material].name == "fire";
        });
        sample.strokes = sparser(all, std::move(sample.strokes));
    }
    sample.act = [people, model](fla::CommandStack& stack, fla::Layer& layer, const Model& all) {
        for (size_t p = 0; p < people.size(); ++p)
        {
            const Person& person = people[p];
            const size_t item = p + 1;
            const auto clip = [&](const std::string& name) {
                const std::vector<Rig::Clip>& clips = all.items[item].rig->clips;
                return static_cast<int>(std::find_if(clips.begin(), clips.end(), [&](const auto& c) { return c.name == name; }) - clips.begin());
            };
            const bool walks = person.way.size() > 1;
            Placement start = scene3d::placementOf(layer, all, item);
            start.clip = clip(walks ? "Walk" : person.after);
            scene3d::place(stack, layer, all, item, 0, start);
            if (!walks)
                continue;
            for (const auto& [frame, at] : person.way)
            {
                // Keying a model that walks matches its steps to the ground.
                if (frame == person.way.front().first)
                    scene3d::keyModel(stack, layer, all, item, frame);
                Placement to = scene3d::placementAt(layer, all, item, frame);
                to.at = onGround(model, at.x, at.z);
                scene3d::place(stack, layer, all, item, frame, to);
            }
            scene3d::setFacesItsWay(layer.extraAttributes, item, true);
            const int there = person.way.back().first;
            if (there >= 400)
                continue;
            scene3d::switchClip(stack, layer, all, item, there - 5, true);
            Placement then = scene3d::placementAt(layer, all, item, there - 5);
            then.clip = clip(person.after);
            then.blend = 12.0;
            scene3d::place(stack, layer, all, item, there - 5, then);
        }
    };
    // Smoke from the hall and two houses, the fire, and gulls that circle
    // the ship and cross the bay.
    const auto still = [](const Vec3& at) { return [at](double) { return at; }; };
    const auto circling = [](const Vec3& middle, double radius, double seconds, double from, double bob) {
        return [=](double frame) {
            const double t = 2.0 * kPi * frame / kRate / seconds + from;
            return middle + Vec3{radius * std::cos(t), bob * std::sin(t * 1.7 + from), radius * std::sin(t)};
        };
    };
    // The top of the flames of the model, which are not painted.
    const Vec3 tip = onRoof(model, 1.0, 4.0);
    sample.places = {
        {"fire", still(tip), "Fire", tip.y - onGround(model, 3.0, 4.0).y - 0.42},
        {"smoke_hall", still(onRoof(model, 0.0, -46.0)), "Smoke, hall"},
        {"smoke_left", still(onRoof(model, -13.5, 9.0)), "Smoke, left house"},
        {"smoke_right", still(onRoof(model, 13.0, -6.0)), "Smoke, right house"},
        {"fish", still({57.0, -0.95, 24.0}), "Fish"},
        {"gull_1", circling({47, 10.5, 14}, 7.0, 9.0, 0.4, 0.9)},
        {"gull_2", circling({44, 12.5, 20}, 10.0, -11.0, 2.2, 1.2)},
        {"gull_3", circling({55, 9.0, 8}, 8.0, 10.0, 4.0, 0.8)},
        {"gull_4", circling({30, 16.0, -14}, 14.0, 13.0, 1.0, 1.4)},
        {"gull_5", circling({28, 18.0, -6}, 17.0, -15.0, 3.4, 1.4)},
    };
    sample.model = std::make_shared<Model>(std::move(all));
    return true;
}

// --- The lighthouse ----------------------------------------------------------

/// A person at the Paint window: they turn the model to one of a few views,
/// pick a color, and go over what faces them in rows, with One Object on.
class Hand
{
public:
    explicit Hand(const Model& model) : _model(model) {}

    std::vector<SurfaceStroke> strokes;

    void look(double turn, double rise)
    {
        scene3d::Shot shot;
        shot.target = {0.0, 3.4, 0.0};
        shot.distance = 15.0;
        shot.turn = turn;
        shot.rise = rise;
        shot.fov = 45.0;
        _view = shot.camera(1100, 900);
        _axes = cameraAxes(_view);
    }

    struct Way
    {
        /// The brush and how far apart the rows are, on the screen.
        double brush = 40.0;
        double apart = 26.0;
        /// Which way the rows go: 0 across, 90 up and down.
        double degrees = 0.0;
        Color color;
        /// How far around what is painted from a view: 1 faces it.
        double facing = 0.42;
        /// Only some of the rows, for touches over a coat.
        double some = 1.0;
        double shortest = 26.0;
        double longest = 400.0;
        int bristles = 5;
        /// Just the object of that name, not all whose names begin so.
        bool only = false;
    };

    void fill(const std::string& object, const std::string& material, const Way& way)
    {
        for (uint32_t part = 0; part < _model.parts.size(); ++part)
            if (way.only ? _model.parts[part].name == object : _model.parts[part].name.rfind(object, 0) == 0)
                fill(part, material, way);
    }

private:
    double next()
    {
        _seed = _seed * 1664525u + 1013904223u;
        return (_seed >> 8) / 16777216.0;
    }
    double between(double a, double b) { return a + (b - a) * next(); }

    Hit hit(double x, double y, uint32_t part) const
    {
        const double focal = _view.height * 0.5 / std::tan(_view.fov * kPi / 360.0);
        const Vec3 way = normalized(_axes.forward * focal + _axes.right * (x - _view.width * 0.5) + _axes.down * (y - _view.height * 0.5));
        const Hit found = _model.raycast(_view.eye, way, 0.1, 100.0, -1, true);
        return found.found && _model.triangles[found.triangle].part == part ? found : Hit{};
    }

    void fill(uint32_t part, const std::string& material, const Way& way)
    {
        const double a = way.degrees * kPi / 180.0;
        const double cx = std::cos(a);
        const double cy = -std::sin(a);
        const auto on = [&](double along, double over, Vec3& normal) {
            const double x = _view.width * 0.5 + along * cx - over * cy;
            const double y = _view.height * 0.5 + along * cy + over * cx;
            const Hit found = hit(x, y, part);
            if (!found.found || (!material.empty() && _model.materials[_model.triangles[found.triangle].material].name != material))
                return false;
            normal = _model.normal(found.triangle);
            return dot(normal, _axes.forward) < -way.facing;
        };
        constexpr double kReach = 620.0;
        constexpr double kStep = 5.0;
        for (double over = -kReach + between(0.0, way.apart); over < kReach; over += way.apart * between(0.85, 1.15))
        {
            double from = -1e9;
            Vec3 all;
            int count = 0;
            for (double along = -kReach; along <= kReach + kStep; along += kStep)
            {
                Vec3 normal;
                const bool here = along <= kReach && on(along, over, normal);
                if (here)
                {
                    from = count ? from : along;
                    all = all + normal;
                    ++count;
                }
                if (count && (!here || along - from > way.longest))
                {
                    if (along - from >= std::min(way.shortest, way.brush * 0.7) && next() <= way.some)
                        stroke(part, way, from - way.brush * 0.05, along - kStep + way.brush * 0.05, over, normalized(all), cx, cy);
                    count = 0;
                    all = {};
                }
            }
        }
    }

    void stroke(uint32_t part, const Way& way, double from, double to, double over, const Vec3& normal, double cx, double cy)
    {
        std::vector<fla::BrushSample> pen;
        const bool back = next() < 0.5;
        const double bow = between(-0.06, 0.06) * (to - from);
        constexpr int kSamples = 12;
        for (int i = 0; i < kSamples; ++i)
        {
            const double t = static_cast<double>(i) / (kSamples - 1);
            const double along = back ? to + (from - to) * t : from + (to - from) * t;
            const double off = over + bow * std::sin(t * kPi) + between(-1.0, 1.0);
            fla::BrushSample sample;
            sample.x = _view.width * 0.5 + along * cx - off * cy;
            sample.y = _view.height * 0.5 + along * cy + off * cx;
            sample.pressure = std::clamp((t < 0.2 ? 0.7 + 1.5 * t : 1.0 - 0.45 * (t - 0.2) / 0.8) + between(-0.05, 0.05), 0.1, 0.98);
            sample.time = i * 16.0;
            pen.push_back(sample);
        }
        fla::BrushSettings brush = fla::BrushSettings::inkDefaults();
        brush.size = way.brush;
        brush.minSize = way.brush * 0.3;
        brush.smoothing = 40;
        brush.taperStart = brush.taperEnd = 0.0;
        PaintOptions options;
        options.within = static_cast<int>(part);
        options.jump = 0.5;
        // Warm where the light falls, and blue in the shade.
        const double sun = std::max(0.0, dot(normal, normalized({0.75, 0.55, 0.45})));
        const double light = 0.60 + 0.50 * sun + between(-0.05, 0.05);
        const auto mixed = [&](float value, double shade, double warm) {
            return static_cast<float>(std::clamp(value * light + shade * (0.55 - sun) * 0.16 + warm * sun * 0.05, 0.0, 1.0));
        };
        for (SurfaceStroke& one : painted3d::paint(_model, _view, pen, brush, options))
        {
            if (one.dabs.size() < 3)
                continue;
            one.color = {mixed(way.color.r, -0.2, 1.0), mixed(way.color.g, 0.1, 0.5), mixed(way.color.b, 1.0, -0.6)};
            one.bristles = way.bristles;
            one.seed = _seed;
            one.grain = 0.35f;
            strokes.push_back(std::move(one));
        }
    }

    const Model& _model;
    Camera _view;
    CameraAxes _axes;
    uint32_t _seed = 20;
};

std::vector<SurfaceStroke> paintLighthouse(const Model& model)
{
    Hand hand(model);
    using Way = Hand::Way;
    const Color rock{0.47f, 0.43f, 0.52f};
    const Color pale{0.72f, 0.64f, 0.66f};
    const Color grass{0.47f, 0.62f, 0.27f};
    const Color white{0.98f, 0.93f, 0.84f};
    const Color red{0.86f, 0.24f, 0.18f};
    const Color iron{0.22f, 0.25f, 0.36f};
    const Color lamp{1.0f, 0.85f, 0.42f};
    const Color slate{0.36f, 0.44f, 0.60f};
    const Color wood{0.40f, 0.24f, 0.18f};
    const Color glass{0.20f, 0.34f, 0.48f};
    // Six views round it, and four from above for the grass and the roofs.
    for (int k = 0; k < 6; ++k)
    {
        hand.look(k * 60.0 + 20.0, 8.0);
        hand.fill("rock", "", Way{100, 56, 78, rock, 0.32});
        hand.fill("rock", "", Way{32, 80, 70, pale, 0.75, 0.55, 26, 90, 3});
        hand.fill("house", "", Way{44, 26, 90, white, 0.50, 1, 12, 400, 5, true});
        for (int band = 1; band <= 5; ++band)
            hand.fill("band_" + std::to_string(band), "", Way{40, 23, 0, band % 2 ? white : red, 0.70});
        hand.fill("balcony", "", Way{20, 11, 0, iron, 0.4});
        hand.fill("lamp", "", Way{36, 20, 90, lamp, 0.70});
    }
    // The doors and windows once the walls are done.
    for (int k = 0; k < 6; ++k)
    {
        hand.look(k * 60.0 + 20.0, 8.0);
        hand.fill("house", "wood", Way{22, 14, 90, wood, 0.6, 1, 10});
        hand.fill("house", "glass", Way{18, 12, 90, glass, 0.6, 1, 8});
        hand.fill("door", "", Way{20, 13, 90, wood, 0.3, 1, 12});
        hand.fill("window", "", Way{18, 11, 90, glass, 0.3, 1, 8});
    }
    for (int k = 0; k < 4; ++k)
    {
        hand.look(k * 90.0 + 20.0, 42.0);
        hand.fill("rock", "", Way{96, 60, 20.0 + 40.0 * k, rock, 0.35});
        hand.fill("grass", "", Way{60, 30, 18.0 + 25.0 * k, grass, 0.62});
        hand.fill("cap", "", Way{34, 19, 90, red, 0.35});
        hand.fill("house_roof", "slate", Way{36, 20, 60, slate, 0.35});
        hand.fill("house_roof", "brick", Way{18, 11, 90, red, 0.35, 1, 8});
        hand.fill("bush", "", Way{30, 18, 40.0 + 30.0 * k, {0.27f, 0.50f, 0.28f}, 0.35});
        hand.fill("grass", "", Way{14, 46, 80, {0.66f, 0.78f, 0.36f}, 0.62, 0.7, 12, 46, 0});
    }
    return hand.strokes;
}

bool lighthouse(const std::string& folder, bool paint, Sample& sample)
{
    auto model = std::make_shared<Model>();
    if (!read(folder + "/lighthouse.glb", *model))
        return false;
    sample.layer = "Lighthouse";
    sample.frames = 240;
    if (paint)
    {
        sample.strokes = paintLighthouse(*model);
        std::printf("%zu strokes by hand\n", sample.strokes.size());
        sample.strokes = sparser(*model, std::move(sample.strokes));
    }
    // Once round, evenly, and two keys are all it takes: the tower is in the
    // middle, so the lamp stays put for the 2D light.
    scene3d::Shot shot;
    shot.target = {0.0, 3.7, 0.0};
    shot.distance = 17.5;
    shot.turn = 20.0;
    shot.rise = 6.5;
    shot.fov = 38.0;
    sample.shots.emplace_back(0, shot);
    shot.turn += 360.0;
    sample.shots.emplace_back(240, shot);
    sample.places = {{"lamp", [](double) { return Vec3{0.0, 7.3, 0.0}; }}, {"shore", [](double) { return Vec3{5.0 * std::sin(20.0 * kPi / 180.0), 0.0, 5.0 * std::cos(20.0 * kPi / 180.0)}; }}};
    sample.model = model;
    return true;
}

// -----------------------------------------------------------------------------

/// The document's layer that the scene goes in the place of, or null.
fla::Layer* put(fla::Document& document, const Sample& sample, std::string& error)
{
    const scene3d::ScenePtr scene = scene3d::make(document, *sample.model, sample.strokes, error);
    if (!scene)
        return nullptr;
    fla::Timeline& timeline = *document.timelines[0];
    const auto there = std::find_if(timeline.layers.begin(), timeline.layers.end(), [](const fla::Layer* layer) { return layer && layer->name == "3D"; });
    if (there == timeline.layers.end())
    {
        error = "There is no layer named 3D.";
        return nullptr;
    }
    scene3d::AddSceneCommand(&document, scene).redo();
    fla::Layer* layer = scene3d::newSceneLayer(timeline, *scene, sample.frames);
    layer->name = sample.layer;
    delete *there;
    *there = layer;
    scene3d::setAir(layer->extraAttributes, sample.air);
    scene3d::setLook(layer->extraAttributes, sample.look);
    for (size_t i = 0; i < sample.shots.size(); ++i)
    {
        const auto& [frame, shot] = sample.shots[i];
        if (frame >= sample.frames)
        {
            // Round to where it began: a frame before that at the end, so
            // that a loop doesn't show the first twice.
            fla::Frame* key = fla::timeline::insertKeyframe(*layer, sample.frames - 1, false);
            const scene3d::Shot& first = sample.shots[i - 1].second;
            scene3d::Shot last = shot;
            last.turn = first.turn + (shot.turn - first.turn) * (sample.frames - 1 - sample.shots[i - 1].first) / (frame - sample.shots[i - 1].first);
            scene3d::setShot(key->extraAttributes, last);
            continue;
        }
        fla::Frame* key = fla::timeline::insertKeyframe(*layer, frame, false);
        scene3d::setShot(key->extraAttributes, shot);
        key->tweenType = fla::TweenType::Motion;
    }
    for (const Place& place : sample.places)
        for (fla::Layer* art : timeline.layers)
            if (!place.layer.empty() && art->name == place.layer)
            {
                const double unit = scene->model->items[0].unit;
                scene3d::Pin pin;
                pin.layer = layer->name;
                pin.at = place.at(0.0) * unit;
                pin.from = {kWidth * 0.5, kHeight * 0.5 - place.above * kPixelsToMeter};
                pin.size = kPixelsToMeter / unit;
                scene3d::setPin(art->extraAttributes, &pin);
            }
    if (sample.act)
    {
        fla::CommandStack stack;
        sample.act(stack, *layer, *scene->model);
    }
    return layer;
}

bool sayWhere(const Sample& sample, const fla::Layer& layer, const Model& made, const std::string& path)
{
    std::ofstream out(path);
    out << "{\"frames\":" << sample.frames;
    // The scene may keep its model in a size of its own.
    const double unit = made.items[0].unit;
    for (const Place& place : sample.places)
    {
        out << ",\n\"" << place.name << "\":[";
        for (int frame = 0; frame < sample.frames; ++frame)
        {
            const Camera camera = scene3d::shotAt(layer, frame).camera(kWidth, kHeight);
            const CameraAxes axes = cameraAxes(camera);
            const Vec3 at = place.at(frame) * unit;
            const Vec3 away = at - camera.eye;
            const double depth = dot(away, axes.forward);
            const double focal = kHeight * 0.5 / std::tan(camera.fov * kPi / 360.0);
            const bool ahead = depth > 0.3;
            const double far = length(away);
            const bool seen = ahead && !made.raycast(camera.eye, away * (1.0 / far), 0.0, far - 1.3 * unit).found;
            char one[120];
            std::snprintf(one, sizeof(one), "%s[%.2f,%.2f,%.4f,%d]", frame ? "," : "", ahead ? kWidth * 0.5 + dot(away, axes.right) * focal / depth : 0.0,
                ahead ? kHeight * 0.5 + dot(away, axes.down) * focal / depth : 0.0, ahead ? focal / depth * unit : 0.0, seen ? 1 : 0);
            out << one;
        }
        out << "]";
    }
    out << "}\n";
    return static_cast<bool>(out);
}

} // namespace

int main(int argc, char** argv)
{
    std::vector<std::string> named;
    std::string where;
    std::string art;
    std::string to;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        std::string* const value = arg == "--where" ? &where : arg == "--art" ? &art : arg == "--out" ? &to : nullptr;
        if (value && i + 1 < argc)
            *value = argv[++i];
        else
            named.push_back(arg);
    }
    if (named.size() != 3 || (where.empty() && (art.empty() || to.empty())))
    {
        std::printf("painted3d_samples <village|lighthouse|lighthouse-start> <village.glb> <models folder> [--where file.json] [--art in.phx --out out.phx]\n");
        return 1;
    }
    Sample sample;
    const bool paint = !to.empty() && named[0] != "lighthouse-start";
    if (!(named[0] == "village" ? village(named[1], named[2], paint, sample) : lighthouse(named[2], paint, sample)))
        return 1;
    std::string error;
    std::string warning;
    bool readOnly = false;
    std::unique_ptr<fla::FLADocument> file;
    std::unique_ptr<fla::Document> fresh;
    fla::Document* document = nullptr;
    if (!art.empty())
    {
        file.reset(phx::load(art, error, warning, readOnly));
        document = file ? file->document : nullptr;
    }
    else
    {
        fresh = std::make_unique<fla::Document>(nullptr);
        document = fresh.get();
        auto* timeline = new fla::Timeline(document);
        auto* layer = new fla::Layer(timeline);
        layer->name = "3D";
        timeline->layers.push_back(layer);
        document->timelines.push_back(timeline);
    }
    fla::Layer* layer = document ? put(*document, sample, error) : nullptr;
    if (!layer)
    {
        std::printf("%s\n", error.c_str());
        return 1;
    }
    const scene3d::ScenePtr scene = scene3d::find(*document, *layer);
    if (!where.empty() && !sayWhere(sample, *layer, *scene->model, where))
        return 1;
    if (!to.empty() && !phx::save(*document, to, {}, error))
    {
        std::printf("%s\n", error.c_str());
        return 1;
    }
    return 0;
}
