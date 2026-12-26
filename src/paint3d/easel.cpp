#include "easel.h"

#include "../util/parallel.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>

namespace painted3d {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr char kMark[8] = {'P', 'A', 'I', 'N', 'T', '3', 'D', '1'};
/// As that one, and says in which light and drawing each stroke shows.
constexpr char kLitMark = '2';
constexpr char kModelMark[8] = {'M', 'O', 'D', 'E', 'L', '3', 'D', '3'};
constexpr char kCopiesMark = '4';
/// As that one, and says how solid a picture has to be to be there.
constexpr char kCutMark = '5';

Vec3 rayAt(const Camera& camera, double x, double y)
{
    const CameraAxes axes = cameraAxes(camera);
    const double pixel = std::tan(camera.fov * kPi / 360.0) / (camera.height * 0.5);
    return axes.forward + axes.right * ((x - camera.width * 0.5) * pixel) + axes.down * ((y - camera.height * 0.5) * pixel);
}

template <typename T>
void put(std::string& out, const T& value)
{
    out.append(reinterpret_cast<const char*>(&value), sizeof(value));
}

/// Reads values off the front of a file's bytes, and none past the end.
struct Reader
{
    std::string_view bytes;
    size_t at = 0;
    bool good = true;

    template <typename T>
    T take()
    {
        T value{};
        if (bytes.size() - at < sizeof(T))
        {
            good = false;
            return value;
        }
        std::memcpy(&value, bytes.data() + at, sizeof(T));
        at += sizeof(T);
        return value;
    }
};

template <typename T>
void putAll(std::string& out, const std::vector<T>& values)
{
    put(out, static_cast<uint32_t>(values.size()));
    out.append(reinterpret_cast<const char*>(values.data()), values.size() * sizeof(T));
}

/// How many of something follow, each of at least \a least bytes.
uint32_t takeCount(Reader& reader, size_t least)
{
    const uint32_t count = reader.take<uint32_t>();
    if (reader.good && count <= (reader.bytes.size() - reader.at) / least)
        return count;
    reader.good = false;
    return 0;
}

template <typename T>
void takeAll(Reader& reader, std::vector<T>& values)
{
    values.resize(takeCount(reader, sizeof(T)));
    if (!values.empty())
        std::memcpy(values.data(), reader.bytes.data() + reader.at, values.size() * sizeof(T));
    reader.at += values.size() * sizeof(T);
}

void putRig(std::string& out, const Rig& rig)
{
    put(out, static_cast<uint32_t>(rig.nodes.size()));
    for (const Rig::Node& node : rig.nodes)
    {
        put(out, node.parent);
        put(out, static_cast<uint32_t>(node.fixed));
        if (node.fixed)
        {
            put(out, node.matrix.m);
            continue;
        }
        put(out, node.move);
        put(out, node.turn);
        put(out, node.size);
    }
    put(out, static_cast<uint32_t>(rig.skins.size()));
    for (const Rig::Skin& skin : rig.skins)
    {
        putAll(out, skin.joints);
        putAll(out, skin.inverse);
    }
    put(out, static_cast<uint32_t>(rig.bodies.size()));
    for (const Rig::Body& body : rig.bodies)
    {
        for (const uint32_t v : {body.first, body.count, body.node})
            put(out, v);
        put(out, body.skin);
        putAll(out, body.weights);
        put(out, static_cast<uint32_t>(body.shapes.size()));
        for (const std::vector<float>& shape : body.shapes)
            putAll(out, shape);
    }
    put(out, static_cast<uint32_t>(rig.clips.size()));
    for (const Rig::Clip& clip : rig.clips)
    {
        putAll(out, std::vector<char>(clip.name.begin(), clip.name.end()));
        put(out, clip.length);
        put(out, static_cast<uint32_t>(clip.tracks.size()));
        for (const Rig::Track& track : clip.tracks)
        {
            put(out, track.node);
            put(out, track.path);
            put(out, track.way);
            putAll(out, track.times);
            putAll(out, track.values);
        }
    }
    putAll(out, rig.points);
    putAll(out, rig.joints);
    putAll(out, rig.pulls);
}

bool takeRig(Reader& reader, Rig& rig)
{
    rig.nodes.resize(takeCount(reader, 80));
    for (Rig::Node& node : rig.nodes)
    {
        node.parent = reader.take<int32_t>();
        node.fixed = reader.take<uint32_t>() != 0;
        if (node.fixed)
        {
            node.matrix = reader.take<Matrix>();
            continue;
        }
        node.move = reader.take<Vec3>();
        for (double& v : node.turn)
            v = reader.take<double>();
        node.size = reader.take<Vec3>();
    }
    rig.skins.resize(takeCount(reader, 8));
    for (Rig::Skin& skin : rig.skins)
    {
        takeAll(reader, skin.joints);
        takeAll(reader, skin.inverse);
    }
    rig.bodies.resize(takeCount(reader, 24));
    for (Rig::Body& body : rig.bodies)
    {
        for (uint32_t* const v : {&body.first, &body.count, &body.node})
            *v = reader.take<uint32_t>();
        body.skin = reader.take<int32_t>();
        takeAll(reader, body.weights);
        body.shapes.resize(takeCount(reader, 4));
        for (std::vector<float>& shape : body.shapes)
            takeAll(reader, shape);
    }
    rig.clips.resize(takeCount(reader, 16));
    for (Rig::Clip& clip : rig.clips)
    {
        std::vector<char> name;
        takeAll(reader, name);
        clip.name.assign(name.begin(), name.end());
        clip.length = reader.take<double>();
        clip.tracks.resize(takeCount(reader, 20));
        for (Rig::Track& track : clip.tracks)
        {
            track.node = reader.take<uint32_t>();
            track.path = reader.take<Rig::Track::Path>();
            track.way = reader.take<Rig::Track::Way>();
            takeAll(reader, track.times);
            takeAll(reader, track.values);
        }
    }
    takeAll(reader, rig.points);
    takeAll(reader, rig.joints);
    takeAll(reader, rig.pulls);
    return reader.good && rig.sound();
}

bool readAll(const std::string& path, std::string& bytes, std::string& error)
{
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
    if (!in)
    {
        error = "The painting can't be opened.";
        return false;
    }
    bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

bool readHead(Reader& reader, std::string& modelPath, std::string& error, bool* lit = nullptr)
{
    char mark[8];
    for (char& c : mark)
        c = reader.take<char>();
    const uint32_t length = reader.take<uint32_t>();
    if (!reader.good || std::memcmp(mark, kMark, sizeof(mark) - 1) != 0 || (mark[7] != kMark[7] && mark[7] != kLitMark) || length > reader.bytes.size() - reader.at)
    {
        error = "This is not a painting.";
        return false;
    }
    if (lit)
        *lit = mark[7] == kLitMark;
    modelPath = std::string(reader.bytes.substr(reader.at, length));
    reader.at += length;
    return true;
}

} // namespace

// Looking ------------------------------------------------------------------

Camera Orbit::camera(int width, int height) const
{
    Camera camera;
    const double a = turn * kPi / 180.0;
    const double b = rise * kPi / 180.0;
    camera.target = target;
    camera.eye = target + Vec3{std::sin(a) * std::cos(b), std::sin(b), std::cos(a) * std::cos(b)} * distance;
    camera.fov = fov;
    camera.nearest = std::clamp(distance * 0.02, 0.002, 0.15);
    camera.width = std::max(width, 1);
    camera.height = std::max(height, 1);
    return camera;
}

void Orbit::rotate(double across, double up)
{
    turn = std::fmod(turn + across, 360.0);
    rise = std::clamp(rise + up, -89.0, 89.0);
}

void Orbit::pan(double x, double y, int height)
{
    const CameraAxes axes = cameraAxes(camera(height, height));
    const double pixel = distance * std::tan(fov * kPi / 360.0) / (std::max(height, 1) * 0.5);
    target = target - axes.right * (x * pixel) - axes.down * (y * pixel);
}

void Orbit::zoom(double factor)
{
    distance = std::clamp(distance * factor, 0.05, 5000.0);
}

void Orbit::travel(double ahead, double right)
{
    const CameraAxes axes = cameraAxes(camera(1, 1));
    target = target + axes.forward * ahead + axes.right * right;
}

double Orbit::pace(const Model& model) const
{
    const Camera from = camera(1, 1);
    const Bounds bounds = model.bounds();
    const double size = std::max(length(bounds.high - bounds.low), 1e-3);
    const Hit hit = model.raycast(from.eye, cameraAxes(from).forward, from.nearest, 1e6, -1, true);
    return std::clamp(hit.found ? std::min(hit.distance, 2.0 * distance) : distance, 0.004 * size, size);
}

void Orbit::fit(const Bounds& bounds)
{
    target = mix(bounds.low, bounds.high, 0.5);
    distance = std::clamp(length(bounds.high - bounds.low) * 0.55 / std::sin(fov * kPi / 360.0), 0.05, 5000.0);
}

void settleSize(Model& model)
{
    if (model.positions.empty())
        return;
    const Bounds bounds = model.bounds();
    const double size = length(bounds.high - bounds.low);
    if (!(size > 0.0) || (size >= 2.0 && size <= 20000.0))
        return;
    model.positions = model.atRest();
    for (Vec3& p : model.positions)
        p = p * (10.0 / size);
    for (Item& item : model.items)
        item.unit *= 10.0 / size;
    model.prepare();
}

// Painting -----------------------------------------------------------------

Painting::Painting(const Model& model, std::vector<SurfaceStroke> strokes)
    : _model(&model)
    , _strokes(std::make_shared<std::vector<SurfaceStroke>>(std::move(strokes)))
{}

void Painting::take(const Model& model)
{
    finish();
    _model = &model;
}

/// The strokes to change: a copy of them when someone keeps them as they are.
std::vector<SurfaceStroke>& Painting::own()
{
    if (_strokes.use_count() > 1)
        _strokes = std::make_shared<std::vector<SurfaceStroke>>(*_strokes);
    return *_strokes;
}

bool Painting::begin(const Camera& view, const HandBrush& brush, const fla::BrushSample& sample)
{
    finish();
    const Vec3 ray = rayAt(view, sample.x, sample.y);
    _touched = _model->raycast(view.eye, ray, view.nearest, 1e6, -1, true);
    if (brush.on == HandBrush::On::Air && !_touched.found)
    {
        _touched = meetsAbove(*_model, view, ray, 0.0);
        // The nearest may be behind the eye.
        _touched.distance = std::max(_touched.distance, view.nearest * 2.0);
    }
    else if (brush.on == HandBrush::On::Above && !_touched.found)
    {
        // As high as it is where the model comes nearest.
        const Hit near = meetsAbove(*_model, view, ray, 0.0);
        if (near.found)
            _touched = meetsAbove(*_model, view, ray, brush.height * brush.size * near.distance * std::tan(view.fov * kPi / 360.0) / (view.height * 0.5));
    }
    if (!_touched.found)
        return false;
    _painting = true;
    _start = _strokes->size();
    _view = view;
    _brush = brush;
    if (brush.modelColor)
        _brush.color = colorUnder(view, sample, brush.size);
    _pen = {sample};
    repaint();
    return true;
}

/// The model's color under the middle of a brush about to paint: a small
/// spot of it, as one point of a picture could be a speck.
Color Painting::colorUnder(const Camera& view, const fla::BrushSample& sample, double size) const
{
    constexpr int kPoints = 32;
    const double radius = size * 0.12;
    double sum[3] = {};
    int found = 0;
    for (int i = 0; i < kPoints; ++i)
    {
        const double out = radius * std::sqrt(static_cast<double>(i) / kPoints);
        const double x = sample.x + out * std::cos(i * 2.399963);
        const double y = sample.y + out * std::sin(i * 2.399963);
        const Hit hit = _model->raycast(view.eye, rayAt(view, x, y), view.nearest, 1e6, -1, true);
        if (!hit.found || _model->triangles[hit.triangle].part != _model->triangles[_touched.triangle].part)
            continue;
        const double pixel = hit.distance * std::tan(view.fov * kPi / 360.0) / (view.height * 0.5);
        const Color color = _model->colorAt(hit.triangle, hit.u, hit.v, pixel * std::max(radius * 0.3, 1.0));
        sum[0] += color.r;
        sum[1] += color.g;
        sum[2] += color.b;
        ++found;
    }
    // The first is right where it touched.
    if (found == 0)
        return _model->colorAt(_touched.triangle, _touched.u, _touched.v);
    return {static_cast<float>(sum[0] / found), static_cast<float>(sum[1] / found), static_cast<float>(sum[2] / found)};
}

void Painting::extend(const fla::BrushSample& sample)
{
    if (!_painting)
        return;
    _pen.push_back(sample);
    repaint();
}

void Painting::finish()
{
    if (!_painting)
        return;
    _painting = false;
    if (_strokes->size() > _start)
    {
        Step step;
        step.added = _strokes->size() - _start;
        did(std::move(step));
    }
}

namespace {

/// Strokes just painted, moved to where their paint is kept: from a copy to
/// what it shares its paint with. One that goes over from an item that shares
/// to another is cut there, or the copies would show all of it.
std::vector<SurfaceStroke> whereKept(const Model& model, std::vector<SurfaceStroke> made)
{
    std::vector<SurfaceStroke> out;
    for (SurfaceStroke& whole : made)
    {
        const SurfaceDabs dabs = std::move(whole.dabs);
        whole.dabs = {};
        size_t last = SIZE_MAX;
        for (SurfaceDab dab : dabs)
        {
            uint32_t part = model.triangles[dab.triangle].part;
            const size_t item = model.itemOf(part);
            if (last == SIZE_MAX || (item != last && (model.sharesPaint(item) || model.sharesPaint(last))))
            {
                out.push_back(whole);
                out.back().part = 0;
            }
            const Item& on = model.items[item];
            if (on.like >= 0)
            {
                const uint32_t kept = part - on.firstPart + model.items[static_cast<size_t>(on.like)].firstPart;
                dab.triangle = dab.triangle - model.parts[part].firstTriangle + model.parts[kept].firstTriangle;
                part = kept;
            }
            if (out.back().dabs.empty())
                out.back().part = part;
            out.back().dabs.push_back(dab);
            last = item;
        }
    }
    return out;
}

} // namespace

void Painting::repaint()
{
    // How wide the brush is on the model where the stroke began.
    const double wide = _brush.size * _touched.distance * std::tan(_view.fov * kPi / 360.0) / (_view.height * 0.5);
    fla::BrushSettings tip = fla::BrushSettings::inkDefaults();
    tip.size = _brush.size;
    tip.minSize = 8.0;
    tip.smoothing = 30;
    tip.stabilizer = 0.0;
    tip.taperStart = tip.taperEnd = 0.0;
    PaintOptions options;
    if (_brush.keepToObject)
        options.within = static_cast<int>(_model->triangles[_touched.triangle].part);
    // Loose at the edges, and across the ground however slanted it is seen.
    options.overshoot = 0.4 * wide;
    options.jump = 1.2 * wide;
    options.jumpShare = 0.12;
    if (_brush.on == HandBrush::On::Above)
    {
        options.above = std::max(_brush.height, 0.01) * wide;
    }
    else if (_brush.on == HandBrush::On::Air)
    {
        options.air = _touched.distance;
        options.airBy = _touched.triangle;
    }
    if (_brush.kind == HandBrush::Kind::Tuft)
    {
        tip.taperEnd = 80.0;
        options.liftEnd = _brush.on == HandBrush::On::Air ? 0.0 : 1.5 * wide;
    }
    std::vector<SurfaceStroke> made = paint(*_model, _view, _pen, tip, options);
    if (_model->hasCopies())
        made = whereKept(*_model, std::move(made));
    std::vector<SurfaceStroke>& strokes = own();
    strokes.resize(_start);
    for (SurfaceStroke& stroke : made)
    {
        stroke.dabs = thinned(*_model, stroke.dabs);
        stroke.color = _brush.color;
        stroke.opacity = _brush.opacity;
        stroke.light = _brush.light;
        stroke.drawing = _brush.drawing;
        // By its number, so that its streaks stay as it is drawn.
        stroke.seed = static_cast<uint32_t>(strokes.size()) * 2654435761u + 1u;
        if (_brush.kind == HandBrush::Kind::Bristle)
            stroke.bristles = 5;
        if (_brush.on != HandBrush::On::Surface)
        {
            // Seen from all round, as there is nothing it lies on.
            stroke.standing = true;
            stroke.facing = 1.0f;
        }
        if (_brush.kind == HandBrush::Kind::Tuft)
        {
            stroke.standing = true;
            stroke.facing = 1.0f;
            // No two alike, or a bank of them would run together.
            const float tone = 0.82f + 0.36f * static_cast<float>(stroke.seed >> 24) / 255.0f;
            for (float* part : {&stroke.color.r, &stroke.color.g, &stroke.color.b})
                *part = std::min(*part * tone, 1.0f);
        }
        strokes.push_back(std::move(stroke));
    }
}

void Painting::beginErase()
{
    finish();
    _rubbed.clear();
}

int Painting::erase(const Camera& view, double x, double y)
{
    // Strokes rubbed out already still count here: what is under them was
    // not on top. They are marked once the rub is over.
    const int found = strokeAt(*_model, *_strokes, view, x, y, nullptr, seen);
    if (found < 0 || std::find(_rubbed.begin(), _rubbed.end(), static_cast<size_t>(found)) != _rubbed.end())
        return -1;
    _rubbed.push_back(static_cast<size_t>(found));
    return found;
}

bool Painting::finishErase()
{
    if (_rubbed.empty())
        return false;
    std::vector<SurfaceStroke>& strokes = own();
    for (const size_t i : _rubbed)
        strokes[i].hidden = true;
    Step step;
    step.erased = std::move(_rubbed);
    _rubbed.clear();
    did(std::move(step));
    return true;
}

size_t Painting::eraseAll(std::vector<size_t> which)
{
    finish();
    if (which.empty())
        return _strokes->size();
    std::vector<SurfaceStroke>& strokes = own();
    size_t first = strokes.size();
    for (const size_t i : which)
    {
        strokes[i].hidden = true;
        first = std::min(first, i);
    }
    Step step;
    step.erased = std::move(which);
    did(std::move(step));
    return first;
}

size_t Painting::replace(std::vector<std::pair<size_t, SurfaceStroke>> with)
{
    finish();
    if (with.empty())
        return _strokes->size();
    Step step;
    step.replaced = std::move(with);
    const size_t first = swap(step);
    did(std::move(step));
    return first;
}

size_t Painting::add(std::vector<SurfaceStroke> added)
{
    finish();
    const size_t first = _strokes->size();
    if (added.empty())
        return first;
    Step step;
    step.added = added.size();
    std::vector<SurfaceStroke>& strokes = own();
    std::move(added.begin(), added.end(), std::back_inserter(strokes));
    did(std::move(step));
    return first;
}

/// Has the strokes of a step change places with those there are, and gives
/// the first of them.
size_t Painting::swap(Step& step)
{
    if (step.whole)
    {
        std::swap(own(), step.all);
        return 0;
    }
    size_t first = _strokes->size();
    if (step.replaced.empty())
        return first;
    std::vector<SurfaceStroke>& strokes = own();
    for (auto& [i, stroke] : step.replaced)
    {
        std::swap(strokes[i], stroke);
        first = std::min(first, i);
    }
    return first;
}

bool Painting::colorAt(const Camera& view, double x, double y, Color& color) const
{
    const int stroke = strokeAt(*_model, *_strokes, view, x, y, nullptr, seen);
    if (stroke >= 0)
    {
        color = (*_strokes)[stroke].color;
        return true;
    }
    const Hit hit = _model->raycast(view.eye, rayAt(view, x, y), view.nearest, 1e6, -1, true);
    if (hit.found)
        color = _model->colorAt(hit.triangle, hit.u, hit.v);
    return hit.found;
}

void Painting::arrange(std::vector<SurfaceStroke> added, Gone gone, std::vector<size_t> erased)
{
    finish();
    Step step;
    step.added = added.size();
    std::vector<SurfaceStroke>& strokes = own();
    for (const size_t i : erased)
        strokes[i].hidden = true;
    step.erased = std::move(erased);
    std::move(added.begin(), added.end(), std::back_inserter(strokes));
    step.gone = std::move(gone);
    takeOut(step);
    did(std::move(step));
}

void Painting::exchange(std::vector<SurfaceStroke> strokes)
{
    finish();
    Step step;
    step.whole = true;
    step.all = std::move(strokes);
    swap(step);
    did(std::move(step));
}

/// Leaves out the strokes on what is gone, and gives the rest their new
/// numbers.
void Painting::takeOut(Step& step)
{
    const Gone& gone = step.gone;
    if (gone.parts.empty())
        return;
    std::vector<SurfaceStroke>& strokes = own();
    size_t kept = 0;
    for (size_t i = 0; i < strokes.size(); ++i)
    {
        SurfaceStroke& stroke = strokes[i];
        const int64_t part = Gone::after(gone.parts, stroke.part);
        if (part < 0)
        {
            step.taken.emplace_back(i, std::move(stroke));
            continue;
        }
        const auto lost = [&](const SurfaceDab& dab) { return Gone::after(gone.triangles, dab.triangle) < 0; };
        if (std::any_of(stroke.dabs.begin(), stroke.dabs.end(), lost))
        {
            step.cut.emplace_back(kept, stroke);
            std::erase_if(stroke.dabs.own(), lost);
        }
        stroke.part = static_cast<uint32_t>(part);
        for (SurfaceDab& dab : stroke.dabs.own())
            dab.triangle = static_cast<uint32_t>(Gone::after(gone.triangles, dab.triangle));
        if (kept != i)
            strokes[kept] = std::move(stroke);
        ++kept;
    }
    strokes.resize(kept);
}

void Painting::putBack(Step& step)
{
    const Gone& gone = step.gone;
    if (gone.parts.empty())
        return;
    std::vector<SurfaceStroke>& strokes = own();
    for (SurfaceStroke& stroke : strokes)
    {
        stroke.part = Gone::before(gone.parts, stroke.part);
        for (SurfaceDab& dab : stroke.dabs.own())
            dab.triangle = Gone::before(gone.triangles, dab.triangle);
    }
    for (auto& [i, stroke] : step.cut)
        strokes[i] = std::move(stroke);
    step.cut.clear();
    // Those taken say where they were among all of them.
    std::vector<SurfaceStroke> all;
    all.reserve(strokes.size() + step.taken.size());
    size_t next = 0;
    for (auto& [i, stroke] : step.taken)
    {
        while (all.size() < i)
            all.push_back(std::move(strokes[next++]));
        all.push_back(std::move(stroke));
    }
    while (next < strokes.size())
        all.push_back(std::move(strokes[next++]));
    step.taken.clear();
    strokes = std::move(all);
}

void Painting::did(Step step)
{
    // What was undone can't come back now, nor can the state it was saved in
    // if that was among it.
    if (_savedAt > _done && _savedAt != SIZE_MAX)
        _savedAt = SIZE_MAX;
    _steps.resize(_done);
    _steps.push_back(std::move(step));
    ++_done;
}

size_t Painting::undo()
{
    finish();
    if (!canUndo())
        return _strokes->size();
    Step& step = _steps[--_done];
    putBack(step);
    std::vector<SurfaceStroke>& strokes = own();
    size_t first = strokes.size();
    if (step.added > 0)
    {
        first -= step.added;
        step.kept.assign(std::make_move_iterator(strokes.begin() + first), std::make_move_iterator(strokes.end()));
        strokes.resize(first);
    }
    for (const size_t i : step.erased)
    {
        strokes[i].hidden = false;
        first = std::min(first, i);
    }
    first = std::min(first, swap(step));
    return step.gone.parts.empty() ? first : 0;
}

size_t Painting::redo()
{
    finish();
    if (!canRedo())
        return _strokes->size();
    Step& step = _steps[_done++];
    std::vector<SurfaceStroke>& strokes = own();
    size_t first = strokes.size();
    std::move(step.kept.begin(), step.kept.end(), std::back_inserter(strokes));
    step.kept.clear();
    for (const size_t i : step.erased)
    {
        strokes[i].hidden = true;
        first = std::min(first, i);
    }
    first = std::min(first, swap(step));
    takeOut(step);
    return step.gone.parts.empty() ? first : 0;
}

// Strokes already painted ---------------------------------------------------

namespace {

/// A stroke's dabs as they lie on a part, which is its own or a copy's.
std::vector<SurfaceDab> dabsOn(const Model& model, const SurfaceStroke& stroke, uint32_t part)
{
    std::vector<SurfaceDab> dabs = stroke.dabs;
    if (part != stroke.part)
        dabsOnCopy(model, stroke, part, dabs);
    return dabs;
}

struct Looking
{
    explicit Looking(const Camera& view)
        : view(view)
        , axes(cameraAxes(view))
        , focal(view.height * 0.5 / std::tan(view.fov * kPi / 360.0))
    {}
    /// Where a point is seen, and how far ahead it is.
    fla::Point seen(const Vec3& p, double& depth) const
    {
        const Vec3 d = p - view.eye;
        depth = dot(d, axes.forward);
        const double scale = depth > 0.0 ? focal / depth : 0.0;
        return {view.width * 0.5 + dot(d, axes.right) * scale, view.height * 0.5 + dot(d, axes.down) * scale};
    }

    const Camera& view;
    CameraAxes axes;
    double focal;
};

/// The way a dab's tip is turned on its triangle.
Vec3 tipOf(const Model& model, const SurfaceDab& dab)
{
    const Triangle& t = model.triangles[dab.triangle];
    const Vec3 along = normalized(model.positions[t.b] - model.positions[t.a]);
    return along * std::cos(dab.angle) + cross(model.normal(dab.triangle), along) * std::sin(dab.angle);
}

} // namespace

std::vector<fla::Point> seenAlong(const Model& model, const Camera& view, const SurfaceStroke& stroke, uint32_t part)
{
    const Looking looking(view);
    std::vector<fla::Point> points;
    for (const SurfaceDab& dab : dabsOn(model, stroke, part))
    {
        double depth = 0.0;
        const fla::Point at = looking.seen(model.at(dab), depth);
        if (depth > view.nearest)
            points.push_back(at);
    }
    return points;
}

SurfaceStroke pulled(const Model& model, const Camera& view, const SurfaceStroke& stroke, uint32_t part, double x, double y,
    double right, double down, double reach)
{
    std::vector<SurfaceDab> dabs = dabsOn(model, stroke, part);
    const Looking looking(view);
    std::vector<fla::Point> seen(dabs.size());
    std::vector<double> depths(dabs.size());
    size_t held = 0;
    double nearest = 1e300;
    for (size_t i = 0; i < dabs.size(); ++i)
    {
        seen[i] = looking.seen(model.at(dabs[i]), depths[i]);
        const double off = std::hypot(seen[i].x - x, seen[i].y - y);
        if (depths[i] > view.nearest && off < nearest)
        {
            nearest = off;
            held = i;
        }
    }
    if (nearest == 1e300)
        return stroke;
    // How far each is from the one held, by way of the stroke.
    std::vector<double> away(dabs.size(), 0.0);
    const auto step = [&](size_t a, size_t b) { return std::hypot(seen[a].x - seen[b].x, seen[a].y - seen[b].y); };
    for (size_t i = held + 1; i < dabs.size(); ++i)
        away[i] = away[i - 1] + step(i, i - 1);
    for (size_t i = held; i-- > 0;)
        away[i] = away[i + 1] + step(i, i + 1);
    for (size_t i = 0; i < dabs.size(); ++i)
    {
        const double t = reach > 0.0 ? std::max(1.0 - away[i] / reach, 0.0) : 1.0;
        const double share = t * t * (3.0 - 2.0 * t);
        if (share <= 0.0 || depths[i] <= view.nearest)
            continue;
        SurfaceDab& dab = dabs[i];
        const Vec3 ray = rayAt(view, seen[i].x + right * share, seen[i].y + down * share);
        if (stroke.standing)
        {
            model.anchor(dab, dab.triangle, view.eye + ray * depths[i]);
            continue;
        }
        const Vec3 tip = tipOf(model, dab);
        const double before = std::max(model.stretch(dab.triangle), 1e-6);
        const Hit hit = model.raycast(view.eye, ray, view.nearest, 1e6, static_cast<int>(model.triangles[dab.triangle].part), true);
        if (hit.found)
        {
            dab.triangle = hit.triangle;
            dab.u = static_cast<float>(hit.u);
            dab.v = static_cast<float>(hit.v);
        }
        else
        {
            // Past the edge, on across the plane it is on.
            const Vec3 normal = model.normal(dab.triangle);
            const double fall = dot(ray, normal);
            const double far = fall < 0.0 ? dot(model.at(dab) - view.eye, normal) / fall : 0.0;
            if (!(far > depths[i] * 0.5) || !(far < depths[i] * 2.0))
                continue;
            const float lift = dab.lift;
            model.anchor(dab, dab.triangle, view.eye + ray * far);
            dab.lift = lift;
        }
        const Triangle& onto = model.triangles[dab.triangle];
        const Vec3 along = normalized(model.positions[onto.b] - model.positions[onto.a]);
        dab.angle = static_cast<float>(std::atan2(dot(tip, cross(model.normal(dab.triangle), along)), dot(tip, along)));
        const float stretch = static_cast<float>(before / std::max(model.stretch(dab.triangle), 1e-6));
        dab.width *= stretch;
        dab.height *= stretch;
        dab.lift *= stretch;
    }
    SurfaceStroke out = stroke;
    if (part != stroke.part)
    {
        if (dabs.size() != stroke.dabs.size())
            // It goes on to what the copy has none of; that stays.
            return stroke;
        for (SurfaceDab& dab : dabs)
        {
            const uint32_t on = model.triangles[dab.triangle].part;
            dab.triangle = dab.triangle - model.parts[on].firstTriangle + model.parts[on - part + stroke.part].firstTriangle;
        }
    }
    out.dabs = std::move(dabs);
    return out;
}

// Files --------------------------------------------------------------------

std::string encodePainting(const std::vector<SurfaceStroke>& strokes, size_t triangles, const std::string& modelPath)
{
    const bool lit = std::any_of(strokes.begin(), strokes.end(), [](const SurfaceStroke& stroke) {
        return !stroke.hidden && (stroke.light != SurfaceStroke::Light::Any || stroke.drawing != 0);
    });
    std::string out(kMark, sizeof(kMark));
    if (lit)
        out.back() = kLitMark;
    put(out, static_cast<uint32_t>(modelPath.size()));
    out += modelPath;
    put(out, static_cast<uint32_t>(triangles));
    uint32_t count = 0;
    size_t bytes = 0;
    for (const SurfaceStroke& stroke : strokes)
    {
        count += !stroke.hidden;
        bytes += stroke.hidden ? 0 : 48 + stroke.dabs.size() * sizeof(SurfaceDab);
    }
    out.reserve(out.size() + 4 + bytes);
    put(out, count);
    for (const SurfaceStroke& stroke : strokes)
    {
        if (stroke.hidden)
            continue;
        put(out, stroke.color);
        put(out, stroke.opacity);
        put(out, static_cast<uint32_t>(stroke.bristles));
        put(out, stroke.seed);
        put(out, stroke.grain);
        put(out, stroke.haze);
        put(out, stroke.facing);
        put(out, static_cast<uint32_t>(stroke.standing));
        if (lit)
        {
            put(out, static_cast<uint32_t>(stroke.light));
            put(out, stroke.drawing);
        }
        put(out, static_cast<uint32_t>(stroke.dabs.size()));
        for (const SurfaceDab& dab : stroke.dabs)
            put(out, dab);
    }
    return out;
}

bool decodePainting(std::string_view bytes, const Model& model, std::vector<SurfaceStroke>& strokes, std::string& error)
{
    Reader reader{bytes};
    std::string modelPath;
    bool lit = false;
    if (!readHead(reader, modelPath, error, &lit))
        return false;
    if (reader.take<uint32_t>() != model.triangles.size())
    {
        error = "The painting is on another model, or the model has changed.";
        return false;
    }
    const uint32_t count = reader.take<uint32_t>();
    std::vector<SurfaceStroke> read;
    for (uint32_t i = 0; i < count && reader.good; ++i)
    {
        SurfaceStroke stroke;
        stroke.color = reader.take<Color>();
        stroke.opacity = reader.take<float>();
        const uint32_t bristles = reader.take<uint32_t>();
        stroke.seed = reader.take<uint32_t>();
        stroke.grain = reader.take<float>();
        stroke.haze = reader.take<float>();
        stroke.facing = reader.take<float>();
        stroke.standing = reader.take<uint32_t>() != 0;
        const uint32_t light = lit ? reader.take<uint32_t>() : 0;
        stroke.light = static_cast<SurfaceStroke::Light>(std::min(light, 2u));
        stroke.drawing = lit ? reader.take<uint32_t>() : 0;
        const uint32_t dabs = reader.take<uint32_t>();
        std::vector<SurfaceDab> taken;
        bool sound = reader.good && dabs > 0 && dabs <= (bytes.size() - reader.at) / sizeof(SurfaceDab) && bristles <= 15;
        for (const float v : {stroke.color.r, stroke.color.g, stroke.color.b, stroke.opacity, stroke.grain, stroke.haze, stroke.facing})
            sound = sound && std::isfinite(v);
        if (sound)
            taken.reserve(dabs);
        for (uint32_t k = 0; sound && k < dabs; ++k)
        {
            const SurfaceDab dab = reader.take<SurfaceDab>();
            sound = dab.triangle < model.triangles.size();
            for (const float v : {dab.u, dab.v, dab.lift, dab.width, dab.height, dab.angle})
                sound = sound && std::isfinite(v);
            taken.push_back(dab);
        }
        if (!sound)
        {
            reader.good = false;
            break;
        }
        stroke.bristles = static_cast<int>(bristles);
        stroke.dabs = std::move(taken);
        stroke.part = model.triangles[stroke.dabs.front().triangle].part;
        read.push_back(std::move(stroke));
    }
    if (!reader.good)
    {
        error = "The painting is damaged.";
        return false;
    }
    strokes = std::move(read);
    return true;
}

std::string encodeModel(const Model& model, const std::vector<std::string>* names)
{
    // Of a copy that shares its paint, only which it is like: the rest is all
    // there is, in one run, or else what each of the others has.
    struct Run
    {
        uint32_t part = 0, parts = 0, point = 0, points = 0, triangle = 0, triangles = 0;
        /// How far on its numbers are from what they are in the file.
        uint32_t pointOn = 0, triangleOn = 0;
    };
    std::vector<Run> runs;
    Run all;
    if (!model.hasCopies())
    {
        runs.push_back({0, static_cast<uint32_t>(model.parts.size()), 0, static_cast<uint32_t>(model.atRest().size()), 0,
            static_cast<uint32_t>(model.triangles.size())});
        all = runs.front();
    }
    else
    {
        for (const Item& item : model.items)
        {
            if (item.like >= 0 || item.partCount == 0)
                continue;
            Run run{item.firstPart, item.partCount, item.firstPosition, item.positionCount, model.parts[item.firstPart].firstTriangle};
            for (uint32_t p = 0; p < item.partCount; ++p)
                run.triangles += model.parts[item.firstPart + p].triangleCount;
            run.pointOn = run.point - all.points;
            run.triangleOn = run.triangle - all.triangles;
            all.parts += run.parts;
            all.points += run.points;
            all.triangles += run.triangles;
            runs.push_back(run);
        }
    }
    std::string out(kModelMark, sizeof(kModelMark));
    const bool cut = std::any_of(model.materials.begin(), model.materials.end(), [](const Material& material) { return material.cutoff > 0.0f; });
    const bool alike = cut || model.hasCopies();
    if (alike)
        out.back() = cut ? kCutMark : kCopiesMark;
    const auto name = [&out](const std::string& text) {
        put(out, static_cast<uint32_t>(text.size()));
        out += text;
    };
    for (const uint32_t count : {all.points, all.triangles, all.parts, static_cast<uint32_t>(model.materials.size())})
        put(out, count);
    for (const Material& material : model.materials)
    {
        name(material.name);
        put(out, material.color);
    }
    for (const Run& run : runs)
    {
        for (uint32_t p = run.part; p < run.part + run.parts; ++p)
        {
            name(model.parts[p].name);
            put(out, model.parts[p].firstTriangle - run.triangleOn);
            put(out, model.parts[p].triangleCount);
        }
    }
    for (const Run& run : runs)
    {
        for (uint32_t i = run.point; i < run.point + run.points; ++i)
        {
            const Vec3& p = model.atRest()[i];
            for (const double v : {p.x, p.y, p.z})
                put(out, static_cast<float>(v));
        }
    }
    for (const Run& run : runs)
    {
        for (uint32_t i = run.triangle; i < run.triangle + run.triangles; ++i)
        {
            const Triangle& t = model.triangles[i];
            for (const uint32_t v : {t.a - run.pointOn, t.b - run.pointOn, t.c - run.pointOn, t.material})
                put(out, v);
        }
    }
    uint32_t nextPart = 0;
    uint32_t nextPoint = 0;
    put(out, static_cast<uint32_t>(model.items.size()));
    for (const Item& item : model.items)
    {
        // Not a look at the model's when others are given: it may be
        // getting a new one just now.
        name(names ? names->at(static_cast<size_t>(&item - model.items.data())) : item.name);
        const bool whole = item.like < 0;
        for (const uint32_t v : {nextPart, whole ? item.partCount : 0, nextPoint, whole ? item.positionCount : 0})
            put(out, v);
        nextPart += whole ? item.partCount : 0;
        nextPoint += whole ? item.positionCount : 0;
        const Placement& home = item.home;
        for (const double v : {item.unit, home.at.x, home.at.y, home.at.z, home.turn, home.tilt, home.lean, home.scale, home.start,
                 home.speed})
            put(out, v);
        put(out, static_cast<int32_t>(home.clip));
        put(out, static_cast<uint32_t>((home.shown ? 1 : 0) | (home.loop ? 2 : 0) | (item.rig && whole ? 4 : 0)));
        if (alike)
            put(out, item.like);
        if (item.rig && whole)
            putRig(out, *item.rig);
    }
    // What is on its surface.
    put(out, static_cast<uint32_t>(model.images.size()));
    for (const auto& image : model.images)
        putAll(out, image->file);
    for (const Material& material : model.materials)
    {
        put(out, material.image);
        put(out, material.across);
        put(out, material.down);
        if (cut)
            put(out, material.cutoff);
    }
    const auto onPoints = [&](const auto& values, size_t each) {
        put(out, static_cast<uint32_t>(values.empty() ? 0 : all.points * each));
        for (const Run& run : runs)
            if (!values.empty())
                out.append(reinterpret_cast<const char*>(values.data() + run.point * each), run.points * each * sizeof(values[0]));
    };
    onPoints(model.spots, 2);
    onPoints(model.tints, 1);
    return out;
}

namespace {

/// Gives the copies in a model just read the points and objects of what they
/// are like, as they had. False when that would be more than can be.
bool fillCopies(Model& read)
{
    uint64_t points = 0;
    uint64_t triangles = 0;
    std::vector<uint32_t> has(read.items.size(), 0);
    for (size_t i = 0; i < read.items.size(); ++i)
    {
        const Item& item = read.items[i];
        for (uint32_t p = 0; item.like < 0 && p < item.partCount; ++p)
            has[i] += read.parts[item.firstPart + p].triangleCount;
    }
    for (size_t i = 0; i < read.items.size(); ++i)
    {
        const Item& item = read.items[i];
        const size_t from = item.like < 0 ? i : static_cast<size_t>(item.like);
        points += read.items[from].positionCount;
        triangles += has[from];
    }
    constexpr uint64_t kMost = uint64_t(1) << 28;
    if (points > kMost || triangles > kMost)
        return false;
    Model all;
    all.materials = std::move(read.materials);
    all.images = std::move(read.images);
    all.positions.reserve(points);
    all.triangles.reserve(triangles);
    for (Item item : read.items)
    {
        const Item& from = item.like < 0 ? item : read.items[static_cast<size_t>(item.like)];
        const uint32_t firstPart = static_cast<uint32_t>(all.parts.size());
        const uint32_t firstPosition = static_cast<uint32_t>(all.positions.size());
        const auto take = [&](auto& to, const auto& values, size_t each) {
            if (!values.empty())
                to.insert(to.end(), values.begin() + static_cast<std::ptrdiff_t>(from.firstPosition * each),
                    values.begin() + static_cast<std::ptrdiff_t>((from.firstPosition + size_t(from.positionCount)) * each));
        };
        take(all.positions, read.positions, 1);
        take(all.spots, read.spots, 2);
        take(all.tints, read.tints, 1);
        for (uint32_t p = from.firstPart; p < from.firstPart + from.partCount; ++p)
        {
            const Part& part = read.parts[p];
            const uint32_t number = static_cast<uint32_t>(all.parts.size());
            all.parts.push_back({part.name, static_cast<uint32_t>(all.triangles.size()), part.triangleCount, {}, {}, {}});
            for (uint32_t t = part.firstTriangle; t < part.firstTriangle + part.triangleCount; ++t)
            {
                const Triangle& one = read.triangles[t];
                const uint32_t on = firstPosition - from.firstPosition;
                all.triangles.push_back({one.a + on, one.b + on, one.c + on, one.material, number});
            }
        }
        const uint32_t partCount = from.partCount;
        const uint32_t positionCount = from.positionCount;
        item.rig = from.rig;
        item.firstPart = firstPart;
        item.partCount = partCount;
        item.firstPosition = firstPosition;
        item.positionCount = positionCount;
        all.items.push_back(std::move(item));
    }
    read = std::move(all);
    return true;
}

} // namespace

bool decodeModel(std::string_view bytes, Model& model, std::string& error)
{
    Reader reader{bytes};
    char mark[8];
    for (char& c : mark)
        c = reader.take<char>();
    // Version 1 had one item that stood still, and 2 no pictures. Only one
    // with copies that share their paint is 4.
    const bool cut = mark[7] == kCutMark;
    const bool copied = cut || mark[7] == kCopiesMark;
    const bool pictured = copied || mark[7] == kModelMark[7];
    const bool several = pictured || mark[7] == '2';
    bool sound = reader.good && std::memcmp(mark, kModelMark, sizeof(mark) - 1) == 0 && (several || mark[7] == '1');
    if (!sound && reader.good && std::memcmp(mark, kModelMark, sizeof(mark) - 1) == 0 && mark[7] > kCutMark && mark[7] <= '9')
    {
        error = "This 3D scene was made with a newer version of Phoenix.";
        return false;
    }
    const uint32_t points = reader.take<uint32_t>();
    const uint32_t triangles = reader.take<uint32_t>();
    const uint32_t parts = reader.take<uint32_t>();
    const uint32_t materials = reader.take<uint32_t>();
    // No more of anything than the bytes could hold, before room is made.
    sound = sound && reader.good && points <= bytes.size() / 12 && triangles <= bytes.size() / 16 && parts <= bytes.size() / 12
        && materials <= bytes.size() / 16;
    const auto name = [&] {
        const uint32_t length = reader.take<uint32_t>();
        if (!reader.good || length > bytes.size() - reader.at)
        {
            reader.good = false;
            return std::string();
        }
        std::string text(bytes.substr(reader.at, length));
        reader.at += length;
        return text;
    };
    Model read;
    for (uint32_t i = 0; sound && reader.good && i < materials; ++i)
    {
        Material material;
        material.name = name();
        material.color = reader.take<Color>();
        read.materials.push_back(std::move(material));
    }
    for (uint32_t i = 0; sound && reader.good && i < parts; ++i)
    {
        Part part;
        part.name = name();
        part.firstTriangle = reader.take<uint32_t>();
        part.triangleCount = reader.take<uint32_t>();
        sound = part.firstTriangle <= triangles && part.triangleCount <= triangles - part.firstTriangle;
        read.parts.push_back(std::move(part));
    }
    if (sound && reader.good)
    {
        read.positions.reserve(points);
        read.triangles.reserve(triangles);
    }
    for (uint32_t i = 0; sound && reader.good && i < points; ++i)
    {
        const float x = reader.take<float>();
        const float y = reader.take<float>();
        const float z = reader.take<float>();
        sound = std::isfinite(x) && std::isfinite(y) && std::isfinite(z);
        read.positions.push_back({x, y, z});
    }
    for (uint32_t i = 0; sound && reader.good && i < triangles; ++i)
    {
        Triangle t;
        t.a = reader.take<uint32_t>();
        t.b = reader.take<uint32_t>();
        t.c = reader.take<uint32_t>();
        t.material = reader.take<uint32_t>();
        t.part = UINT32_MAX;
        sound = t.a < points && t.b < points && t.c < points && t.material < materials;
        read.triangles.push_back(t);
    }
    if (sound && reader.good)
    {
        for (uint32_t i = 0; i < parts; ++i)
            for (uint32_t k = 0; k < read.parts[i].triangleCount; ++k)
                read.triangles[read.parts[i].firstTriangle + k].part = i;
        // Every triangle belongs to an object.
        for (const Triangle& t : read.triangles)
            sound = sound && t.part != UINT32_MAX;
    }
    const uint32_t items = sound && several ? reader.take<uint32_t>() : 0;
    // One after another, they hold every object and point there is.
    uint32_t nextPart = 0;
    uint32_t nextPoint = 0;
    for (uint32_t i = 0; sound && reader.good && i < items; ++i)
    {
        Item item;
        item.name = name();
        for (uint32_t* const v : {&item.firstPart, &item.partCount, &item.firstPosition, &item.positionCount})
            *v = reader.take<uint32_t>();
        Placement& home = item.home;
        for (double* const v : {&item.unit, &home.at.x, &home.at.y, &home.at.z, &home.turn, &home.tilt, &home.lean, &home.scale,
                 &home.start, &home.speed})
        {
            *v = reader.take<double>();
            sound = sound && std::isfinite(*v);
        }
        home.clip = reader.take<int32_t>();
        const uint32_t traits = reader.take<uint32_t>();
        home.shown = traits & 1;
        home.loop = traits & 2;
        if (copied)
        {
            item.like = reader.take<int32_t>();
            sound = sound && item.like >= -1 && item.like < static_cast<int32_t>(items)
                && (item.like < 0 || (item.partCount == 0 && item.positionCount == 0));
        }
        sound = sound && reader.good && item.firstPart == nextPart && item.partCount <= parts - nextPart
            && item.firstPosition == nextPoint && item.positionCount <= points - nextPoint;
        nextPart += item.partCount;
        nextPoint += item.positionCount;
        // Its objects are made of its own points.
        for (uint32_t p = item.firstPart; sound && p < nextPart; ++p)
            for (uint32_t t = read.parts[p].firstTriangle; t < read.parts[p].firstTriangle + read.parts[p].triangleCount; ++t)
                for (const uint32_t corner : {read.triangles[t].a, read.triangles[t].b, read.triangles[t].c})
                    sound = sound && corner >= item.firstPosition && corner < nextPoint;
        if (sound && traits & 4)
        {
            auto rig = std::make_shared<Rig>();
            sound = takeRig(reader, *rig) && rig->pointCount() == item.positionCount;
            item.rig = std::move(rig);
        }
        read.items.push_back(std::move(item));
    }
    for (const Item& item : read.items)
        if (sound && reader.good && item.like >= 0)
            sound = read.items[static_cast<size_t>(item.like)].like < 0 && read.items[static_cast<size_t>(item.like)].partCount > 0;
    if (several && (items == 0 || nextPart != parts || nextPoint != points))
        sound = false;
    if (sound && reader.good && pictured)
    {
        std::vector<std::vector<uint8_t>> files(takeCount(reader, 4));
        for (std::vector<uint8_t>& file : files)
            takeAll(reader, file);
        for (Material& material : read.materials)
        {
            material.image = reader.take<int32_t>();
            material.across = reader.take<Wrap>();
            material.down = reader.take<Wrap>();
            material.cutoff = cut ? reader.take<float>() : 0.0f;
            sound = sound && material.cutoff >= 0.0f && material.cutoff <= 1.0f;
            sound = sound && material.image >= -1 && material.image < static_cast<int32_t>(files.size()) && material.across <= Wrap::Mirror
                && material.down <= Wrap::Mirror;
        }
        takeAll(reader, read.spots);
        takeAll(reader, read.tints);
        sound = sound && reader.good && (read.spots.empty() || read.spots.size() == size_t(points) * 2)
            && (read.tints.empty() || read.tints.size() == points)
            && std::all_of(read.spots.begin(), read.spots.end(), [](float v) { return std::isfinite(v); });
        read.images.resize(sound ? files.size() : 0);
        fla::parallelFor(read.images.size(), 1, [&](size_t from, size_t to) {
            for (size_t i = from; i < to; ++i)
                read.images[i] = readImage(std::move(files[i]));
        });
    }
    if (sound && reader.good && copied)
        sound = fillCopies(read);
    if (!sound || !reader.good || triangles == 0)
    {
        error = "The 3D model is damaged.";
        return false;
    }
    read.prepare();
    model = std::move(read);
    return true;
}

bool Painting::save(const std::string& path, const std::string& modelPath, std::string& error)
{
    finish();
    const std::string out = encodePainting(*_strokes, _model->triangles.size(), modelPath);
    // Beside it first, so that a failure leaves the last one whole.
    const std::filesystem::path to = std::filesystem::u8path(path);
    std::filesystem::path beside = to;
    beside += ".part";
    std::error_code failed;
    bool written = false;
    {
        std::ofstream file(beside, std::ios::binary);
        file.write(out.data(), static_cast<std::streamsize>(out.size()));
        file.close();
        written = !file.fail();
    }
    if (written)
        std::filesystem::rename(beside, to, failed);
    if (!written || failed)
    {
        std::error_code ignored;
        std::filesystem::remove(beside, ignored);
        error = "The painting can't be written there.";
        return false;
    }
    _savedAt = _done;
    return true;
}

bool Painting::modelOf(const std::string& path, std::string& modelPath, std::string& error)
{
    std::string bytes;
    if (!readAll(path, bytes, error))
        return false;
    Reader reader{bytes};
    return readHead(reader, modelPath, error);
}

bool Painting::open(const std::string& path, std::string& error)
{
    std::string bytes;
    std::vector<SurfaceStroke> strokes;
    if (!readAll(path, bytes, error) || !decodePainting(bytes, *_model, strokes, error))
        return false;
    finish();
    _strokes = std::make_shared<std::vector<SurfaceStroke>>(std::move(strokes));
    _steps.clear();
    _done = _savedAt = 0;
    return true;
}

} // namespace painted3d
