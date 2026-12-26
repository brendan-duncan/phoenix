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
#include <array>
#include <cctype>
#include <optional>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <set>
#include <string_view>

namespace fla::scene3d {

namespace {

constexpr double kPi = 3.14159265358979323846;

const char* const kScene = "phoenixScene3D";
const char* const kAir = "phoenixScene3DAir";
const char* const kCamera = "phoenixScene3DCamera";
const char* const kFollow = "phoenixScene3DFollow";
const char* const kLook = "phoenixScene3DLook";
const char* const kStrokes = "phoenixScene3DStrokes";
const char* const kMotion = "phoenixScene3DMotion";
const char* const kDrawing = "phoenixScene3DDrawing";
const char* const kLines = "phoenixScene3DLines";
const char* const kItems = "phoenixScene3DItems";
const char* const kPin = "phoenixScene3DPin";
const char* const kPinAt = "phoenixScene3DPinAt";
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
painted3d::Vec3 through(const painted3d::Vec3& before, const painted3d::Vec3& after)
{
    return {through(before.x, after.x), through(before.y, after.y), through(before.z, after.z)};
}

std::string wayText(const painted3d::Vec3& way)
{
    char buffer[80];
    std::snprintf(buffer, sizeof(buffer), "%.7g %.7g %.7g", way.x, way.y, way.z);
    return buffer;
}
bool waySound(const painted3d::Vec3& way)
{
    return std::fabs(way.x) < 1e9 && std::fabs(way.y) < 1e9 && std::fabs(way.z) < 1e9;
}

/// A value \a t of the way from one key to the next, \a span frames on. How
/// fast it goes before the first and after the second counts when it comes
/// from a key there or goes on to one.
double between(double before, double a, double b, double after, bool comes, bool goes, double span, double t, const double* leaves = nullptr,
    const double* arrives = nullptr)
{
    // An ease that swings past the end goes on straight.
    if (t < 0.0 || t > 1.0)
        return a + (b - a) * t;
    const double speed = (b - a) / span;
    // How fast it goes at the keys may be given.
    const double start = leaves ? *leaves : comes ? through(before, speed) : speed;
    const double end = arrives ? *arrives : goes ? through(speed, after) : speed;
    const double t2 = t * t;
    const double t3 = t2 * t;
    return a * (2.0 * t3 - 3.0 * t2 + 1.0) + b * (3.0 * t2 - 2.0 * t3) + start * span * (t3 - 2.0 * t2 + t) + end * span * (t3 - t2);
}

std::pair<std::string, LazyBytes>* fileOf(Document& document, const std::string& path)
{
    for (auto& file : document.extraFiles)
        if (file.first == path)
            return &file;
    return nullptr;
}

Frame* keyframeOn(const Layer& layer, int index)
{
    for (Frame* each : layer.frames)
        if (each && each->index == index)
            return each;
    return nullptr;
}

/// The camera's last keyframe before a frame.
Frame* cameraBefore(const Layer& layer, int index)
{
    Frame* last = nullptr;
    for (Frame* each : layer.frames)
        if (each && each->index < index && keyed(*each) && (!last || each->index > last->index))
            last = each;
    return last;
}

// What keyframes hold of models is a list with a semicolon between, each
// with the model's number and a letter: "m" for where it stands, "c" for
// what it plays from there on, begun so many frames after the keyframe, "w"
// for how its path goes through there when that was shaped by hand. What the
// layer itself says is of the same kind: "f" when a model faces its way, "l"
// when it is locked, "g" for the model whose ground it stays on.

std::string recordOf(size_t item, char kind)
{
    return std::to_string(item) + ' ' + kind + ' ';
}

const char* recordIn(const Attributes& attributes, size_t item, char kind)
{
    const std::string* held = attribute(attributes, kItems);
    const std::string start = recordOf(item, kind);
    for (size_t at = 0; held && at < held->size();)
    {
        if (held->compare(at, start.size(), start) == 0)
            return held->c_str() + at + start.size();
        const size_t end = held->find(';', at);
        at = end == std::string::npos ? held->size() : end + 1;
    }
    return nullptr;
}

/// Puts a record in the place of the one there is, or with none given takes
/// that away.
void setRecord(Attributes& attributes, size_t item, char kind, const std::string& record)
{
    const std::string* held = attribute(attributes, kItems);
    const std::string start = recordOf(item, kind);
    std::string all;
    for (size_t at = 0; held && at < held->size();)
    {
        const size_t end = std::min(held->find(';', at), held->size());
        if (end > at && held->compare(at, start.size(), start) != 0)
            all += (all.empty() ? "" : ";") + held->substr(at, end - at);
        at = end + 1;
    }
    if (!record.empty())
        all += (all.empty() ? "" : ";") + start + record;
    if (!all.empty())
        put(attributes, kItems, all);
    else
        attributes.erase(std::remove_if(attributes.begin(), attributes.end(), [](const auto& entry) { return entry.first == kItems; }),
            attributes.end());
}

/// How a model is stretched, for the end of a record: nothing when it isn't.
std::string stretchText(const painted3d::Vec3& stretch)
{
    if (stretch == painted3d::Vec3{1.0, 1.0, 1.0})
        return {};
    char buffer[80];
    std::snprintf(buffer, sizeof(buffer), " %.7g %.7g %.7g", stretch.x, stretch.y, stretch.z);
    return buffer;
}

bool stretchSound(const painted3d::Vec3& stretch)
{
    for (const double v : {stretch.x, stretch.y, stretch.z})
        if (!(v > 0.0) || !(v < 1e9))
            return false;
    return true;
}

/// Takes away all that is said of a model.
void forget(Attributes& attributes, size_t item)
{
    const std::string* held = attribute(attributes, kItems);
    if (!held)
        return;
    const std::string start = std::to_string(item) + ' ';
    std::string all;
    for (size_t at = 0; at < held->size();)
    {
        const size_t end = std::min(held->find(';', at), held->size());
        if (end > at && held->compare(at, start.size(), start) != 0)
            all += (all.empty() ? "" : ";") + held->substr(at, end - at);
        at = end + 1;
    }
    if (!all.empty())
        put(attributes, kItems, all);
    else
        std::erase_if(attributes, [](const auto& entry) { return entry.first == kItems; });
}

void setKey(Attributes& attributes, size_t item, const ModelKey& key)
{
    const painted3d::Placement& p = key.place;
    char buffer[400];
    std::snprintf(buffer, sizeof(buffer), "%.9g %.9g %.9g %.7g %.7g %.7g %.7g %d %d %.5g%s", p.at.x, p.at.y, p.at.z, p.turn, p.tilt, p.lean,
        p.scale, p.shown ? 1 : 0, key.moves ? 1 : 0, key.ease, stretchText(p.stretch).c_str());
    setRecord(attributes, item, 'm', buffer);
    setRecord(attributes, item, 'w', key.way ? wayText(*key.way) : std::string());
}

void setClip(Attributes& attributes, size_t item, const painted3d::Placement& p, int frame)
{
    char buffer[160];
    std::snprintf(buffer, sizeof(buffer), "%d %.7g %.7g %d %.7g %d %d", p.clip, p.start - frame, p.speed, p.loop ? 1 : 0, p.blend, p.inStep ? 1 : 0,
        p.byGround ? 1 : 0);
    setRecord(attributes, item, 'c', buffer);
}

bool clipOf(const Frame& frame, size_t item, painted3d::Placement& out)
{
    const char* held = recordIn(frame.extraAttributes, item, 'c');
    int clip = -1;
    double start = 0.0;
    double speed = 1.0;
    int loop = 1;
    double blend = 0.0;
    int inStep = 0;
    int byGround = 0;
    if (!held || std::sscanf(held, "%d %lf %lf %d %lf %d %d", &clip, &start, &speed, &loop, &blend, &inStep, &byGround) < 4 || !(std::fabs(start) < 1e9)
        || !(std::fabs(speed) < 1e9))
        return false;
    out.clip = clip;
    out.start = start + frame.index;
    out.speed = speed;
    out.loop = loop != 0;
    out.blend = blend > 0.0 && blend < 1e6 ? blend : 0.0;
    out.inStep = inStep != 0;
    out.byGround = byGround != 0;
    return true;
}

/// Whether two stand alike, whatever they play, and the other way about.
bool standAlike(const painted3d::Placement& a, const painted3d::Placement& b)
{
    return a.at == b.at && a.turn == b.turn && a.tilt == b.tilt && a.lean == b.lean && a.scale == b.scale && a.stretch == b.stretch
        && a.shown == b.shown;
}
bool playAlike(const painted3d::Placement& a, const painted3d::Placement& b)
{
    return a.clip == b.clip && a.start == b.start && a.speed == b.speed && a.loop == b.loop && a.blend == b.blend
        && a.inStep == b.inStep && a.byGround == b.byGround;
}

painted3d::Placement standing(const painted3d::Placement& where, const painted3d::Placement& playing)
{
    painted3d::Placement both = where;
    both.clip = playing.clip;
    both.start = playing.start;
    both.speed = playing.speed;
    both.loop = playing.loop;
    both.blend = playing.blend;
    both.inStep = playing.inStep;
    both.byGround = playing.byGround;
    return both;
}

/// A model's keyframes in order, with their frames.
using Keys = std::vector<std::pair<int, ModelKey>>;
Keys keysOf(const Layer& layer, size_t item)
{
    Keys keys;
    ModelKey key;
    for (const Frame* each : layer.frames)
        if (each && modelKeyOf(*each, item, key))
            keys.emplace_back(each->index, key);
    std::sort(keys.begin(), keys.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    return keys;
}

/// The one it is at or past on a frame, or the first.
size_t keyAt(const Keys& keys, double frame)
{
    size_t k = 0;
    while (k + 1 < keys.size() && keys[k + 1].first <= frame)
        ++k;
    return k;
}

/// Where a model is on its way from a keyframe to the next.
painted3d::Placement along(const Keys& keys, size_t k, double frame)
{
    constexpr size_t kMoved = 10;
    const auto valuesOf = [&](size_t i, double (&out)[kMoved]) {
        const painted3d::Placement& p = keys[i].second.place;
        const double all[kMoved] = {p.at.x, p.at.y, p.at.z, p.turn, p.tilt, p.lean, std::log(p.scale), std::log(p.stretch.x),
            std::log(p.stretch.y), std::log(p.stretch.z)};
        std::copy(std::begin(all), std::end(all), out);
    };
    double before[kMoved] = {};
    double a[kMoved];
    double b[kMoved];
    double after[kMoved] = {};
    valuesOf(k, a);
    valuesOf(k + 1, b);
    const bool comes = k > 0 && keys[k - 1].second.moves;
    const bool goes = k + 2 < keys.size() && keys[k + 1].second.moves;
    if (comes)
        valuesOf(k - 1, before);
    if (goes)
        valuesOf(k + 2, after);
    const double span = keys[k + 1].first - keys[k].first;
    const double t = easeProgress((frame - keys[k].first) / span, static_cast<int>(std::lround(keys[k].second.ease)), {});
    const auto& leaves = keys[k].second.way;
    const auto& arrives = keys[k + 1].second.way;
    const double first[3] = {leaves ? leaves->x : 0.0, leaves ? leaves->y : 0.0, leaves ? leaves->z : 0.0};
    const double last[3] = {arrives ? arrives->x : 0.0, arrives ? arrives->y : 0.0, arrives ? arrives->z : 0.0};
    double at[kMoved];
    for (size_t i = 0; i < kMoved; ++i)
        at[i] = between(comes ? (a[i] - before[i]) / (keys[k].first - keys[k - 1].first) : 0.0, a[i], b[i],
            goes ? (after[i] - b[i]) / (keys[k + 2].first - keys[k + 1].first) : 0.0, comes, goes, span, t, leaves && i < 3 ? &first[i] : nullptr,
            arrives && i < 3 ? &last[i] : nullptr);
    painted3d::Placement place = keys[k].second.place;
    place.at = {at[0], at[1], at[2]};
    place.turn = at[3];
    place.tilt = at[4];
    place.lean = at[5];
    place.scale = std::exp(at[6]);
    place.stretch = {std::exp(at[7]), std::exp(at[8]), std::exp(at[9])};
    return place;
}

/// How far into its clip a model is on a frame, in seconds.
double momentOf(const painted3d::Rig& rig, const painted3d::Placement& playing, double frame, double frameRate)
{
    if (playing.clip < 0 || playing.clip >= static_cast<int>(rig.clips.size()))
        return 0.0;
    const double length = rig.clips[static_cast<size_t>(playing.clip)].length;
    const double gone = std::max(frame - playing.start, 0.0) / (frameRate > 0.0 ? frameRate : 24.0) * playing.speed;
    if (length > 0.0 && playing.loop)
    {
        const double time = std::fmod(gone, length);
        return time < 0.0 ? time + length : time;
    }
    return std::clamp((playing.speed < 0.0 ? length : 0.0) + gone, 0.0, length);
}

/// How much of a clip there is so many frames after it was switched to,
/// starting and ending gently.
double mixed(double blend, double frames)
{
    const double t = blend > 0.0 ? std::clamp(frames / blend, 0.0, 1.0) : 1.0;
    return t * t * (3.0 - 2.0 * t);
}

void setLayer(CommandStack& commands, Layer& layer, size_t item, const painted3d::Placement& to, const char* name)
{
    Attributes after = layer.extraAttributes;
    setPlacement(after, item, to);
    if (after != layer.extraAttributes)
        commands.push(CommandPtr(new SetPropertyCommand<Attributes>(layer.extraAttributes, layer.extraAttributes, after, name)));
}

/// Changes what the keyframe on a frame holds of models. One made for that
/// has no camera, so the camera goes on over it as it did. With \a moving,
/// the timeline shows an arrow to it, unless that would move the camera.
void edit(CommandStack& commands, Layer& layer, int frame, const char* name, const std::function<void(Attributes&)>& change,
    bool moving = false)
{
    if (Frame* at = keyframeOn(layer, frame))
    {
        Attributes after = at->extraAttributes;
        change(after);
        if (after != at->extraAttributes)
            commands.push(CommandPtr(new SetPropertyCommand<Attributes>(at->extraAttributes, at->extraAttributes, after, name)));
        return;
    }
    commands.push(CommandPtr(new EditFramesCommand({&layer}, name, [&layer, frame, change, moving](std::vector<Frame*>&) {
        Frame* span = timeline::spanAt(layer, frame);
        Frame* key = timeline::insertKeyframe(layer, frame, false);
        if (!key)
            return;
        const bool filmed = std::any_of(layer.frames.begin(), layer.frames.end(),
            [&](const Frame* each) { return each && each != key && each->index > frame && keyed(*each); });
        if (moving && span && span->index < frame && (!filmed || !keyed(*span)))
            span->tweenType = TweenType::Motion;
        Attributes& held = key->extraAttributes;
        held.erase(std::remove_if(held.begin(), held.end(),
                       [](const auto& entry) { return entry.first == kCamera || entry.first == kStrokes || entry.first == kDrawing; }), held.end());
        change(held);
    })));
}

/// Takes away the keyframes that held models and now hold nothing.
void tidy(CommandStack& commands, Layer& layer, const std::vector<int>& frames, const char* name)
{
    std::vector<int> bare;
    for (const int index : frames)
    {
        const Frame* at = keyframeOn(layer, index);
        if (at && index > 0 && at->elements.empty() && at->name.empty() && at->extraChildren.empty()
            && std::all_of(at->extraAttributes.begin(), at->extraAttributes.end(),
                [](const auto& entry) { return entry.first == "parentLayerIndex"; }))
            bare.push_back(index);
    }
    if (!bare.empty())
        commands.push(CommandPtr(new EditFramesCommand({&layer}, name, [&layer, bare](std::vector<Frame*>& removed) {
            for (const int index : bare)
                timeline::clearKeyframe(layer, index, removed);
        })));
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
    // The names of its items do.
    std::vector<std::string> names;
    for (const painted3d::Item& item : held->items)
        names.push_back(item.name);
    return LazyBytes::generated([held, names = std::move(names)] {
        const std::string bytes = painted3d::encodeModel(*held, &names);
        return std::vector<uint8_t>(bytes.begin(), bytes.end());
    });
}

/// Has a scene go on with \a model, in the document's files as well.
void take(Document& document, Scene& scene, const std::shared_ptr<painted3d::Model>& model)
{
    scene.take(model);
    if (auto* file = fileOf(document, "bin/" + scene.name + kModelEnd))
        file->second = modelBytes(model);
    // It says how many triangles it is for.
    if (auto* file = fileOf(document, "bin/" + scene.name + kPaintEnd))
        file->second = paintBytes(scene);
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
    shot.way = way;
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
        && turn == other.turn && rise == other.rise && roll == other.roll && fov == other.fov && way == other.way;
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

namespace {

Shot shotIn(const Attributes& attributes)
{
    Shot shot;
    const std::string* held = attribute(attributes, kCamera);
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
    painted3d::Vec3 way;
    if (std::sscanf(at, "%lf %lf %lf", &way.x, &way.y, &way.z) == 3 && waySound(way))
        shot.way = way;
    return shot;
}

} // namespace

Shot shotOf(const Frame& frame)
{
    return shotIn(frame.extraAttributes);
}

void setShot(Attributes& attributes, const Shot& shot)
{
    char buffer[256];
    std::snprintf(buffer, sizeof(buffer), "%.7g %.7g %.7g %.7g %.7g %.7g %.7g %.7g", shot.target.x, shot.target.y, shot.target.z,
        shot.distance, shot.turn, shot.rise, shot.roll, shot.fov);
    put(attributes, kCamera, buffer + (shot.way ? ' ' + wayText(*shot.way) : std::string()));
}

namespace {

/// \a shot with the camera at \a eye instead, looking at the same point.
Shot seenFrom(Shot shot, const painted3d::Vec3& eye)
{
    const painted3d::Vec3 off = eye - shot.target;
    const double far = painted3d::length(off);
    if (far < 0.05)
        return shot;
    shot.distance = std::min(far, 5000.0);
    // Straight above it, there is no telling which way it is turned.
    if (std::hypot(off.x, off.z) > far * 1e-6)
        shot.turn += std::remainder(std::atan2(off.x, off.z) * 180.0 / kPi - shot.turn, 360.0);
    shot.rise = std::clamp(std::asin(std::clamp(off.y / far, -1.0, 1.0)) * 180.0 / kPi, -89.0, 89.0);
    return shot;
}

/// How the path goes through a frame between two keys, when one of them was
/// shaped by hand: one put in there then leaves the path as it is.
std::optional<painted3d::Vec3> wayAt(bool shaped, double frame, const std::function<painted3d::Vec3(double)>& at)
{
    if (!shaped)
        return std::nullopt;
    constexpr double kBit = 1e-3;
    return (at(frame + kBit) - at(frame - kBit)) * (0.5 / kBit);
}

std::optional<painted3d::Vec3> cameraWayAt(const Layer& layer, double frame)
{
    const Frame* before = nullptr;
    const Frame* after = nullptr;
    for (const Frame* each : layer.frames)
    {
        if (!each || !keyed(*each))
            continue;
        if (each->index <= frame && (!before || each->index > before->index))
            before = each;
        if (each->index > frame && (!after || each->index < after->index))
            after = each;
    }
    const bool shaped = before && after && before->index < frame && before->tweenType == TweenType::Motion && (shotOf(*before).way || shotOf(*after).way);
    return wayAt(shaped, frame, [&](double at) { return shotAt(layer, at).camera(1, 1).eye; });
}

/// The knots of a path by where its keys are, whether it goes on from each,
/// and how it goes through when that is given.
struct Through
{
    int frame = 0;
    painted3d::Vec3 at;
    bool moves = false;
    std::optional<painted3d::Vec3> way;
};
std::vector<Knot> knotsOf(const std::vector<Through>& keys)
{
    std::vector<Knot> knots;
    for (size_t k = 0; k < keys.size(); ++k)
    {
        Knot knot;
        knot.frame = keys[k].frame;
        knot.at = keys[k].at;
        knot.before = k > 0 && keys[k - 1].moves ? keys[k].frame - keys[k - 1].frame : 0;
        knot.after = k + 1 < keys.size() && keys[k].moves ? keys[k + 1].frame - keys[k].frame : 0;
        const painted3d::Vec3 came = knot.before ? (keys[k].at - keys[k - 1].at) * (1.0 / knot.before) : painted3d::Vec3{};
        const painted3d::Vec3 goes = knot.after ? (keys[k + 1].at - keys[k].at) * (1.0 / knot.after) : painted3d::Vec3{};
        knot.bent = keys[k].way.has_value();
        knot.way = knot.bent ? *keys[k].way : knot.before && knot.after ? through(came, goes) : knot.before ? came : goes;
        knots.push_back(knot);
    }
    return knots;
}

} // namespace

std::vector<Knot> cameraKnots(const Layer& layer)
{
    std::vector<Through> keys;
    for (const Frame* each : layer.frames)
        if (each && keyed(*each))
        {
            const Shot shot = shotOf(*each);
            keys.push_back({each->index, shot.camera(1, 1).eye, each->tweenType == TweenType::Motion, shot.way});
        }
    std::sort(keys.begin(), keys.end(), [](const Through& a, const Through& b) { return a.frame < b.frame; });
    return knotsOf(keys);
}

std::vector<Knot> modelKnots(const Layer& layer, size_t item)
{
    std::vector<Through> keys;
    for (const auto& [frame, key] : keysOf(layer, item))
        keys.push_back({frame, key.place.at, key.moves, key.way});
    return knotsOf(keys);
}

void moveCameraKnot(Attributes& attributes, const painted3d::Vec3& by)
{
    const Shot shot = shotIn(attributes);
    setShot(attributes, seenFrom(shot, shot.camera(1, 1).eye + by));
}

void moveCameraTarget(Attributes& attributes, const painted3d::Vec3& by)
{
    Shot shot = shotIn(attributes);
    const painted3d::Vec3 eye = shot.camera(1, 1).eye;
    shot.target = shot.target + by;
    setShot(attributes, seenFrom(shot, eye));
}

void bendCameraKnot(Attributes& attributes, const std::optional<painted3d::Vec3>& way)
{
    Shot shot = shotIn(attributes);
    shot.way = way;
    setShot(attributes, shot);
}

void moveModelKnot(Frame& frame, size_t item, const painted3d::Vec3& by)
{
    ModelKey key;
    if (!modelKeyOf(frame, item, key))
        return;
    key.place.at = key.place.at + by;
    setKey(frame.extraAttributes, item, key);
}

void bendModelKnot(Frame& frame, size_t item, const std::optional<painted3d::Vec3>& way)
{
    ModelKey key;
    if (!modelKeyOf(frame, item, key))
        return;
    key.way = way;
    setKey(frame.extraAttributes, item, key);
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
        at[i] = between(comes ? (a[i] - before[i]) / (from.index - keys[k - 1]->index) : 0.0, a[i], b[i],
            goes ? (after[i] - b[i]) / (keys[k + 2]->index - keys[k + 1]->index) : 0.0, comes, goes, span, t);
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
    const Shot first = shotOf(from);
    const Shot last = shotOf(*keys[k + 1]);
    if (first.way || last.way)
    {
        // Along the path it was given, looking where it would have.
        const auto speed = [&](const std::optional<painted3d::Vec3>& way) { return way ? std::array{way->x, way->y, way->z} : std::array{0.0, 0.0, 0.0}; };
        const auto leaves = speed(first.way);
        const auto arrives = speed(last.way);
        double eye[3];
        for (size_t i = 0; i < 3; ++i)
        {
            const size_t v = kHeld + i;
            eye[i] = between(comes ? (a[v] - before[v]) / (from.index - keys[k - 1]->index) : 0.0, a[v], b[v],
                goes ? (after[v] - b[v]) / (keys[k + 2]->index - keys[k + 1]->index) : 0.0, comes, goes, span, t, first.way ? &leaves[i] : nullptr,
                last.way ? &arrives[i] : nullptr);
        }
        return seenFrom(shot, {eye[0], eye[1], eye[2]});
    }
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

Shot shotToKey(const Layer& layer, double frame)
{
    Shot shot = shotAt(layer, frame);
    if (const std::optional<painted3d::Vec3> way = cameraWayAt(layer, frame))
        shot.way = way;
    return shot;
}

void goOnAs(const Layer& layer, Frame& frame)
{
    const Frame* last = cameraBefore(layer, frame.index);
    if (!last || last->index + std::max(last->duration, 1) == frame.index)
        return;
    frame.tweenType = last->tweenType;
    frame.acceleration = last->acceleration;
    frame.hasCustomEase = last->hasCustomEase;
    frame.customEase = last->customEase;
    frame.hasEase = last->hasEase;
    frame.easeMethod = last->easeMethod;
}

Frame* cameraKeyframe(CommandStack& commands, Layer& layer, int frame, bool& made)
{
    Frame* at = keyframeOn(layer, frame);
    made = !at || !keyed(*at);
    if (!made)
        return at;
    commands.push(CommandPtr(new EditFramesCommand({&layer}, "3D Camera", [&layer, frame](std::vector<Frame*>&) {
        const Shot shot = shotToKey(layer, frame);
        Frame* key = timeline::insertKeyframe(layer, frame, false);
        Frame* last = cameraBefore(layer, frame);
        if (!key)
            return;
        if (!keyed(*key))
        {
            if (last)
                key->tweenType = last->tweenType;
            setShot(key->extraAttributes, shot);
        }
        if (last)
            last->tweenType = TweenType::Motion;
    })));
    return keyframeOn(layer, frame);
}

void key(CommandStack& commands, Layer& layer, int frame, const Shot& shot)
{
    commands.beginMacro("3D Camera");
    bool made = false;
    if (Frame* at = cameraKeyframe(commands, layer, frame, made))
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

namespace {

/// Leaves \a name out, or writes \a text for it.
void putOrDrop(Attributes& attributes, const char* name, const std::string& text)
{
    if (!text.empty())
        put(attributes, name, text);
    else
        attributes.erase(std::remove_if(attributes.begin(), attributes.end(), [&](const auto& entry) { return entry.first == name; }),
            attributes.end());
}

/// The keyframe that has \a says before or on a frame, and the one after.
template <typename Says>
std::pair<const Frame*, const Frame*> around(const Layer& layer, double frame, const Says& says)
{
    const Frame* before = nullptr;
    const Frame* after = nullptr;
    for (const Frame* each : layer.frames)
    {
        if (!each || !says(*each))
            continue;
        if (each->index <= frame && (!before || each->index > before->index))
            before = each;
        if (each->index > frame && (!after || each->index < after->index))
            after = each;
    }
    return {before, after};
}

} // namespace

bool strokesKeyed(const Frame& frame)
{
    return attribute(frame.extraAttributes, kStrokes) != nullptr;
}

StrokeLook strokeLookOf(const Frame& frame)
{
    StrokeLook look;
    const std::string* held = attribute(frame.extraAttributes, kStrokes);
    double v[5];
    int moves = 1;
    if (!held || std::sscanf(held->c_str(), "%lf %lf %lf %lf %lf %d", &v[0], &v[1], &v[2], &v[3], &v[4], &moves) < 5
        || !std::all_of(std::begin(v), std::end(v), [](double each) { return std::isfinite(each); }))
        return look;
    look.thickness = std::clamp(v[0], 0.0, 20.0);
    look.wobble = std::clamp(v[1], 0.0, 10.0);
    look.drawn = std::clamp(v[2], 0.0, 1.0);
    look.turn = v[3];
    look.rise = std::clamp(v[4], -90.0, 90.0);
    look.moves = moves != 0;
    return look;
}

void setStrokeLook(Attributes& attributes, const StrokeLook& look)
{
    char buffer[160];
    std::snprintf(buffer, sizeof(buffer), "%.6g %.6g %.6g %.6g %.6g", look.thickness, look.wobble, look.drawn, look.turn, look.rise);
    put(attributes, kStrokes, buffer + std::string(look.moves ? "" : " 0"));
}

StrokeLook strokeLookAt(const Layer& layer, double frame)
{
    const auto [before, after] = around(layer, frame, strokesKeyed);
    if (!before)
        return after ? strokeLookOf(*after) : StrokeLook();
    const StrokeLook a = strokeLookOf(*before);
    if (!after || !a.moves)
        return a;
    const StrokeLook b = strokeLookOf(*after);
    double t = (frame - before->index) / (after->index - before->index);
    if (before->tweenType == TweenType::Motion)
        t = easeProgress(t, before->acceleration, before->hasCustomEase ? before->customEase : std::vector<Point>(), before->easeMethod);
    const auto over = [t](double from, double to) { return from + (to - from) * t; };
    return {std::max(over(a.thickness, b.thickness), 0.0), std::max(over(a.wobble, b.wobble), 0.0), std::clamp(over(a.drawn, b.drawn), 0.0, 1.0),
        over(a.turn, b.turn), std::clamp(over(a.rise, b.rise), -90.0, 90.0), true};
}

void keyStrokes(CommandStack& commands, Layer& layer, int frame, const StrokeLook& look)
{
    edit(commands, layer, frame, "3D Strokes", [look](Attributes& held) { setStrokeLook(held, look); });
}

int freshDrawing(const Layer& layer, const std::vector<painted3d::SurfaceStroke>& strokes)
{
    int most = 0;
    for (const Frame* each : layer.frames)
        most = std::max(most, each ? drawingOf(*each) : 0);
    // Those rubbed out too, which an undo may bring back.
    for (const painted3d::SurfaceStroke& stroke : strokes)
        most = std::max(most, static_cast<int>(std::min<uint32_t>(stroke.drawing, INT32_MAX - 1)));
    return most + 1;
}

void keyDrawing(CommandStack& commands, Layer& layer, int frame, int drawing, const char* name)
{
    edit(commands, layer, frame, name, [drawing](Attributes& held) { setDrawing(held, drawing); });
}

StrokeMotion strokeMotionOf(const Layer& layer)
{
    StrokeMotion motion;
    const std::string* held = attribute(layer.extraAttributes, kMotion);
    int together = 0;
    if (held && std::sscanf(held->c_str(), "%d %d", &motion.boil, &together) == 2)
        motion.together = together != 0;
    motion.boil = std::clamp(motion.boil, 0, 1000);
    return motion;
}

void setStrokeMotion(Attributes& attributes, const StrokeMotion& motion)
{
    putOrDrop(attributes, kMotion,
        motion.boil == 0 && !motion.together ? std::string() : std::to_string(motion.boil) + (motion.together ? " 1" : " 0"));
}

int drawingOf(const Frame& frame)
{
    const std::string* held = attribute(frame.extraAttributes, kDrawing);
    return held ? std::max(std::atoi(held->c_str()), 0) : -1;
}

void setDrawing(Attributes& attributes, int drawing)
{
    putOrDrop(attributes, kDrawing, drawing < 0 ? std::string() : std::to_string(drawing));
}

namespace {

bool saysDrawing(const Frame& frame)
{
    return drawingOf(frame) >= 0;
}

} // namespace

uint32_t drawingAt(const Layer& layer, double frame)
{
    const Frame* before = around(layer, frame, saysDrawing).first;
    return before ? static_cast<uint32_t>(drawingOf(*before)) : 0;
}

uint32_t drawingBefore(const Layer& layer, double frame)
{
    const Frame* now = around(layer, frame, saysDrawing).first;
    return now ? drawingAt(layer, now->index - 0.5) : 0;
}

uint32_t drawingAfter(const Layer& layer, double frame)
{
    const Frame* after = around(layer, frame, saysDrawing).second;
    return after ? static_cast<uint32_t>(drawingOf(*after)) : 0;
}

painted3d::RenderSettings settingsAt(const Layer& layer, double frame)
{
    painted3d::RenderSettings settings = airOf(layer);
    const StrokeLook look = strokeLookAt(layer, frame);
    const StrokeMotion motion = strokeMotionOf(layer);
    settings.thickness = look.thickness;
    settings.wobble = look.wobble;
    settings.boil = motion.boil > 0 && look.wobble > 0.0 ? static_cast<uint32_t>(std::max(std::floor(frame / motion.boil), 0.0)) + 1 : 0;
    settings.drawn = look.drawn;
    settings.each = motion.together ? 1.0 : 0.05;
    const double turn = look.turn * kPi / 180.0;
    const double rise = look.rise * kPi / 180.0;
    settings.light = {std::sin(turn) * std::cos(rise), std::sin(rise), std::cos(turn) * std::cos(rise)};
    settings.drawing = drawingAt(layer, frame);
    return settings;
}

bool modelLined(const Layer& layer, size_t item)
{
    return recordIn(layer.extraAttributes, item, 'n') == nullptr;
}

void setModelLined(Attributes& attributes, size_t item, bool on)
{
    setRecord(attributes, item, 'n', on ? "" : "1");
}

LineStyle lineStyleOf(const Layer& layer)
{
    LineStyle style;
    const std::string* held = attribute(layer.extraAttributes, kLines);
    unsigned rgb = 0;
    double width = 0.0;
    int outlines = 0;
    int creases = 0;
    char brush[80] = {};
    if (!held || std::sscanf(held->c_str(), "#%x %lf %d %d %79s", &rgb, &width, &outlines, &creases, brush) < 4 || !std::isfinite(width))
        return style;
    style.color = {static_cast<float>(rgb >> 16 & 255) / 255.0f, static_cast<float>(rgb >> 8 & 255) / 255.0f, static_cast<float>(rgb & 255) / 255.0f};
    style.width = std::clamp(width, 0.1, 500.0);
    style.outlines = outlines != 0;
    style.creases = creases != 0;
    style.brush = brush;
    const std::string* items = attribute(layer.extraAttributes, kItems);
    for (size_t at = 0; items && at < items->size();)
    {
        unsigned item = 0;
        char kind = 0;
        if (std::sscanf(items->c_str() + at, "%u %c", &item, &kind) == 2 && kind == 'n')
            style.without.push_back(item);
        const size_t end = items->find(';', at);
        at = end == std::string::npos ? items->size() : end + 1;
    }
    std::sort(style.without.begin(), style.without.end());
    return style;
}

void setLineStyle(Attributes& attributes, const LineStyle& style)
{
    LineStyle plain;
    plain.without = style.without;
    if (style == plain)
        return putOrDrop(attributes, kLines, {});
    const auto byte = [](float v) { return static_cast<unsigned>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
    char buffer[160];
    std::snprintf(buffer, sizeof(buffer), "#%02X%02X%02X %.6g %d %d", byte(style.color.r), byte(style.color.g), byte(style.color.b), style.width,
        style.outlines, style.creases);
    put(attributes, kLines, buffer + (style.brush.empty() ? std::string() : ' ' + style.brush));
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
    const std::string start = std::to_string(item) + ' ';
    // Each as its number and what is said of it, a semicolon between.
    for (size_t at = 0; held && at < held->size();)
    {
        const size_t end = std::min(held->find(';', at), held->size());
        // Another's is passed over before it is read: there may be hundreds.
        const bool its = held->compare(at, start.size(), start) == 0;
        const std::string one = its ? held->substr(at, end - at) : std::string();
        at = end + 1;
        if (!its)
            continue;
        unsigned number = 0;
        painted3d::Placement given;
        int shown = 1;
        int loop = 1;
        int byGround = 0;
        if (std::sscanf(one.c_str(), "%u %lf %lf %lf %lf %lf %lf %lf %d %d %lf %lf %d %d %lf %lf %lf", &number, &given.at.x, &given.at.y, &given.at.z,
                &given.turn, &given.tilt, &given.lean, &given.scale, &shown, &given.clip, &given.start, &given.speed, &loop, &byGround,
                &given.stretch.x, &given.stretch.y, &given.stretch.z) < 13
            || number != item)
            continue;
        given.shown = shown != 0;
        given.loop = loop != 0;
        given.byGround = byGround != 0;
        bool sound = given.scale > 0.0 && stretchSound(given.stretch);
        for (const double v : {given.at.x, given.at.y, given.at.z, given.turn, given.tilt, given.lean, given.scale, given.start, given.speed})
            sound = sound && std::isfinite(v) && std::fabs(v) < 1e9;
        if (sound)
            placement = given;
    }
    return placement;
}

void setPlacement(Attributes& attributes, size_t item, const painted3d::Placement& placement)
{
    char buffer[500];
    const std::string stretched = stretchText(placement.stretch);
    std::snprintf(buffer, sizeof(buffer), "%u %.9g %.9g %.9g %.7g %.7g %.7g %.7g %d %d %.7g %.7g %d%s%s", static_cast<unsigned>(item),
        placement.at.x, placement.at.y, placement.at.z, placement.turn, placement.tilt, placement.lean, placement.scale,
        placement.shown ? 1 : 0, placement.clip, placement.start, placement.speed, placement.loop ? 1 : 0,
        placement.byGround ? " 1" : stretched.empty() ? "" : " 0", stretched.c_str());
    const std::string* held = attribute(attributes, kItems);
    std::string all;
    const std::string start = std::to_string(item) + " ";
    for (size_t at = 0; held && at < held->size();)
    {
        const size_t end = std::min(held->find(';', at), held->size());
        // Not what else is said of it, which has a letter there.
        if (held->compare(at, start.size(), start) != 0 || std::isalpha(static_cast<unsigned char>((*held)[std::min(at + start.size(), held->size() - 1)])))
            all += held->substr(at, end - at) + ";";
        at = end + 1;
    }
    put(attributes, kItems, all + buffer);
}

bool modelKeyOf(const Frame& frame, size_t item, ModelKey& key)
{
    const char* held = recordIn(frame.extraAttributes, item, 'm');
    ModelKey given;
    painted3d::Placement& p = given.place;
    int shown = 1;
    int moves = 1;
    if (!held || std::sscanf(held, "%lf %lf %lf %lf %lf %lf %lf %d %d %lf %lf %lf %lf", &p.at.x, &p.at.y, &p.at.z, &p.turn, &p.tilt, &p.lean, &p.scale,
                    &shown, &moves, &given.ease, &p.stretch.x, &p.stretch.y, &p.stretch.z) < 10 || !(p.scale > 0.0) || !stretchSound(p.stretch))
        return false;
    for (const double v : {p.at.x, p.at.y, p.at.z, p.turn, p.tilt, p.lean, p.scale, given.ease})
        if (!(std::fabs(v) < 1e9))
            return false;
    p.shown = shown != 0;
    given.moves = moves != 0;
    given.ease = std::clamp(given.ease, -100.0, 100.0);
    painted3d::Vec3 way;
    const char* bent = recordIn(frame.extraAttributes, item, 'w');
    if (bent && std::sscanf(bent, "%lf %lf %lf", &way.x, &way.y, &way.z) == 3 && waySound(way))
        given.way = way;
    key = given;
    return true;
}

bool modelKeyed(const Layer& layer, size_t item)
{
    ModelKey key;
    return std::any_of(layer.frames.begin(), layer.frames.end(), [&](const Frame* each) { return each && modelKeyOf(*each, item, key); });
}

const Frame* modelKeyBefore(const Layer& layer, size_t item, double frame)
{
    const Frame* last = nullptr;
    ModelKey key;
    for (const Frame* each : layer.frames)
        if (each && each->index <= frame && (!last || each->index > last->index) && modelKeyOf(*each, item, key))
            last = each;
    return last;
}

bool clipSwitched(const Frame& frame, size_t item)
{
    painted3d::Placement playing;
    return clipOf(frame, item, playing);
}

const Frame* clipSwitchBefore(const Layer& layer, size_t item, double frame)
{
    const Frame* since = nullptr;
    for (const Frame* each : layer.frames)
        if (each && each->index <= frame && (!since || each->index > since->index) && clipSwitched(*each, item))
            since = each;
    return since;
}

bool facesItsWay(const Layer& layer, size_t item)
{
    return recordIn(layer.extraAttributes, item, 'f') != nullptr;
}

int groundOf(const Layer& layer, size_t item)
{
    const char* held = recordIn(layer.extraAttributes, item, 'g');
    return held ? std::atoi(held) : -1;
}

void setGround(Attributes& attributes, size_t item, int ground)
{
    setRecord(attributes, item, 'g', ground >= 0 ? std::to_string(ground) : "");
}

bool canBeGround(const painted3d::Model& model, size_t ground)
{
    return ground < model.items.size() && painted3d::present(model.items[ground]) && !model.items[ground].rig;
}

void setFacesItsWay(Attributes& attributes, size_t item, bool on)
{
    setRecord(attributes, item, 'f', on ? "1" : "");
}

bool modelLocked(const Layer& layer, size_t item)
{
    return recordIn(layer.extraAttributes, item, 'l') != nullptr;
}

void setModelLocked(Attributes& attributes, size_t item, bool on)
{
    setRecord(attributes, item, 'l', on ? "1" : "");
}

double headingAt(const Layer& layer, size_t item, double frame)
{
    if (!facesItsWay(layer, item))
        return 0.0;
    const Keys keys = keysOf(layer, item);
    if (keys.empty())
        return 0.0;
    const auto way = [&](size_t k, double at, double& heading) {
        if (k + 1 >= keys.size() || !keys[k].second.moves)
            return false;
        // Closely round the moment, and more widely where it hardly moves.
        for (double by = 0.25; by < 1e6; by *= 4.0)
        {
            const double from = std::clamp(at - by, static_cast<double>(keys[k].first), static_cast<double>(keys[k + 1].first));
            const double to = std::clamp(at + by, static_cast<double>(keys[k].first), static_cast<double>(keys[k + 1].first));
            const painted3d::Vec3 went = along(keys, k, to).at - along(keys, k, from).at;
            if (std::hypot(went.x, went.z) > 1e-6)
            {
                heading = std::atan2(went.x, went.z) * 180.0 / 3.14159265358979323846;
                return true;
            }
            if (from == keys[k].first && to == keys[k + 1].first)
                return false;
        }
        return false;
    };
    // Where it stands it faces as it came, or before that as it will go.
    const size_t now = keyAt(keys, frame);
    double heading = 0.0;
    for (size_t k = now + 1; k-- > 0;)
        if (way(k, std::min(frame, static_cast<double>(k + 1 < keys.size() ? keys[k + 1].first : keys[k].first)), heading))
            return heading;
    for (size_t k = now + 1; k < keys.size(); ++k)
        if (way(k, keys[k].first, heading))
            return heading;
    return 0.0;
}

painted3d::Placement placementAt(const Layer& layer, const painted3d::Model& model, size_t item, double frame)
{
    painted3d::Placement playing = placementOf(layer, model, item);
    if (const Frame* since = clipSwitchBefore(layer, item, frame))
        clipOf(*since, item, playing);
    const Keys keys = keysOf(layer, item);
    if (keys.empty())
        return playing;
    const size_t k = keyAt(keys, frame);
    const bool moves = k + 1 < keys.size() && keys[k].second.moves && frame > keys[k].first;
    return standing(moves ? along(keys, k, frame) : keys[k].second.place, playing);
}

namespace {

/// How a model's path goes through a frame that is no key yet.
std::optional<painted3d::Vec3> modelWayAt(const Layer& layer, size_t item, int frame)
{
    const Keys keys = keysOf(layer, item);
    if (keys.empty())
        return std::nullopt;
    const size_t k = keyAt(keys, frame);
    const bool shaped = k + 1 < keys.size() && keys[k].first < frame && keys[k].second.moves && (keys[k].second.way || keys[k + 1].second.way);
    return wayAt(shaped, frame, [&](double at) { return along(keys, k, at).at; });
}

/// The way back from where \a m takes things, or false when it flattens them.
bool undone(const painted3d::Matrix& m, painted3d::Matrix& out)
{
    const painted3d::Vec3 a{m.m[0], m.m[1], m.m[2]};
    const painted3d::Vec3 b{m.m[4], m.m[5], m.m[6]};
    const painted3d::Vec3 c{m.m[8], m.m[9], m.m[10]};
    const double whole = painted3d::dot(a, painted3d::cross(b, c));
    if (!(std::fabs(whole) > 1e-30))
        return false;
    const painted3d::Vec3 rows[3] = {painted3d::cross(b, c) * (1.0 / whole), painted3d::cross(c, a) * (1.0 / whole),
        painted3d::cross(a, b) * (1.0 / whole)};
    const painted3d::Vec3 at{m.m[12], m.m[13], m.m[14]};
    for (int r = 0; r < 3; ++r)
    {
        out.m[r] = rows[r].x;
        out.m[4 + r] = rows[r].y;
        out.m[8 + r] = rows[r].z;
        out.m[12 + r] = -painted3d::dot(rows[r], at);
    }
    return true;
}

} // namespace

painted3d::Placement standingAt(const Layer& layer, const painted3d::Model& model, size_t item, double frame, painted3d::Placement place)
{
    place.turn += headingAt(layer, item, frame);
    const int ground = groundOf(layer, item);
    if (ground < 0 || static_cast<size_t>(ground) == item || !canBeGround(model, static_cast<size_t>(ground)))
        return place;
    // The ground as it is on that frame, looked for where it stands now: the
    // model may be posed for another.
    painted3d::Placement under = placementAt(layer, model, static_cast<size_t>(ground), frame);
    under.turn += headingAt(layer, static_cast<size_t>(ground), frame);
    painted3d::Matrix now;
    painted3d::Matrix back;
    if (!model.standing(static_cast<size_t>(ground), now) || !undone(painted3d::placed(under), back))
        return place;
    const painted3d::Matrix to = now * back;
    const painted3d::Vec3 foot = painted3d::placed(place).map(footOf(model, item));
    const painted3d::Bounds box = model.bounds(model.items[static_cast<size_t>(ground)]);
    // From higher than any of it, whichever way it is turned.
    const double above = painted3d::length(box.high - box.low) * 2.0 * std::max({under.scale * under.stretch.x, under.scale * under.stretch.y,
        under.scale * under.stretch.z, 1.0}) + std::fabs(foot.y - under.at.y) + painted3d::length(under.at) + 1.0;
    const painted3d::Vec3 from{foot.x, foot.y + above, foot.z};
    const painted3d::Vec3 start = to.map(from);
    const painted3d::Vec3 down = to.map(from + painted3d::Vec3{0.0, -1.0, 0.0}) - start;
    double nearest = 1e12;
    const painted3d::Item& one = model.items[static_cast<size_t>(ground)];
    for (uint32_t part = one.firstPart; part < one.firstPart + one.partCount; ++part)
    {
        const painted3d::Hit hit = model.raycast(start, down, 0.0, nearest, static_cast<int>(part), true);
        if (hit.found)
            nearest = hit.distance;
    }
    if (nearest < 1e12)
        place.at.y += above - nearest;
    return place;
}

void place(CommandStack& commands, Layer& layer, const painted3d::Model& model, size_t item, int frame, const painted3d::Placement& to,
    const char* name)
{
    const painted3d::Placement now = placementAt(layer, model, item, frame);
    commands.beginMacro(name);
    const bool keyframed = modelKeyed(layer, item);
    if (!standAlike(now, to) && keyframed)
    {
        ModelKey key;
        const Frame* before = modelKeyBefore(layer, item, frame);
        if (before)
            modelKeyOf(*before, item, key);
        if (!before || before->index != frame)
        {
            key.ease = 0.0;
            key.way = modelWayAt(layer, item, frame);
        }
        key.place = to;
        edit(commands, layer, frame, name, [item, key](Attributes& held) { setKey(held, item, key); }, before && key.moves);
    }
    const Frame* since = clipSwitchBefore(layer, item, frame);
    const bool plays = !playAlike(now, to);
    if (plays && since)
        edit(commands, layer, since->index, name, [item, to, at = since->index](Attributes& held) { setClip(held, item, to, at); });
    // What the layer itself says of it.
    painted3d::Placement whole = placementOf(layer, model, item);
    if (!keyframed)
        whole = standing(to, whole);
    if (plays && !since)
    {
        // There is nothing before it to go over from.
        whole = standing(whole, to);
        whole.blend = 0.0;
        whole.inStep = false;
    }
    if (whole != placementOf(layer, model, item))
        setLayer(commands, layer, item, whole, name);
    commands.endMacro();
}

void place(CommandStack& commands, Layer& layer, const painted3d::Model& model, int frame, const Placements& to, const char* name)
{
    commands.beginMacro(name);
    for (const auto& [item, placement] : to)
        place(commands, layer, model, item, frame, placement, name);
    commands.endMacro();
}

void keyModel(CommandStack& commands, Layer& layer, const painted3d::Model& model, size_t item, int frame)
{
    ModelKey key;
    if (const Frame* before = modelKeyBefore(layer, item, frame))
    {
        modelKeyOf(*before, item, key);
        if (before->index == frame)
            return;
        key.ease = 0.0;
        key.way = modelWayAt(layer, item, frame);
    }
    key.place = placementAt(layer, model, item, frame);
    commands.beginMacro("Key 3D Model");
    if (!modelKeyed(layer, item) && item < model.items.size() && model.items[item].rig)
    {
        // From now on it steps as far as it goes, whatever it plays when.
        painted3d::Placement whole = placementOf(layer, model, item);
        whole.byGround = true;
        setLayer(commands, layer, item, whole, "Key 3D Model");
        for (const Frame* each : layer.frames)
        {
            painted3d::Placement playing;
            if (!each || !clipOf(*each, item, playing))
                continue;
            playing.byGround = true;
            edit(commands, layer, each->index, "Key 3D Model",
                [item, playing, at = each->index](Attributes& held) { setClip(held, item, playing, at); });
        }
    }
    const bool moving = modelKeyBefore(layer, item, frame) && key.moves;
    edit(commands, layer, frame, "Key 3D Model", [item, key](Attributes& held) { setKey(held, item, key); }, moving);
    commands.endMacro();
}

void unkeyModel(CommandStack& commands, Layer& layer, const painted3d::Model& model, size_t item, int frame)
{
    const Frame* at = keyframeOn(layer, frame);
    ModelKey key;
    if (!at || !modelKeyOf(*at, item, key))
        return;
    commands.beginMacro("Remove 3D Model Key");
    edit(commands, layer, frame, "Remove 3D Model Key", [item](Attributes& held) { setRecord(held, item, 'm', {}); setRecord(held, item, 'w', {}); });
    if (!modelKeyed(layer, item))
        setLayer(commands, layer, item, standing(key.place, placementOf(layer, model, item)), "Remove 3D Model Key");
    tidy(commands, layer, {frame}, "Remove 3D Model Key");
    commands.endMacro();
}

void unkeyModelWholly(CommandStack& commands, Layer& layer, const painted3d::Model& model, size_t item, int frame)
{
    painted3d::Placement here = placementAt(layer, model, item, frame);
    here.turn += headingAt(layer, item, frame);
    std::vector<int> frames;
    ModelKey key;
    for (const Frame* each : layer.frames)
        if (each && modelKeyOf(*each, item, key))
            frames.push_back(each->index);
    if (frames.empty())
        return;
    commands.beginMacro("Remove 3D Model Keys");
    for (const int each : frames)
        edit(commands, layer, each, "Remove 3D Model Keys", [item](Attributes& held) { setRecord(held, item, 'm', {}); setRecord(held, item, 'w', {}); });
    // With no way to face, it keeps the turn it had from that.
    if (facesItsWay(layer, item))
    {
        Attributes after = layer.extraAttributes;
        setFacesItsWay(after, item, false);
        commands.push(std::make_unique<SetPropertyCommand<Attributes>>(layer.extraAttributes, layer.extraAttributes, after, "Remove 3D Model Keys"));
    }
    setLayer(commands, layer, item, standing(here, placementOf(layer, model, item)), "Remove 3D Model Keys");
    tidy(commands, layer, frames, "Remove 3D Model Keys");
    commands.endMacro();
}

void setModelWay(CommandStack& commands, Layer& layer, size_t item, int frame, bool moves, double ease)
{
    const Frame* at = keyframeOn(layer, frame);
    ModelKey key;
    if (!at || !modelKeyOf(*at, item, key))
        return;
    key.moves = moves;
    key.ease = ease;
    edit(commands, layer, frame, "Move 3D Model", [item, key](Attributes& held) { setKey(held, item, key); });
}

void switchClip(CommandStack& commands, Layer& layer, const painted3d::Model& model, size_t item, int frame, bool on)
{
    const Frame* at = keyframeOn(layer, frame);
    if ((at && clipSwitched(*at, item)) == on)
        return;
    painted3d::Placement playing = placementAt(layer, model, item, frame);
    playing.start = frame;
    playing.blend = kBlend;
    playing.inStep = true;
    commands.beginMacro("3D Animation");
    edit(commands, layer, frame, "3D Animation", [item, frame, playing, on](Attributes& held) {
        if (on)
            setClip(held, item, playing, frame);
        else
            setRecord(held, item, 'c', {});
    });
    if (!on)
        tidy(commands, layer, {frame}, "3D Animation");
    commands.endMacro();
}

namespace {

/// What a model plays one after another, the layer's own first, each with
/// the frame it begins to on.
struct Play
{
    painted3d::Placement place;
    int since = 0;
};
using Plays = std::vector<Play>;
Plays playsOf(const Layer& layer, const painted3d::Model& model, size_t item, double frame)
{
    Plays plays{{placementOf(layer, model, item), 0}};
    std::vector<const Frame*> switches;
    for (const Frame* each : layer.frames)
        if (each && each->index <= frame && clipSwitched(*each, item))
            switches.push_back(each);
    std::sort(switches.begin(), switches.end(), [](const Frame* a, const Frame* b) { return a->index < b->index; });
    for (const Frame* each : switches)
    {
        plays.push_back({plays[0].place, each->index});
        clipOf(*each, item, plays.back().place);
    }
    return plays;
}

/// How a model goes over the ground, by its keyframes.
struct Travel
{
    Keys keys;
    bool faces = false;
    double unit = 1.0;
    bool moves = false;

    Travel(const Layer& layer, const painted3d::Model& model, size_t item)
        : keys(keysOf(layer, item)), faces(facesItsWay(layer, item)), unit(model.items[item].unit)
    {
        for (size_t k = 0; k + 1 < keys.size() && !moves; ++k)
        {
            const painted3d::Vec3 gone = keys[k + 1].second.place.at - keys[k].second.place.at;
            moves = keys[k].second.moves && (gone.x != 0.0 || gone.z != 0.0);
        }
    }
    /// How many rounds of a clip that goes \a ground in one take it from a
    /// frame to one soon after, with no keyframe between.
    double rounds(const painted3d::Vec3& ground, double from, double to) const
    {
        const size_t k = keyAt(keys, from);
        if (k + 1 >= keys.size() || !keys[k].second.moves || to <= keys[k].first)
            return 0.0;
        const painted3d::Placement a = along(keys, k, std::max(from, static_cast<double>(keys[k].first)));
        const painted3d::Placement b = along(keys, k, to);
        const painted3d::Vec3 gone = b.at - a.at;
        const double far = std::hypot(gone.x, gone.z);
        const double each = std::hypot(ground.x * (a.stretch.x + b.stretch.x), ground.z * (a.stretch.z + b.stretch.z)) * unit
            * (a.scale + b.scale) * 0.25;
        if (!(far > 0.0) || !(each > 0.0))
            return 0.0;
        // Going the other way from where the feet take it, it walks backward.
        const double turned = (a.turn + b.turn) * 0.5 * 3.14159265358979323846 / 180.0;
        const double wanted = std::atan2(ground.x, ground.z) + turned;
        const double headed = faces ? 0.0 : std::atan2(gone.x, gone.z);
        return std::cos(wanted - headed) < -0.5 ? -far / each : far / each;
    }
};

/// What goes with a model's plays: what moves it, where it goes, and how
/// many frames there are in a second.
struct Going
{
    const painted3d::Rig& rig;
    const Travel& travel;
    double frameRate;

    double lengthOf(const painted3d::Placement& place) const
    {
        return place.clip >= 0 && place.clip < static_cast<int>(rig.clips.size()) ? rig.clips[static_cast<size_t>(place.clip)].length : 0.0;
    }
    /// How far one round of it goes, or nothing when it goes by the clock.
    painted3d::Vec3 groundOf(const painted3d::Placement& place) const
    {
        return travel.moves && place.byGround && place.loop && lengthOf(place) > 0.0 ? rig.ground(place.clip) : painted3d::Vec3{};
    }
};

/// How the steps of a play go with those of the one before, if they can.
std::optional<painted3d::Rig::Steps> stepsInto(const painted3d::Rig& rig, const Plays& plays, size_t k)
{
    if (k == 0 || k >= plays.size())
        return std::nullopt;
    const painted3d::Placement& a = plays[k - 1].place;
    const painted3d::Placement& b = plays[k].place;
    if (a.clip < 0 || b.clip < 0 || !a.loop || !b.loop || !(a.speed * b.speed > 0.0))
        return std::nullopt;
    // A walk and a run are far alike by this, and either and a stand hardly.
    const auto steps = rig.steps(a.clip, b.clip);
    return steps && steps->likeness >= 0.6 ? steps : std::nullopt;
}

/// How far into its clip a play is: in seconds, and in rounds of it, whole
/// ones and all, when it keeps step or is kept step with.
struct Moment
{
    double time = 0.0;
    double rounds = 0.0;
};
Moment roundsIn(const Going& going, const painted3d::Placement& place, double rounds)
{
    return {(rounds - std::floor(rounds)) * going.lengthOf(place), rounds};
}

/// The sum over the frames from one to another of what \a of says of each
/// small part of them. The parts are the same whichever the last is, but for
/// that one, so that nothing jitters, and keyframes lie between them.
template <typename Of>
double summed(double from, double to, const Of& of)
{
    double sum = 0.0;
    for (double at = from; at < to;)
    {
        const double next = std::min(std::floor(at * 2.0 + 1.0 + 1e-9) * 0.5, to);
        sum += of(at, next);
        at = next;
    }
    return sum;
}

/// A play, on a frame before the next begins, or the last on any.
Moment momentAt(const Going& going, const Plays& plays, size_t k, double frame)
{
    const painted3d::Placement& now = plays[k].place;
    const double rate = going.frameRate > 0.0 ? going.frameRate : 24.0;
    const double length = going.lengthOf(now);
    const painted3d::Vec3 ground = going.groundOf(now);
    const bool grounded = ground.x != 0.0 || ground.z != 0.0;
    const auto steps = now.inStep ? stepsInto(going.rig, plays, k) : std::nullopt;
    if (!steps)
    {
        if (grounded)
            // Not from before there is a way to go, however early it starts.
            return roundsIn(going, now, summed(std::max(now.start, static_cast<double>(going.travel.keys[0].first)), frame,
                [&](double a, double b) { return going.travel.rounds(ground, a, b) * now.speed; }));
        return {momentOf(going.rig, now, frame, going.frameRate),
            length > 0.0 ? std::max(frame - now.start, 0.0) / rate * now.speed / length : 0.0};
    }
    // From the step the one before was at, at first at its pace and at its
    // own by the end: the pace goes over just as the poses do, and how far
    // that has come is what lies under that curve.
    const painted3d::Placement& was = plays[k - 1].place;
    const double since = plays[k].since;
    const double from = momentAt(going, plays, k - 1, since).rounds * steps->ofFirst + steps->on;
    const auto ownBy = [&](double gone) {
        if (!(now.blend > 0.0))
            return gone;
        const double t = std::min(gone / now.blend, 1.0);
        return now.blend * (t * t * t - 0.5 * t * t * t * t) + std::max(gone - now.blend, 0.0);
    };
    const painted3d::Vec3 groundBefore = going.groundOf(was);
    const bool groundedBefore = groundBefore.x != 0.0 || groundBefore.z != 0.0;
    const double before = was.speed / going.lengthOf(was) / rate;
    const double after = now.speed / length / rate;
    double gone = 0.0;
    if (!grounded && !groundedBefore)
    {
        const double own = ownBy(std::max(frame - since, 0.0));
        gone = (std::max(frame - since, 0.0) - own) * before * steps->ofFirst + own * after * steps->ofSecond;
    }
    else
    {
        gone = summed(since, frame, [&](double a, double b) {
            const double own = (ownBy(b - since) - ownBy(a - since)) / (b - a);
            const double one = own < 1.0 ? groundedBefore ? going.travel.rounds(groundBefore, a, b) * was.speed : before * (b - a) : 0.0;
            const double two = grounded ? going.travel.rounds(ground, a, b) * now.speed : after * (b - a);
            return (1.0 - own) * one * steps->ofFirst + own * two * steps->ofSecond;
        });
    }
    return roundsIn(going, now, (from + gone) / steps->ofSecond);
}

/// The play before one, that is still going over into it: by itself, or in
/// step with that.
Moment momentBefore(const Going& going, const Plays& plays, size_t k, const Moment& next, double frame)
{
    const auto steps = plays[k].place.inStep ? stepsInto(going.rig, plays, k) : std::nullopt;
    if (!steps)
        return momentAt(going, plays, k - 1, frame);
    return roundsIn(going, plays[k - 1].place, (next.rounds * steps->ofSecond - steps->on) / steps->ofFirst);
}

} // namespace

bool canGoByGround(const Layer& layer, const painted3d::Model& model, size_t item, double frame)
{
    if (item >= model.items.size() || !model.items[item].rig || !Travel(layer, model, item).moves)
        return false;
    const painted3d::Placement now = playsOf(layer, model, item, frame).back().place;
    const painted3d::Vec3 ground = now.loop ? model.items[item].rig->ground(now.clip) : painted3d::Vec3{};
    return ground.x != 0.0 || ground.z != 0.0;
}

bool canKeepStep(const Layer& layer, const painted3d::Model& model, size_t item, double frame)
{
    if (item >= model.items.size() || !model.items[item].rig)
        return false;
    const Plays plays = playsOf(layer, model, item, frame);
    return stepsInto(*model.items[item].rig, plays, plays.size() - 1).has_value();
}

painted3d::Pose poseAt(const Layer& layer, const painted3d::Model& model, double frame, double frameRate, const HeldModel* held)
{
    painted3d::Pose pose;
    for (size_t i = 0; i < model.items.size(); ++i)
    {
        const bool inHand = held && held->layer == &layer && held->item == i;
        painted3d::ItemPose now{standingAt(layer, model, i, frame, inHand ? held->place : placementAt(layer, model, i, frame)), 0.0};
        if (const painted3d::Rig* rig = model.items[i].rig.get())
        {
            Plays plays = playsOf(layer, model, i, frame);
            plays.back().place = now.place;
            const Travel travel(layer, model, i);
            const Going going{*rig, travel, frameRate};
            // Back over what it played before, for as long as that is still
            // going over into the next.
            size_t k = plays.size() - 1;
            Moment moment = momentAt(going, plays, k, frame);
            now.time = moment.time;
            now.share = mixed(plays[k].place.blend, frame - plays[k].since);
            // One that goes round would jump back each time if it went along.
            now.onSpot = plays[k].place.loop;
            for (double share = now.share; k > 0 && share < 1.0; --k)
            {
                moment = momentBefore(going, plays, k, moment, frame);
                share = k > 1 ? mixed(plays[k - 1].place.blend, frame - plays[k - 1].since) : 1.0;
                now.before.insert(now.before.begin(), {plays[k - 1].place.clip, moment.time, share, plays[k - 1].place.loop});
            }
        }
        pose.push_back(now);
    }
    return pose;
}

// Pins ---------------------------------------------------------------------

namespace {

/// How a place in a scene is seen on the stage.
struct Sight
{
    Point at;
    /// Pixels to a unit there, and how level things are turned, in degrees.
    double scale = 0.0;
    double angle = 0.0;
    double shows = 0.0;
    double depth = 0.0;
    painted3d::Vec3 place;
    painted3d::Camera camera;
    /// The objects it is on, so many from the first.
    uint32_t on = 0;
    uint32_t onCount = 0;
};

/// The turn on the stage of what is level in the scene.
double levelAngle(const painted3d::Camera& camera)
{
    painted3d::Camera upright = camera;
    upright.roll = 0.0;
    const painted3d::CameraAxes axes = painted3d::cameraAxes(camera);
    const painted3d::Vec3 level = painted3d::cameraAxes(upright).right;
    return std::atan2(painted3d::dot(level, axes.down), painted3d::dot(level, axes.right)) * 180.0 / kPi;
}

/// Whether something stands up more than it spreads out.
bool compact(const painted3d::Bounds& box)
{
    return box.high.y - box.low.y > 0.4 * std::max(box.high.x - box.low.x, box.high.z - box.low.z);
}

/// Where a pin is and how it is seen; the scene's model is left posed as on
/// that frame. False when there is no such place or scene.
bool sightOf(const Document& document, const Layer& layer, const Pin& pin, double frame, Sight& sight)
{
    const ScenePtr scene = find(document, layer);
    if (!scene)
        return false;
    painted3d::Model& model = *scene->model;
    const painted3d::Pose pose = poseAt(layer, model, frame, document.frameRate, &scene->held);
    model.pose(pose);
    painted3d::Vec3 at = pin.at;
    bool there = true;
    if (pin.onModel)
    {
        if (pin.triangle >= model.triangles.size())
            return false;
        const painted3d::Triangle& t = model.triangles[pin.triangle];
        const painted3d::Vec3& a = model.positions[t.a];
        at = a + (model.positions[t.b] - a) * pin.u + (model.positions[t.c] - a) * pin.v;
        const painted3d::Item& item = model.items[model.itemOf(t.part)];
        there = pose[model.itemOf(t.part)].place.shown;
        // A body or a tree is one thing, and a village many.
        const bool one = item.rig || compact(model.bounds(item));
        sight.on = one ? item.firstPart : t.part;
        sight.onCount = one ? item.partCount : 1;
    }
    const painted3d::Camera camera = shotAt(cameraLayer(layer), frame).camera(std::max(1, document.width), std::max(1, document.height));
    const painted3d::CameraAxes axes = painted3d::cameraAxes(camera);
    const painted3d::Vec3 away = at - camera.eye;
    const double depth = painted3d::dot(away, axes.forward);
    sight.angle = levelAngle(camera);
    if (depth <= camera.nearest)
        return true;
    sight.scale = focalOf(camera) / depth;
    sight.at = {camera.width * 0.5 + painted3d::dot(away, axes.right) * sight.scale,
        camera.height * 0.5 + painted3d::dot(away, axes.down) * sight.scale};
    sight.shows = there ? 1.0 : 0.0;
    sight.depth = depth;
    sight.place = at;
    sight.camera = camera;
    if (!there || !pin.hides || pin.cut)
        return true;
    // Looked for at a few spots beside and above the place, so that it goes
    // and comes over some frames. None below, which would be in the ground.
    static const double spots[][2] = {{0, 0.15}, {-0.5, 0.15}, {0.5, 0.15}, {-1, 0.15}, {1, 0.15}, {0, 0.55}, {-0.7, 0.7}, {0.7, 0.7}, {0, 1}};
    const double around = 0.012 * camera.height / sight.scale;
    int open = 0;
    for (const auto& spot : spots)
    {
        const painted3d::Vec3 to = at + axes.right * (spot[0] * around) - axes.down * (spot[1] * around) - camera.eye;
        const double far = painted3d::length(to);
        // The surface it lies on is not in its own way.
        if (!model.raycast(camera.eye, to * (1.0 / far), 0.0, far * 0.985 - around, -1, true).found)
            ++open;
    }
    sight.shows = static_cast<double>(open) / static_cast<double>(std::size(spots));
    return true;
}

} // namespace

bool pinOf(const Layer& layer, Pin& pin)
{
    const std::string* name = attribute(layer.extraAttributes, kPin);
    const std::string* held = attribute(layer.extraAttributes, kPinAt);
    if (!name || name->empty() || !held || isScene(layer))
        return false;
    Pin read;
    read.layer = *name;
    char kind = 0;
    int grows = 1;
    int hides = 1;
    double a = 0.0;
    double b = 0.0;
    double c = 0.0;
    if (std::sscanf(held->c_str(), "%c %lf %lf %lf %lf %lf %lf %lf %d %d", &kind, &a, &b, &c, &read.from.x, &read.from.y, &read.size,
            &read.angle, &grows, &hides) != 10)
        return false;
    for (const double value : {a, b, c, read.from.x, read.from.y, read.size, read.angle})
        if (!std::isfinite(value))
            return false;
    read.onModel = kind == 'm';
    if ((kind != 'm' && kind != 'p') || read.size <= 0.0 || (read.onModel && (a < 0.0 || a > 4294967295.0)))
        return false;
    if (read.onModel)
    {
        read.triangle = static_cast<uint32_t>(a);
        read.u = b;
        read.v = c;
    }
    else
    {
        read.at = {a, b, c};
    }
    read.grows = grows != 0;
    read.hides = hides != 0;
    read.cut = hides == 2;
    pin = read;
    return true;
}

void setPin(Attributes& attributes, const Pin* pin)
{
    if (!pin)
    {
        std::erase_if(attributes, [](const auto& entry) { return entry.first == kPin || entry.first == kPinAt; });
        return;
    }
    char place[120];
    if (pin->onModel)
        std::snprintf(place, sizeof(place), "m %u %.7g %.7g", pin->triangle, pin->u, pin->v);
    else
        std::snprintf(place, sizeof(place), "p %.9g %.9g %.9g", pin->at.x, pin->at.y, pin->at.z);
    char rest[160];
    std::snprintf(rest, sizeof(rest), " %.9g %.9g %.9g %.7g %d %d", pin->from.x, pin->from.y, pin->size, pin->angle, pin->grows ? 1 : 0,
        pin->cut ? 2 : pin->hides ? 1 : 0);
    put(attributes, kPin, pin->layer);
    put(attributes, kPinAt, std::string(place) + rest);
}

const Layer* pinnedIn(const Layer& layer)
{
    Pin pin;
    const auto* timeline = pinOf(layer, pin) ? dynamic_cast<const Timeline*>(layer.parent) : nullptr;
    for (const Layer* each : timeline ? timeline->layers : std::vector<Layer*>())
        if (each && each != &layer && each->name == pin.layer && isScene(*each))
            return each;
    return nullptr;
}

std::vector<const Layer*> pinnable(const Layer& layer)
{
    std::vector<const Layer*> above;
    std::vector<const Layer*> below;
    if (isScene(layer) || layer.layerType == Layer::Type::Folder)
        return below;
    bool passed = false;
    const auto* timeline = dynamic_cast<const Timeline*>(layer.parent);
    for (const Layer* each : timeline ? timeline->layers : std::vector<Layer*>())
    {
        passed = passed || each == &layer;
        if (each && isScene(*each))
            (passed ? below : above).push_back(each);
    }
    below.insert(below.end(), above.rbegin(), above.rend());
    return below;
}

bool cutsPinned(const Layer& layer)
{
    Pin pin;
    return pinOf(layer, pin) && pin.cut && pinnedIn(layer);
}

bool beforePlace(const Document& document, const Layer& layer, double frame, painted3d::RenderSettings& settings)
{
    Pin pin;
    const Layer* in = pinOf(layer, pin) ? pinnedIn(layer) : nullptr;
    const ScenePtr scene = in ? find(document, *in) : nullptr;
    Sight sight;
    if (!scene || !sightOf(document, *in, pin, frame, sight) || sight.depth <= 0.0)
        return false;
    using Object = painted3d::RenderSettings::Object;
    const painted3d::Model& model = *scene->model;
    const painted3d::Vec3 ahead = painted3d::cameraAxes(sight.camera).forward;
    const painted3d::Vec3& eye = sight.camera.eye;
    settings.nearer = sight.depth;
    settings.objects.assign(model.parts.size(), Object::Nearer);
    for (uint32_t p = 0; p < model.parts.size(); ++p)
    {
        if (p - sight.on < sight.onCount)
        {
            settings.objects[p] = Object::None;
            continue;
        }
        const painted3d::Bounds& box = model.parts[p].bounds;
        const painted3d::Vec3 middle = painted3d::mix(box.low, box.high, 0.5);
        if (sight.place.x > box.low.x && sight.place.x < box.high.x && sight.place.z > box.low.z && sight.place.z < box.high.z)
        {
            // On the ground or in a room, which are before the place and
            // behind it, or under the boughs of a tree, which is one of the
            // two: by what is met on the way to the place and beyond.
            int near = 0;
            int far = 0;
            const double tall = box.high.y - box.low.y;
            for (const double up : {0.02, 0.2, 0.45})
            {
                const painted3d::Vec3 to = sight.place + painted3d::Vec3{0.0, up * tall, 0.0} - eye;
                const double off = painted3d::length(to);
                const painted3d::Vec3 way = to * (1.0 / off);
                near += model.raycast(eye, way, sight.camera.nearest, off * 0.999, static_cast<int>(p), true).found;
                far += model.raycast(eye, way, off * 1.001, 1e6, static_cast<int>(p), true).found;
            }
            if ((near > 0) != (far > 0))
                settings.objects[p] = near > 0 ? Object::Whole : Object::None;
            else if (near == 0 && compact(box))
                settings.objects[p] = painted3d::dot(middle - eye, ahead) < sight.depth ? Object::Whole : Object::None;
            continue;
        }
        // Parted from the place by a side of its box, it is before the place
        // when it is on the camera's side of that.
        bool before = false;
        bool behind = false;
        const auto side = [&](double at, double from, double low, double high) {
            if (at < low)
                (from < low ? behind : before) = true;
            else if (at > high)
                (from > high ? behind : before) = true;
        };
        side(sight.place.x, eye.x, box.low.x, box.high.x);
        side(sight.place.z, eye.z, box.low.z, box.high.z);
        if (before == behind)
            before = painted3d::dot(middle - eye, ahead) < sight.depth;
        settings.objects[p] = before ? Object::Whole : Object::None;
    }
    return true;
}

Pinned pinnedAt(const Document& document, const Layer& layer, double frame)
{
    Pinned out;
    Pin pin;
    const Layer* in = pinOf(layer, pin) ? pinnedIn(layer) : nullptr;
    Sight sight;
    if (!in || !sightOf(document, *in, pin, frame, sight))
        return out;
    out.shows = sight.shows;
    if (sight.scale <= 0.0)
        return out;
    const double scale = pin.grows ? sight.scale / pin.size : pin.size;
    const double turn = (sight.angle - pin.angle) * kPi / 180.0;
    const double c = scale * std::cos(turn);
    const double s = scale * std::sin(turn);
    out.transform = Transform(c, s, -s, c, sight.at.x - pin.from.x * c + pin.from.y * s, sight.at.y - pin.from.x * s - pin.from.y * c);
    return out;
}

bool pinTo(const Document& document, const Layer& layer, double frame, const Point& at, const Transform& now, Pin& pin)
{
    const ScenePtr scene = find(document, layer);
    const double area = now.m11 * now.m22 - now.m12 * now.m21;
    if (!scene || !(std::fabs(area) > 1e-12))
        return false;
    painted3d::Model& model = *scene->model;
    model.pose(poseAt(layer, model, frame, document.frameRate, &scene->held));
    const Shot shot = shotAt(cameraLayer(layer), frame);
    const painted3d::Camera camera = shot.camera(std::max(1, document.width), std::max(1, document.height));
    const painted3d::CameraAxes axes = painted3d::cameraAxes(camera);
    const painted3d::Vec3 ray = axes.forward * focalOf(camera) + axes.right * (at.x - camera.width * 0.5) + axes.down * (at.y - camera.height * 0.5);
    const painted3d::Vec3 way = ray * (1.0 / painted3d::length(ray));
    const painted3d::Hit hit = model.raycast(camera.eye, way, camera.nearest, 1e6, -1, true);
    pin.layer = layer.name;
    pin.onModel = hit.found;
    pin.triangle = hit.triangle;
    pin.u = hit.u;
    pin.v = hit.v;
    const double distance = hit.found ? hit.distance : shot.distance / painted3d::dot(way, axes.forward);
    pin.at = camera.eye + way * distance;
    const double scale = std::sqrt(std::fabs(area));
    pin.size = pin.grows ? focalOf(camera) / (distance * painted3d::dot(way, axes.forward)) / scale : scale;
    pin.angle = levelAngle(camera) - std::atan2(now.m12, now.m11) * 180.0 / kPi;
    const double x = at.x - now.tx;
    const double y = at.y - now.ty;
    pin.from = {(x * now.m22 - y * now.m21) / area, (y * now.m11 - x * now.m12) / area};
    return true;
}

void setGrows(const Document& document, const Layer& layer, double frame, bool grows, Pin& pin)
{
    const Layer* in = pinnedIn(layer);
    Sight sight;
    if (grows == pin.grows || !in)
        return;
    // Behind the camera it has no size to keep.
    const bool seen = sightOf(document, *in, pin, frame, sight) && sight.scale > 0.0;
    pin.grows = grows;
    pin.size = seen ? sight.scale / pin.size : 1.0;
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

std::string whyNot(const Document& document, const std::string& name)
{
    std::string error = "The 3D scene of this layer is not in the document.";
    for (const auto& file : document.extraFiles)
    {
        painted3d::Model model;
        if (file.first == "bin/" + name + kModelEnd && painted3d::decodeModel(text(file.second.get()), model, error))
            error = "The paint of this 3D scene is damaged.";
    }
    return error;
}

bool isSceneFile(const std::string& path)
{
    return path.rfind(kFiles, 0) == 0;
}

bool isSceneAttribute(const std::string& name)
{
    return name.rfind(kScene, 0) == 0;
}

namespace {

template <typename Visit>
void eachLayer(const Document& document, const Visit& visit)
{
    const auto over = [&](const auto& timelines) {
        for (const Timeline* timeline : timelines)
            for (Layer* layer : timeline ? timeline->layers : std::vector<Layer*>())
                if (layer)
                    visit(*layer);
    };
    over(document.timelines);
    if (document.symbolList)
        for (const Symbol* symbol : document.symbolList->symbols)
            if (symbol)
                over(symbol->timelines);
}

} // namespace

std::vector<Layer*> layersOf(const Document& document, const Scene& scene)
{
    std::vector<Layer*> layers;
    eachLayer(document, [&](Layer& layer) {
        if (nameOf(layer) == scene.name)
            layers.push_back(&layer);
    });
    return layers;
}

void dropUnused(Document& document)
{
    auto& files = document.extraFiles;
    if (std::none_of(files.begin(), files.end(), [](const auto& file) { return isSceneFile(file.first); }))
        return;
    std::set<std::string> shown;
    eachLayer(document, [&](const Layer& layer) {
        if (isScene(layer))
            for (const char* end : {kModelEnd, kPaintEnd})
                shown.insert("bin/" + nameOf(layer) + end);
    });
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

painted3d::Vec3 footOf(const painted3d::Model& model, size_t item)
{
    const painted3d::Item& one = model.items[item];
    painted3d::Bounds box;
    for (uint32_t i = one.firstPosition; i < one.firstPosition + one.positionCount; ++i)
        box.add(model.atRest()[i]);
    if (box.low.x > box.high.x)
        return {};
    return {(box.low.x + box.high.x) * 0.5, box.low.y, (box.low.z + box.high.z) * 0.5};
}

std::string freeName(const painted3d::Model& model, const std::string& name)
{
    std::set<std::string> taken;
    for (const painted3d::Item& item : model.items)
        if (painted3d::present(item))
            taken.insert(item.name);
    std::string base = name.empty() ? "Model" : name;
    if (!taken.count(base))
        return base;
    // A number there is already counts on.
    size_t end = base.size();
    while (end > 0 && std::isdigit(static_cast<unsigned char>(base[end - 1])))
        --end;
    if (end > 1 && end < base.size() && base[end - 1] == ' ')
        base.resize(end - 1);
    int number = 2;
    while (taken.count(base + ' ' + std::to_string(number)))
        ++number;
    return base + ' ' + std::to_string(number);
}

std::shared_ptr<painted3d::Model> withShape(const Scene& scene, painted3d::Shape shape, double size, const painted3d::Vec3& at)
{
    painted3d::Model added = painted3d::shapeModel(shape, size);
    added.items.front().name = freeName(*scene.model, painted3d::shapeName(shape));
    painted3d::Placement home;
    home.at = at;
    return std::make_shared<painted3d::Model>(painted3d::joined(*scene.model, added, home));
}

std::vector<size_t> duplicate(CommandStack& commands, Document& document, const ScenePtr& scene, const std::vector<Copy>& copies,
    const char* name, bool share)
{
    const std::shared_ptr<const painted3d::Model> model = scene->model;
    const size_t first = model->items.size();
    std::vector<painted3d::NewItem> made;
    std::vector<painted3d::Vec3> feet;
    std::vector<size_t> numbers;
    const auto moved = [&](size_t k, painted3d::Placement place) {
        const Copy& copy = copies[k];
        const painted3d::Vec3 foot = painted3d::placed(place).map(feet[k]);
        place = painted3d::resized(painted3d::rotated(place, foot, {0.0, 1.0, 0.0}, copy.turn), foot, copy.scale);
        const painted3d::Vec3 over = painted3d::cross({0.0, 1.0, 0.0}, copy.up);
        if (painted3d::length(over) > 1e-9)
            place = painted3d::rotated(place, foot, painted3d::normalized(over),
                std::atan2(painted3d::length(over), copy.up.y) * 180.0 / 3.14159265358979);
        place.at = place.at + copy.by;
        return place;
    };
    // The names are given one after another, each knowing those before.
    painted3d::Model names;
    names.items = model->items;
    for (size_t k = 0; k < copies.size(); ++k)
    {
        painted3d::NewItem one;
        one.copyOf = copies[k].of;
        one.shares = share;
        if (one.copyOf >= first || !painted3d::present(model->items[one.copyOf]))
            return {};
        feet.push_back(footOf(*model, one.copyOf));
        one.name = freeName(names, model->items[one.copyOf].name);
        one.home = moved(k, model->items[one.copyOf].home);
        names.items.push_back(model->items[one.copyOf]);
        names.items.back().name = one.name;
        made.push_back(std::move(one));
        numbers.push_back(first + k);
    }
    if (made.empty())
        return {};
    commands.beginMacro(name);
    for (Layer* layer : layersOf(document, *scene))
    {
        Attributes after = layer->extraAttributes;
        for (size_t k = 0; k < copies.size(); ++k)
        {
            setPlacement(after, numbers[k], moved(k, placementOf(*layer, *model, copies[k].of)));
            if (facesItsWay(*layer, copies[k].of))
                setFacesItsWay(after, numbers[k], true);
            if (const int ground = groundOf(*layer, copies[k].of); ground >= 0)
                setGround(after, numbers[k], ground);
        }
        commands.push(CommandPtr(new SetPropertyCommand<Attributes>(layer->extraAttributes, layer->extraAttributes, after, name)));
        for (Frame* frame : layer->frames)
        {
            if (!frame)
                continue;
            Attributes held = frame->extraAttributes;
            for (size_t k = 0; k < copies.size(); ++k)
            {
                ModelKey key;
                painted3d::Placement playing;
                if (modelKeyOf(*frame, copies[k].of, key))
                {
                    key.place = moved(k, key.place);
                    setKey(held, numbers[k], key);
                }
                if (clipOf(*frame, copies[k].of, playing))
                    setClip(held, numbers[k], playing, frame->index);
            }
            if (held != frame->extraAttributes)
                commands.push(CommandPtr(new SetPropertyCommand<Attributes>(frame->extraAttributes, frame->extraAttributes, held, name)));
        }
    }
    commands.push(CommandPtr(
        new ArrangeSceneCommand(&document, scene, painted3d::arranged(*model, scene->painting.strokes(), made, {}), name)));
    commands.endMacro();
    return numbers;
}

bool sharePaint(CommandStack& commands, Document& document, const ScenePtr& scene, const std::vector<size_t>& items)
{
    const painted3d::Model& model = *scene->model;
    if (items.size() < 2)
        return false;
    const auto whose = [&](size_t item) { return model.items[item].like < 0 ? item : static_cast<size_t>(model.items[item].like); };
    const size_t with = whose(items.back());
    std::vector<size_t> others;
    for (const size_t item : items)
    {
        if (!painted3d::alike(model, with, item))
            return false;
        if (whose(item) != with)
            others.push_back(item);
    }
    if (others.empty())
        return false;
    commands.push(CommandPtr(new ArrangeSceneCommand(&document, scene,
        painted3d::arranged(model, scene->painting.strokes(), {}, {}, others, static_cast<int64_t>(with)), "Share 3D Paint")));
    return true;
}

bool unsharePaint(CommandStack& commands, Document& document, const ScenePtr& scene, const std::vector<size_t>& items)
{
    const painted3d::Model& model = *scene->model;
    if (std::none_of(items.begin(), items.end(), [&](size_t item) { return model.sharesPaint(item); }))
        return false;
    commands.push(CommandPtr(new ArrangeSceneCommand(
        &document, scene, painted3d::arranged(model, scene->painting.strokes(), {}, {}, items), "Separate 3D Paint")));
    return true;
}

namespace {

/// Has a pin stay at the point in the air where what it is on was.
void leave(const painted3d::Model& model, Pin& pin)
{
    const painted3d::Triangle& t = model.triangles[pin.triangle];
    const painted3d::Vec3 a = model.positions[t.a];
    pin.at = a + (model.positions[t.b] - a) * pin.u + (model.positions[t.c] - a) * pin.v;
    pin.onModel = false;
}

/// Puts items in place of others, with whatever is said of those or pinned
/// to them.
void regroup(CommandStack& commands, Document& document, const ScenePtr& scene, const std::vector<painted3d::NewItem>& made,
    const std::vector<size_t>& removed, const char* name)
{
    const std::shared_ptr<const painted3d::Model> model = scene->model;
    painted3d::Arranged arranged = painted3d::arranged(*model, scene->painting.strokes(), made, removed);
    commands.beginMacro(name);
    eachLayer(document, [&](Layer& layer) {
        Pin pin;
        const Layer* in = pinOf(layer, pin) && pin.onModel ? pinnedIn(layer) : nullptr;
        if (!in || nameOf(*in) != scene->name || pin.triangle >= model->triangles.size())
            return;
        uint32_t now = pin.triangle;
        for (const painted3d::Arranged::Moved& moved : arranged.moved)
            if (pin.triangle >= moved.first && pin.triangle - moved.first < moved.count)
                now = moved.to + (pin.triangle - moved.first);
        const int64_t after = painted3d::Gone::after(arranged.gone.triangles, now);
        if (after < 0)
            leave(*model, pin);
        else if (after == pin.triangle)
            return;
        else
            pin.triangle = static_cast<uint32_t>(after);
        Attributes held = layer.extraAttributes;
        setPin(held, &pin);
        commands.push(CommandPtr(new SetPropertyCommand<Attributes>(layer.extraAttributes, layer.extraAttributes, held, name)));
    });
    for (Layer* layer : layersOf(document, *scene))
    {
        std::vector<int> frames;
        const auto clear = [&](Attributes& attributes) {
            Attributes after = attributes;
            for (const size_t item : removed)
                forget(after, item);
            if (after == attributes)
                return false;
            commands.push(CommandPtr(new SetPropertyCommand<Attributes>(attributes, attributes, after, name)));
            return true;
        };
        clear(layer->extraAttributes);
        for (Frame* frame : layer->frames)
            if (frame && clear(frame->extraAttributes))
                frames.push_back(frame->index);
        tidy(commands, *layer, frames, name);
    }
    commands.push(CommandPtr(new ArrangeSceneCommand(&document, scene, std::move(arranged), name)));
    commands.endMacro();
}

} // namespace

bool remove(CommandStack& commands, Document& document, const ScenePtr& scene, const std::vector<size_t>& items)
{
    size_t left = 0;
    for (size_t i = 0; i < scene->model->items.size(); ++i)
        left += painted3d::present(scene->model->items[i]) && std::find(items.begin(), items.end(), i) == items.end();
    if (left == 0 || items.empty())
        return false;
    regroup(commands, document, scene, {}, items, items.size() > 1 ? "Delete 3D Models" : "Delete 3D Model");
    return true;
}

bool canRegroup(const Document& document, const Scene& scene, size_t item)
{
    if (item >= scene.model->items.size() || !painted3d::present(scene.model->items[item]) || scene.model->items[item].rig)
        return false;
    const std::vector<Layer*> layers = layersOf(document, scene);
    return std::none_of(layers.begin(), layers.end(), [&](const Layer* layer) { return modelKeyed(*layer, item); });
}

std::vector<size_t> join(CommandStack& commands, Document& document, const ScenePtr& scene, const std::vector<size_t>& items)
{
    const painted3d::Model& model = *scene->model;
    painted3d::Bounds box;
    painted3d::NewItem one;
    // Named after the first.
    for (const size_t item : items)
    {
        if (!canRegroup(document, *scene, item))
            return {};
        const painted3d::Item& held = model.items[item];
        const painted3d::Bounds its = model.bounds(held);
        box.add(its.low);
        box.add(its.high);
        for (uint32_t p = 0; p < held.partCount; ++p)
            one.parts.push_back(held.firstPart + p);
    }
    if (items.size() < 2)
        return {};
    one.name = model.items[items.front()].name;
    one.origin = {(box.low.x + box.high.x) * 0.5, box.low.y, (box.low.z + box.high.z) * 0.5};
    one.home.at = one.origin;
    const size_t made = model.items.size();
    regroup(commands, document, scene, {one}, items, "Join 3D Models");
    return {made};
}

std::vector<size_t> separate(CommandStack& commands, Document& document, const ScenePtr& scene, size_t item)
{
    if (!canRegroup(document, *scene, item) || scene->model->items[item].partCount < 2)
        return {};
    const painted3d::Model& model = *scene->model;
    const painted3d::Item& held = model.items[item];
    std::vector<painted3d::NewItem> made;
    std::vector<size_t> numbers;
    painted3d::Model names;
    names.items = model.items;
    names.items[item].partCount = 0;
    for (uint32_t p = held.firstPart; p < held.firstPart + held.partCount; ++p)
    {
        painted3d::NewItem one;
        one.parts = {p};
        const painted3d::Bounds& box = model.parts[p].bounds;
        one.origin = {(box.low.x + box.high.x) * 0.5, box.low.y, (box.low.z + box.high.z) * 0.5};
        one.home.at = one.origin;
        one.name = freeName(names, model.parts[p].name.empty() ? held.name : model.parts[p].name);
        names.items.push_back(held);
        names.items.back().name = one.name;
        numbers.push_back(model.items.size() + made.size());
        made.push_back(std::move(one));
    }
    regroup(commands, document, scene, made, {item}, "Separate 3D Model");
    return numbers;
}

bool replaceModel(CommandStack& commands, Document& document, const ScenePtr& scene, size_t item, const painted3d::Model& added,
    size_t& lost, std::string& error)
{
    const std::shared_ptr<const painted3d::Model> model = scene->model;
    if (item >= model->items.size() || !painted3d::present(model->items[item]))
    {
        error = "The model is not in the scene.";
        return false;
    }
    if (added.triangles.empty())
    {
        error = "The model has nothing to paint on.";
        return false;
    }
    const auto firstOf = [](const painted3d::Model& in, size_t i) { return in.parts[in.items[i].firstPart].firstTriangle; };
    const auto rootOf = [&](size_t i) { return model->items[i].like >= 0 ? static_cast<size_t>(model->items[i].like) : i; };
    // What is pinned goes over as a dab would.
    struct Held
    {
        Layer* layer;
        Pin pin;
        size_t on;
    };
    std::vector<painted3d::SurfaceStroke> all = scene->painting.strokes();
    const size_t painted = all.size();
    std::vector<Held> pins;
    eachLayer(document, [&](Layer& layer) {
        Pin pin;
        const Layer* in = pinOf(layer, pin) && pin.onModel ? pinnedIn(layer) : nullptr;
        if (!in || nameOf(*in) != scene->name || pin.triangle >= model->triangles.size())
            return;
        const size_t on = model->itemOf(model->triangles[pin.triangle].part);
        painted3d::SurfaceDab dab;
        dab.triangle = pin.triangle - firstOf(*model, on) + firstOf(*model, rootOf(on));
        dab.u = static_cast<float>(pin.u);
        dab.v = static_cast<float>(pin.v);
        painted3d::SurfaceStroke stroke;
        stroke.part = model->triangles[dab.triangle].part;
        stroke.dabs = painted3d::SurfaceDabs({dab});
        all.push_back(std::move(stroke));
        pins.push_back({&layer, pin, on});
    });
    std::vector<size_t> of;
    painted3d::Arranged arranged = painted3d::replaced(*model, all, item, added, of, lost);
    const std::shared_ptr<painted3d::Model> kept = asRead(arranged.model, error);
    if (!kept)
        return false;
    arranged.model = std::move(*kept);

    const char* const name = "Replace 3D Model";
    commands.beginMacro(name);
    size_t left = pins.size();
    std::vector<bool> found(pins.size(), false);
    while (!of.empty() && of.back() >= painted)
    {
        const size_t k = of.back() - painted;
        const painted3d::SurfaceDab dab = arranged.paint.back().dabs.front();
        Held& held = pins[k];
        held.pin.triangle = dab.triangle - firstOf(arranged.model, rootOf(held.on)) + firstOf(arranged.model, held.on);
        // As exactly as it was where nothing is different.
        if (rootOf(held.on) == rootOf(item))
        {
            held.pin.u = dab.u;
            held.pin.v = dab.v;
        }
        found[k] = true;
        --left;
        of.pop_back();
        arranged.paint.pop_back();
    }
    lost -= std::min(lost, left);
    for (size_t k = 0; k < pins.size(); ++k)
    {
        if (!found[k])
            leave(*model, pins[k].pin);
        Attributes& attributes = pins[k].layer->extraAttributes;
        Attributes after = attributes;
        setPin(after, &pins[k].pin);
        if (after != attributes)
            commands.push(CommandPtr(new SetPropertyCommand<Attributes>(attributes, attributes, after, name)));
    }
    commands.push(CommandPtr(new ArrangeSceneCommand(&document, scene, std::move(arranged), name)));
    commands.endMacro();
    return true;
}

ArrangeSceneCommand::ArrangeSceneCommand(Document* document, ScenePtr scene, painted3d::Arranged arranged, const char* name)
    : _document(document)
    , _scene(std::move(scene))
    , _before(_scene->model)
    , _after(std::make_shared<painted3d::Model>(std::move(arranged.model)))
    , _paint(std::move(arranged.paint))
    , _gone(std::move(arranged.gone))
    , _erased(std::move(arranged.erased))
    , _whole(arranged.whole)
    , _name(name)
{}

void ArrangeSceneCommand::redo()
{
    if (_made)
        _scene->painting.redo();
    else if (_whole)
        _scene->painting.exchange(std::move(_paint));
    else
        _scene->painting.arrange(std::move(_paint), std::move(_gone), std::move(_erased));
    _made = true;
    take(*_document, *_scene, _after);
}

void ArrangeSceneCommand::undo()
{
    _scene->painting.undo();
    take(*_document, *_scene, _before);
}

RenameModelCommand::RenameModelCommand(Document* document, ScenePtr scene, size_t item, std::string to)
    : _document(document)
    , _scene(std::move(scene))
    , _item(item)
    , _other(std::move(to))
{}

void RenameModelCommand::swap()
{
    std::swap(_scene->model->items[_item].name, _other);
    if (auto* file = fileOf(*_document, "bin/" + _scene->name + kModelEnd))
        file->second = modelBytes(_scene->model);
}

bool renameModel(CommandStack& commands, Document& document, const ScenePtr& scene, size_t item, const std::string& name)
{
    const std::vector<painted3d::Item>& items = scene->model->items;
    if (item >= items.size() || !painted3d::present(items[item]) || name.empty() || items[item].name == name)
        return false;
    commands.push(CommandPtr(new RenameModelCommand(&document, scene, item, name)));
    return true;
}

AddModelCommand::AddModelCommand(Document* document, ScenePtr scene, std::shared_ptr<painted3d::Model> model)
    : _document(document)
    , _scene(std::move(scene))
    , _before(_scene->model)
    , _after(std::move(model))
{}

void AddModelCommand::take(const std::shared_ptr<painted3d::Model>& model)
{
    scene3d::take(*_document, *_scene, model);
}

std::vector<HeldScene> hold(const Document& document, const std::vector<const Layer*>& layers)
{
    std::vector<HeldScene> held;
    for (const Layer* layer : layers)
    {
        const std::string name = nameOf(*layer);
        if (std::any_of(held.begin(), held.end(), [&](const HeldScene& each) { return each.name == name; }))
            continue;
        if (const ScenePtr scene = find(document, name))
            held.push_back({name, modelBytes(scene->model), paintBytes(*scene)});
    }
    return held;
}

std::vector<const Layer*> portable(const std::vector<const Layer*>& layers)
{
    std::set<const Layer*> kept;
    for (const Layer* layer : layers)
        if (isScene(*layer))
        {
            kept.insert(layer);
            for (const Layer* above = layer->parentLayer; above && above->layerType == Layer::Type::Folder; above = above->parentLayer)
                kept.insert(above);
        }
    std::vector<const Layer*> some;
    for (const Layer* layer : layers)
        if (kept.count(layer))
            some.push_back(layer);
    return some;
}

bool bring(CommandStack& commands, Document& document, const std::vector<HeldScene>& scenes, const std::vector<Layer*>& layers,
    std::string& error)
{
    std::vector<std::pair<std::string, ScenePtr>> brought;
    for (const HeldScene& held : scenes)
    {
        painted3d::Model model;
        std::vector<painted3d::SurfaceStroke> strokes;
        if (!painted3d::decodeModel(text(held.model.get()), model, error)
            || !painted3d::decodePainting(text(held.paint.get()), model, strokes, error))
            return false;
        const ScenePtr scene = make(document, std::move(model), std::move(strokes), error);
        if (!scene)
            return false;
        // Known from here on, for the next to get another name.
        document.scenes3d[scene->name] = scene;
        brought.emplace_back(held.name, scene);
    }
    for (const auto& each : brought)
        commands.push(CommandPtr(new AddSceneCommand(&document, each.second)));
    for (Layer* layer : layers)
    {
        const std::string name = nameOf(*layer);
        for (const auto& each : brought)
            if (each.first == name)
                put(layer->extraAttributes, kScene, each.second->name);
        const std::string followed = followedBy(*layer);
        if (!followed.empty() && std::none_of(layers.begin(), layers.end(), [&](const Layer* other) { return other->name == followed; }))
            setFollowed(layer->extraAttributes, {});
    }
    return true;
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
