#include "scene3d.h"

#include "command_stack.h"
#include "layer_commands.h"
#include "property_command.h"
#include "timeline_edit.h"
#include "tween_ease.h"

#include "../data/document.h"
#include "../data/frame.h"
#include "../data/layer.h"
#include "../data/symbol.h"
#include "../data/symbol_list.h"
#include "../data/timeline.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string_view>

namespace fla::scene3d {

namespace {

const char* const kScene = "phoenixScene3D";
const char* const kAir = "phoenixScene3DAir";
const char* const kCamera = "phoenixScene3DCamera";
const char* const kFollow = "phoenixScene3DFollow";
const char* const kLook = "phoenixScene3DLook";
const char* const kItems = "phoenixScene3DItems";
const char* const kFiles = "bin/phoenix_scene3d_";
const char* const kModelEnd = ".model";
const char* const kPaintEnd = ".paint";

const std::string* attribute(const Attributes& attributes, const char* name)
{
    for (const auto& entry : attributes)
        if (entry.first == name)
            return &entry.second;
    return nullptr;
}

void put(Attributes& attributes, const char* name, const std::string& value)
{
    for (auto& entry : attributes)
    {
        if (entry.first == name)
        {
            entry.second = value;
            return;
        }
    }
    attributes.emplace_back(name, value);
}

/// What a keyframe holds.
constexpr size_t kHeld = 8;
/// What a tween goes along, so that every number moves evenly: the distance
/// by its logarithm, and where the camera stands besides what it looks at.
constexpr size_t kValues = 11;
void values(const Shot& shot, double (&out)[kValues])
{
    const painted3d::Vec3 eye = shot.camera(1, 1).eye;
    const double all[kValues] = {shot.target.x, shot.target.y, shot.target.z, std::log(shot.distance), shot.turn, shot.rise,
        shot.roll, shot.fov, eye.x, eye.y, eye.z};
    std::copy(std::begin(all), std::end(all), out);
}

/// How fast a value goes through a key, from how fast it gets there and
/// leaves: none where it turns back, so that it never goes past a key.
double through(double before, double after)
{
    return before * after <= 0.0 ? 0.0 : 2.0 * before * after / (before + after);
}

std::pair<std::string, LazyBytes>* fileOf(Document& document, const std::string& path)
{
    for (auto& file : document.extraFiles)
        if (file.first == path)
            return &file;
    return nullptr;
}

LazyBytes paintBytes(const Scene& scene)
{
    // Turned to bytes when a save asks, from the strokes as they are now.
    return LazyBytes::generated([strokes = scene.painting.snapshot(), triangles = scene.model->triangles.size()] {
        const std::string bytes = painted3d::encodePainting(*strokes, triangles);
        return std::vector<uint8_t>(bytes.begin(), bytes.end());
    });
}

/// A model as it will be when the document is opened again.
std::shared_ptr<painted3d::Model> asRead(const painted3d::Model& model, std::string& error)
{
    auto kept = std::make_shared<painted3d::Model>();
    return painted3d::decodeModel(painted3d::encodeModel(model), *kept, error) ? kept : nullptr;
}

LazyBytes modelBytes(const std::shared_ptr<const painted3d::Model>& held)
{
    // From what never changes in it, as a save may be going on beside this.
    return LazyBytes::generated([held] {
        const std::string bytes = painted3d::encodeModel(*held);
        return std::vector<uint8_t>(bytes.begin(), bytes.end());
    });
}

std::string_view text(const std::vector<uint8_t>& bytes)
{
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

} // namespace

// Cameras ------------------------------------------------------------------

painted3d::Orbit Shot::orbit() const
{
    painted3d::Orbit orbit;
    orbit.target = target;
    orbit.distance = distance;
    orbit.turn = turn;
    orbit.rise = rise;
    orbit.fov = fov;
    return orbit;
}

painted3d::Camera Shot::camera(int width, int height) const
{
    painted3d::Camera camera = orbit().camera(width, height);
    camera.roll = roll;
    return camera;
}

Shot Shot::from(const painted3d::Orbit& orbit) const
{
    Shot shot;
    shot.target = orbit.target;
    shot.distance = orbit.distance;
    shot.turn = turn + std::remainder(orbit.turn - turn, 360.0);
    shot.rise = orbit.rise;
    shot.roll = roll;
    shot.fov = orbit.fov;
    return shot;
}

Shot Shot::traveled(double ahead, double right) const
{
    painted3d::Orbit at = orbit();
    at.travel(ahead, right);
    return from(at);
}

Shot Shot::looking(double left, double down) const
{
    const painted3d::Vec3 eye = camera(1, 1).eye;
    Shot shot = *this;
    shot.turn += left;
    shot.rise = std::clamp(rise + down, -89.0, 89.0);
    shot.target = shot.target + (eye - shot.camera(1, 1).eye);
    return shot;
}

bool Shot::operator==(const Shot& other) const
{
    return target.x == other.target.x && target.y == other.target.y && target.z == other.target.z && distance == other.distance
        && turn == other.turn && rise == other.rise && roll == other.roll && fov == other.fov;
}

bool isScene(const Layer& layer)
{
    return attribute(layer.extraAttributes, kScene) != nullptr;
}

std::string nameOf(const Layer& layer)
{
    const std::string* name = attribute(layer.extraAttributes, kScene);
    return name ? *name : std::string();
}

bool keyed(const Frame& frame)
{
    return attribute(frame.extraAttributes, kCamera) != nullptr;
}

Shot shotOf(const Frame& frame)
{
    Shot shot;
    const std::string* held = attribute(frame.extraAttributes, kCamera);
    if (!held)
        return shot;
    double* const members[kHeld] = {&shot.target.x, &shot.target.y, &shot.target.z, &shot.distance, &shot.turn, &shot.rise,
        &shot.roll, &shot.fov};
    const char* at = held->c_str();
    for (double* member : members)
    {
        char* end = nullptr;
        const double value = std::strtod(at, &end);
        if (end == at)
            break;
        if (std::isfinite(value))
            *member = value;
        at = end;
    }
    shot.distance = std::clamp(shot.distance, 0.05, 5000.0);
    shot.rise = std::clamp(shot.rise, -89.0, 89.0);
    shot.fov = std::clamp(shot.fov, 1.0, 150.0);
    return shot;
}

void setShot(Attributes& attributes, const Shot& shot)
{
    char buffer[256];
    std::snprintf(buffer, sizeof(buffer), "%.7g %.7g %.7g %.7g %.7g %.7g %.7g %.7g", shot.target.x, shot.target.y, shot.target.z,
        shot.distance, shot.turn, shot.rise, shot.roll, shot.fov);
    put(attributes, kCamera, buffer);
}

Shot shotAt(const Layer& layer, double frame)
{
    std::vector<const Frame*> keys;
    for (const Frame* each : layer.frames)
        if (each && keyed(*each))
            keys.push_back(each);
    if (keys.empty())
        return Shot();
    std::sort(keys.begin(), keys.end(), [](const Frame* a, const Frame* b) { return a->index < b->index; });
    size_t k = 0;
    while (k + 1 < keys.size() && keys[k + 1]->index <= frame)
        ++k;
    const Frame& from = *keys[k];
    const auto tweened = [&](size_t i) { return i + 1 < keys.size() && keys[i]->tweenType == TweenType::Motion; };
    if (!tweened(k) || frame <= from.index)
        return shotOf(from);

    double before[kValues];
    double a[kValues];
    double b[kValues];
    double after[kValues];
    values(shotOf(from), a);
    values(shotOf(*keys[k + 1]), b);
    // The path goes on through the keys on both sides, where it is tweened.
    const bool comes = k > 0 && tweened(k - 1);
    const bool goes = tweened(k + 1);
    if (comes)
        values(shotOf(*keys[k - 1]), before);
    if (goes)
        values(shotOf(*keys[k + 2]), after);
    const double span = keys[k + 1]->index - from.index;
    const double t = easeProgress((frame - from.index) / span, from.acceleration,
        from.hasCustomEase ? from.customEase : std::vector<Point>(), from.easeMethod);
    double at[kValues];
    for (size_t i = 0; i < kValues; ++i)
    {
        const double speed = (b[i] - a[i]) / span;
        double start = speed;
        double end = speed;
        if (comes)
            start = through((a[i] - before[i]) / (from.index - keys[k - 1]->index), speed);
        if (goes)
            end = through(speed, (after[i] - b[i]) / (keys[k + 2]->index - keys[k + 1]->index));
        // An ease that swings past the end goes on straight.
        if (t < 0.0 || t > 1.0)
        {
            at[i] = a[i] + (b[i] - a[i]) * t;
            continue;
        }
        const double t2 = t * t;
        const double t3 = t2 * t;
        at[i] = a[i] * (2.0 * t3 - 3.0 * t2 + 1.0) + b[i] * (3.0 * t2 - 2.0 * t3) + start * span * (t3 - 2.0 * t2 + t)
            + end * span * (t3 - t2);
    }
    Shot shot;
    shot.target = {at[0], at[1], at[2]};
    shot.distance = std::clamp(std::exp(at[3]), 0.05, 5000.0);
    shot.turn = at[4];
    shot.rise = std::clamp(at[5], -89.0, 89.0);
    shot.roll = at[6];
    shot.fov = std::clamp(at[7], 1.0, 150.0);
    // Going round a point keeps the point on its path, and the camera swings.
    // Looking round from one spot is the other way about: keep the camera on
    // its own, or it would wander from the spot in between.
    const auto went = [&](size_t i) { return std::hypot(b[i] - a[i], b[i + 1] - a[i + 1], b[i + 2] - a[i + 2]); };
    const double eyeWent = went(kHeld);
    const double targetWent = went(0);
    if (eyeWent < targetWent)
    {
        const double share = eyeWent / targetWent;
        const painted3d::Vec3 eye{at[kHeld], at[kHeld + 1], at[kHeld + 2]};
        const painted3d::Vec3 ahead = shot.target - shot.camera(1, 1).eye;
        shot.target = painted3d::mix(eye + ahead, shot.target, share * share * (3.0 - 2.0 * share));
    }
    return shot;
}

void key(CommandStack& commands, Layer& layer, int frame, const Shot& shot)
{
    const auto keyframe = [&]() -> Frame* {
        for (Frame* each : layer.frames)
            if (each && each->index == frame)
                return each;
        return nullptr;
    };
    commands.beginMacro("3D Camera");
    if (!keyframe())
        commands.push(CommandPtr(new EditFramesCommand({&layer}, "3D Camera", [&layer, frame](std::vector<Frame*>&) {
            Frame* span = timeline::spanAt(layer, frame);
            timeline::insertKeyframe(layer, frame, false);
            if (span && span->index < frame)
                span->tweenType = TweenType::Motion;
        })));
    if (Frame* at = keyframe())
    {
        Attributes after = at->extraAttributes;
        setShot(after, shot);
        commands.push(CommandPtr(new SetPropertyCommand<Attributes>(at->extraAttributes, at->extraAttributes, after, "3D Camera")));
    }
    commands.endMacro();
}

std::string followedBy(const Layer& layer)
{
    const std::string* name = attribute(layer.extraAttributes, kFollow);
    return name ? *name : std::string();
}

void setFollowed(Attributes& attributes, const std::string& name)
{
    if (!name.empty())
        put(attributes, kFollow, name);
    else
        attributes.erase(std::remove_if(attributes.begin(), attributes.end(), [](const auto& entry) { return entry.first == kFollow; }),
            attributes.end());
}

const Layer& cameraLayer(const Layer& layer)
{
    const auto* timeline = dynamic_cast<const Timeline*>(layer.parent);
    std::set<const Layer*> passed{&layer};
    const Layer* at = &layer;
    for (std::string name = followedBy(layer); timeline && !name.empty(); name = followedBy(*at))
    {
        const Layer* next = nullptr;
        for (const Layer* each : timeline->layers)
            if (!next && each && each->name == name && isScene(*each))
                next = each;
        if (!next || !passed.insert(next).second)
            return layer;
        at = next;
    }
    return *at;
}

Layer& cameraLayer(Layer& layer)
{
    return const_cast<Layer&>(cameraLayer(static_cast<const Layer&>(layer)));
}

std::vector<const Layer*> followable(const Layer& layer)
{
    std::vector<const Layer*> found;
    const auto* timeline = dynamic_cast<const Timeline*>(layer.parent);
    for (const Layer* each : timeline ? timeline->layers : std::vector<Layer*>())
        if (each && each != &layer && isScene(*each) && each->name != layer.name && &cameraLayer(*each) != &layer)
            found.push_back(each);
    return found;
}

painted3d::RenderSettings airOf(const Layer& layer)
{
    painted3d::RenderSettings air;
    const std::string* held = attribute(layer.extraAttributes, kAir);
    unsigned rgb = 0;
    double half = 0.0;
    if (!held || std::sscanf(held->c_str(), "#%x %lf", &rgb, &half) != 2 || !std::isfinite(half))
        return air;
    air.haze = {static_cast<float>(rgb >> 16 & 255) / 255.0f, static_cast<float>(rgb >> 8 & 255) / 255.0f,
        static_cast<float>(rgb & 255) / 255.0f};
    air.hazeHalf = std::max(half, 0.0);
    return air;
}

void setAir(Attributes& attributes, const painted3d::RenderSettings& air)
{
    const auto byte = [](float v) { return static_cast<unsigned>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "#%02X%02X%02X %.6g", byte(air.haze.r), byte(air.haze.g), byte(air.haze.b), air.hazeHalf);
    put(attributes, kAir, buffer);
}

// Scenes -------------------------------------------------------------------

ModelLook lookOf(const Layer& layer)
{
    const std::string* held = attribute(layer.extraAttributes, kLook);
    return !held ? ModelLook::Plain : *held == "materials" ? ModelLook::Materials : *held == "drawn" ? ModelLook::Drawn : ModelLook::Plain;
}

void setLook(Attributes& attributes, ModelLook look)
{
    if (look == ModelLook::Plain)
        attributes.erase(std::remove_if(attributes.begin(), attributes.end(), [](const auto& entry) { return entry.first == kLook; }),
            attributes.end());
    else
        put(attributes, kLook, look == ModelLook::Drawn ? "drawn" : "materials");
}

painted3d::Placement placementOf(const Layer& layer, const painted3d::Model& model, size_t item)
{
    painted3d::Placement placement = item < model.items.size() ? model.items[item].home : painted3d::Placement();
    const std::string* held = attribute(layer.extraAttributes, kItems);
    // Each as its number and what is said of it, a semicolon between.
    for (size_t at = 0; held && at < held->size();)
    {
        const size_t end = std::min(held->find(';', at), held->size());
        const std::string one = held->substr(at, end - at);
        at = end + 1;
        unsigned number = 0;
        painted3d::Placement given;
        int shown = 1;
        int loop = 1;
        if (std::sscanf(one.c_str(), "%u %lf %lf %lf %lf %lf %lf %lf %d %d %lf %lf %d", &number, &given.at.x, &given.at.y, &given.at.z,
                &given.turn, &given.tilt, &given.lean, &given.scale, &shown, &given.clip, &given.start, &given.speed, &loop) != 13
            || number != item)
            continue;
        given.shown = shown != 0;
        given.loop = loop != 0;
        bool sound = given.scale > 0.0;
        for (const double v : {given.at.x, given.at.y, given.at.z, given.turn, given.tilt, given.lean, given.scale, given.start, given.speed})
            sound = sound && std::isfinite(v) && std::fabs(v) < 1e9;
        if (sound)
            placement = given;
    }
    return placement;
}

void setPlacement(Attributes& attributes, size_t item, const painted3d::Placement& placement)
{
    char buffer[400];
    std::snprintf(buffer, sizeof(buffer), "%u %.9g %.9g %.9g %.7g %.7g %.7g %.7g %d %d %.7g %.7g %d", static_cast<unsigned>(item),
        placement.at.x, placement.at.y, placement.at.z, placement.turn, placement.tilt, placement.lean, placement.scale,
        placement.shown ? 1 : 0, placement.clip, placement.start, placement.speed, placement.loop ? 1 : 0);
    const std::string* held = attribute(attributes, kItems);
    std::string all;
    const std::string start = std::to_string(item) + " ";
    for (size_t at = 0; held && at < held->size();)
    {
        const size_t end = std::min(held->find(';', at), held->size());
        if (held->compare(at, start.size(), start) != 0)
            all += held->substr(at, end - at) + ";";
        at = end + 1;
    }
    put(attributes, kItems, all + buffer);
}

painted3d::Pose poseAt(const Layer& layer, const painted3d::Model& model, double frame, double frameRate)
{
    painted3d::Pose pose;
    for (size_t i = 0; i < model.items.size(); ++i)
    {
        painted3d::ItemPose now{placementOf(layer, model, i), 0.0};
        const painted3d::Rig* rig = model.items[i].rig.get();
        if (rig && now.place.clip >= 0 && now.place.clip < static_cast<int>(rig->clips.size()))
        {
            const double length = rig->clips[static_cast<size_t>(now.place.clip)].length;
            const double gone = std::max(frame - now.place.start, 0.0) / (frameRate > 0.0 ? frameRate : 24.0) * now.place.speed;
            const double from = now.place.speed < 0.0 ? length : 0.0;
            if (length > 0.0 && now.place.loop)
            {
                now.time = std::fmod(gone, length);
                now.time += now.time < 0.0 ? length : 0.0;
            }
            else
            {
                now.time = std::clamp(from + gone, 0.0, length);
            }
        }
        pose.push_back(now);
    }
    return pose;
}

Scene::Scene(std::string name, std::shared_ptr<painted3d::Model> model, std::vector<painted3d::SurfaceStroke> strokes)
    : name(std::move(name))
    , model(std::move(model))
    , painting(*this->model, std::move(strokes))
{}

void Scene::take(std::shared_ptr<painted3d::Model> next)
{
    painting.take(*next);
    // What drew it reads the model it had.
    painter = nullptr;
    model = std::move(next);
    changed(0);
}

void Scene::changed(size_t first)
{
    unseen = std::min(unseen, first);
    ++_revision;
}

ScenePtr find(const Document& document, const std::string& name)
{
    if (name.empty())
        return nullptr;
    const auto held = document.scenes3d.find(name);
    if (held != document.scenes3d.end())
        return held->second;
    const LazyBytes* model = nullptr;
    const LazyBytes* paint = nullptr;
    for (const auto& file : document.extraFiles)
    {
        if (file.first == "bin/" + name + kModelEnd)
            model = &file.second;
        else if (file.first == "bin/" + name + kPaintEnd)
            paint = &file.second;
    }
    if (!model)
        return nullptr;
    // One that can't be read is kept as null, not to try on every frame.
    ScenePtr& scene = document.scenes3d[name];
    auto read = std::make_shared<painted3d::Model>();
    std::vector<painted3d::SurfaceStroke> strokes;
    std::string error;
    if (painted3d::decodeModel(text(model->get()), *read, error)
        && (!paint || painted3d::decodePainting(text(paint->get()), *read, strokes, error)))
        scene = std::make_shared<Scene>(name, std::move(read), std::move(strokes));
    return scene;
}

ScenePtr find(const Document& document, const Layer& layer)
{
    return find(document, nameOf(layer));
}

bool isSceneFile(const std::string& path)
{
    return path.rfind(kFiles, 0) == 0;
}

bool isSceneAttribute(const std::string& name)
{
    return name.rfind(kScene, 0) == 0;
}

void dropUnused(Document& document)
{
    auto& files = document.extraFiles;
    if (std::none_of(files.begin(), files.end(), [](const auto& file) { return isSceneFile(file.first); }))
        return;
    std::set<std::string> shown;
    const auto note = [&](const std::vector<Timeline*>& timelines) {
        for (const Timeline* timeline : timelines)
            for (const Layer* layer : timeline ? timeline->layers : std::vector<Layer*>())
                if (layer && isScene(*layer))
                    for (const char* end : {kModelEnd, kPaintEnd})
                        shown.insert("bin/" + nameOf(*layer) + end);
    };
    note({document.timelines.begin(), document.timelines.end()});
    if (document.symbolList)
        for (const Symbol* symbol : document.symbolList->symbols)
            if (symbol)
                note({symbol->timelines.begin(), symbol->timelines.end()});
    files.erase(std::remove_if(files.begin(), files.end(),
                    [&](const auto& file) { return isSceneFile(file.first) && !shown.count(file.first); }),
        files.end());
}

Layer* newSceneLayer(const Timeline& timeline, const Scene& scene, int frames)
{
    Layer* layer = newLayerFor(timeline, false);
    layer->name = "3D Scene";
    layer->autoNamed = false;
    layer->extraAttributes.emplace_back(kScene, scene.name);
    painted3d::Orbit orbit;
    orbit.fit(scene.model->bounds());
    for (Frame* frame : layer->frames)
    {
        frame->duration = std::max(1, frames);
        setShot(frame->extraAttributes, Shot().from(orbit));
    }
    layer->lastFrame = std::max(1, frames) - 1;
    return layer;
}

ScenePtr make(const Document& document, painted3d::Model model, std::vector<painted3d::SurfaceStroke> strokes, std::string& error)
{
    if (model.triangles.empty())
    {
        error = "The model has nothing to paint on.";
        return nullptr;
    }
    painted3d::settleSize(model);
    auto kept = asRead(model, error);
    if (!kept)
        return nullptr;
    int number = 1;
    const auto taken = [&](const std::string& name) {
        if (document.scenes3d.count(name))
            return true;
        for (const auto& file : document.extraFiles)
            if (file.first == "bin/" + name + kModelEnd || file.first == "bin/" + name + kPaintEnd)
                return true;
        return false;
    };
    // The name is the start of its files', without the folder.
    const std::string start = std::string(kFiles).substr(4);
    while (taken(start + std::to_string(number)))
        ++number;
    return std::make_shared<Scene>(start + std::to_string(number), std::move(kept), std::move(strokes));
}

std::shared_ptr<painted3d::Model> withModel(const Scene& scene, const painted3d::Model& added, const painted3d::Vec3& at,
    double view, std::string& error)
{
    if (added.triangles.empty())
    {
        error = "The model has nothing to paint on.";
        return nullptr;
    }
    const auto across = [](const painted3d::Bounds& bounds) { return painted3d::length(bounds.high - bounds.low); };
    const painted3d::Bounds box = added.bounds();
    const double size = std::max(across(box), 1e-9);
    painted3d::Placement home = added.items.front().home;
    home.scale = scene.model->items.front().unit;
    // In centimeters where the rest is in meters, say: it would tower over
    // everything, or not be seen at all.
    if (size * home.scale > view || size * home.scale < view / 50.0)
        home.scale = 0.35 * view / size;
    home.at = at - painted3d::Vec3{(box.low.x + box.high.x) * 0.5, box.low.y, (box.low.z + box.high.z) * 0.5} * home.scale;
    return asRead(painted3d::joined(*scene.model, added, home), error);
}

AddModelCommand::AddModelCommand(Document* document, ScenePtr scene, std::shared_ptr<painted3d::Model> model)
    : _document(document)
    , _scene(std::move(scene))
    , _before(_scene->model)
    , _after(std::move(model))
{}

void AddModelCommand::take(const std::shared_ptr<painted3d::Model>& model)
{
    _scene->take(model);
    if (auto* file = fileOf(*_document, "bin/" + _scene->name + kModelEnd))
        file->second = modelBytes(model);
    // It says how many triangles it is for.
    if (auto* file = fileOf(*_document, "bin/" + _scene->name + kPaintEnd))
        file->second = paintBytes(*_scene);
}

AddSceneCommand::AddSceneCommand(Document* document, ScenePtr scene)
    : _document(document)
    , _scene(std::move(scene))
{
    _files.emplace_back("bin/" + _scene->name + kModelEnd, LazyBytes());
    _files.emplace_back("bin/" + _scene->name + kPaintEnd, LazyBytes());
}

void AddSceneCommand::redo()
{
    _files.front().second = modelBytes(_scene->model);
    _files.back().second = paintBytes(*_scene);
    _document->scenes3d[_scene->name] = _scene;
    for (const auto& file : _files)
        _document->extraFiles.push_back(file);
}

void AddSceneCommand::undo()
{
    // The scene itself stays known, so that its name is not used again.
    auto& files = _document->extraFiles;
    files.erase(std::remove_if(files.begin(), files.end(),
                    [this](const auto& file) { return file.first == _files[0].first || file.first == _files[1].first; }),
        files.end());
}

PaintSceneCommand::PaintSceneCommand(Document* document, ScenePtr scene, const char* name)
    : _document(document)
    , _scene(std::move(scene))
    , _name(name)
{}

void PaintSceneCommand::redo()
{
    if (!_done)
        _scene->changed(_scene->painting.redo());
    _done = true;
    if (auto* file = fileOf(*_document, "bin/" + _scene->name + kPaintEnd))
        file->second = paintBytes(*_scene);
}

void PaintSceneCommand::undo()
{
    _scene->changed(_scene->painting.undo());
    _done = false;
    if (auto* file = fileOf(*_document, "bin/" + _scene->name + kPaintEnd))
        file->second = paintBytes(*_scene);
}

} // namespace fla::scene3d
