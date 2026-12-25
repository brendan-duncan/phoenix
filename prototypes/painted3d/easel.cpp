#include "easel.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace painted3d {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr char kMark[8] = {'P', 'A', 'I', 'N', 'T', '3', 'D', '1'};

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
    const std::string& bytes;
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

bool readHead(Reader& reader, std::string& modelPath, std::string& error)
{
    char mark[8];
    for (char& c : mark)
        c = reader.take<char>();
    const uint32_t length = reader.take<uint32_t>();
    if (!reader.good || std::memcmp(mark, kMark, sizeof(mark)) != 0 || length > reader.bytes.size() - reader.at)
    {
        error = "This is not a painting.";
        return false;
    }
    modelPath = reader.bytes.substr(reader.at, length);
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
    for (Vec3& p : model.positions)
        p = p * (10.0 / size);
    model.prepare();
}

// Painting -----------------------------------------------------------------

Painting::Painting(const Model& model, std::vector<SurfaceStroke> strokes)
    : _model(model)
    , _strokes(std::move(strokes))
{}

bool Painting::begin(const Camera& view, const HandBrush& brush, const fla::BrushSample& sample)
{
    finish();
    _touched = _model.raycast(view.eye, rayAt(view, sample.x, sample.y), view.nearest, 1e6, -1, true);
    if (!_touched.found)
        return false;
    _painting = true;
    _start = _strokes.size();
    _view = view;
    _brush = brush;
    _pen = {sample};
    repaint();
    return true;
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
    if (_strokes.size() > _start)
    {
        Step step;
        step.added = _strokes.size() - _start;
        did(std::move(step));
    }
}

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
        options.within = static_cast<int>(_model.triangles[_touched.triangle].part);
    // Loose at the edges, and across the ground however slanted it is seen.
    options.overshoot = 0.4 * wide;
    options.jump = 1.2 * wide;
    options.jumpShare = 0.12;
    if (_brush.kind == HandBrush::Kind::Tuft)
    {
        tip.taperEnd = 80.0;
        options.liftEnd = 1.5 * wide;
    }
    std::vector<SurfaceStroke> made = paint(_model, _view, _pen, tip, options);
    _strokes.resize(_start);
    for (SurfaceStroke& stroke : made)
    {
        stroke.color = _brush.color;
        stroke.opacity = _brush.opacity;
        // By its number, so that its streaks stay as it is drawn.
        stroke.seed = static_cast<uint32_t>(_strokes.size()) * 2654435761u + 1u;
        if (_brush.kind == HandBrush::Kind::Bristle)
            stroke.bristles = 5;
        if (_brush.kind == HandBrush::Kind::Tuft)
        {
            stroke.standing = true;
            stroke.facing = 1.0f;
            // No two alike, or a bank of them would run together.
            const float tone = 0.82f + 0.36f * static_cast<float>(stroke.seed >> 24) / 255.0f;
            for (float* part : {&stroke.color.r, &stroke.color.g, &stroke.color.b})
                *part = std::min(*part * tone, 1.0f);
        }
        _strokes.push_back(std::move(stroke));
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
    const int found = strokeAt(_model, _strokes, view, x, y);
    if (found < 0 || std::find(_rubbed.begin(), _rubbed.end(), static_cast<size_t>(found)) != _rubbed.end())
        return -1;
    _rubbed.push_back(static_cast<size_t>(found));
    return found;
}

void Painting::finishErase()
{
    if (_rubbed.empty())
        return;
    for (const size_t i : _rubbed)
        _strokes[i].hidden = true;
    Step step;
    step.erased = std::move(_rubbed);
    _rubbed.clear();
    did(std::move(step));
}

bool Painting::colorAt(const Camera& view, double x, double y, Color& color) const
{
    const int stroke = strokeAt(_model, _strokes, view, x, y);
    if (stroke >= 0)
    {
        color = _strokes[stroke].color;
        return true;
    }
    const Hit hit = _model.raycast(view.eye, rayAt(view, x, y), view.nearest, 1e6, -1, true);
    if (hit.found)
        color = _model.materials[_model.triangles[hit.triangle].material].color;
    return hit.found;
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
        return _strokes.size();
    Step& step = _steps[--_done];
    size_t first = _strokes.size();
    if (step.added > 0)
    {
        first -= step.added;
        step.kept.assign(std::make_move_iterator(_strokes.begin() + first), std::make_move_iterator(_strokes.end()));
        _strokes.resize(first);
    }
    for (const size_t i : step.erased)
    {
        _strokes[i].hidden = false;
        first = std::min(first, i);
    }
    return first;
}

size_t Painting::redo()
{
    finish();
    if (!canRedo())
        return _strokes.size();
    Step& step = _steps[_done++];
    size_t first = _strokes.size();
    std::move(step.kept.begin(), step.kept.end(), std::back_inserter(_strokes));
    step.kept.clear();
    for (const size_t i : step.erased)
    {
        _strokes[i].hidden = true;
        first = std::min(first, i);
    }
    return first;
}

// Files --------------------------------------------------------------------

bool Painting::save(const std::string& path, const std::string& modelPath, std::string& error)
{
    finish();
    std::string out(kMark, sizeof(kMark));
    put(out, static_cast<uint32_t>(modelPath.size()));
    out += modelPath;
    put(out, static_cast<uint32_t>(_model.triangles.size()));
    uint32_t count = 0;
    for (const SurfaceStroke& stroke : _strokes)
        count += !stroke.hidden;
    put(out, count);
    for (const SurfaceStroke& stroke : _strokes)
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
        put(out, static_cast<uint32_t>(stroke.dabs.size()));
        for (const SurfaceDab& dab : stroke.dabs)
            put(out, dab);
    }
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
    if (!readAll(path, bytes, error))
        return false;
    Reader reader{bytes};
    std::string modelPath;
    if (!readHead(reader, modelPath, error))
        return false;
    if (reader.take<uint32_t>() != _model.triangles.size())
    {
        error = "The painting is on another model, or the model has changed.";
        return false;
    }
    const uint32_t count = reader.take<uint32_t>();
    std::vector<SurfaceStroke> strokes;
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
        const uint32_t dabs = reader.take<uint32_t>();
        bool sound = reader.good && dabs > 0 && dabs <= (bytes.size() - reader.at) / sizeof(SurfaceDab) && bristles <= 15;
        for (const float v : {stroke.color.r, stroke.color.g, stroke.color.b, stroke.opacity, stroke.grain, stroke.haze, stroke.facing})
            sound = sound && std::isfinite(v);
        for (uint32_t k = 0; sound && k < dabs; ++k)
        {
            const SurfaceDab dab = reader.take<SurfaceDab>();
            sound = dab.triangle < _model.triangles.size();
            for (const float v : {dab.u, dab.v, dab.lift, dab.width, dab.height, dab.angle})
                sound = sound && std::isfinite(v);
            stroke.dabs.push_back(dab);
        }
        if (!sound)
        {
            reader.good = false;
            break;
        }
        stroke.bristles = static_cast<int>(bristles);
        stroke.part = _model.triangles[stroke.dabs.front().triangle].part;
        strokes.push_back(std::move(stroke));
    }
    if (!reader.good)
    {
        error = "The painting is damaged.";
        return false;
    }
    finish();
    _strokes = std::move(strokes);
    _steps.clear();
    _done = _savedAt = 0;
    return true;
}

} // namespace painted3d
