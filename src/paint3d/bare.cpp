#include "bare.h"

#include "../util/parallel.h"

#include <algorithm>
#include <cmath>

namespace painted3d {

void BareSpots::look(const Camera& camera, const Picture& paint)
{
    if (paint.width != camera.width || paint.height != camera.height)
        return;
    std::vector<float> depths;
    const std::vector<uint32_t> faces = facesSeen(*_model, camera, depths);
    const CameraAxes axes = cameraAxes(camera);
    const double pixel = std::tan(camera.fov * 3.14159265358979 / 360.0) / (camera.height * 0.5);
    for (int y = 0; y < camera.height && !full(); ++y)
    {
        for (int x = 0; x < camera.width; ++x)
        {
            const size_t i = static_cast<size_t>(y) * camera.width + x;
            if (!faces[i] || paint.rgba[i * 4 + 3] >= 128)
                continue;
            const uint32_t face = faces[i] - 1;
            const double depth = 1.0 / depths[i];
            const Vec3 ray = axes.forward + axes.right * ((x + 0.5 - camera.width * 0.5) * pixel) + axes.down * ((y + 0.5 - camera.height * 0.5) * pixel);
            SurfaceDab dab;
            _model->anchor(dab, face, camera.eye + ray * depth);
            dab.lift = 0.0f;
            const double stretch = std::max(_model->stretch(face), 1e-9);
            // As large as a pixel is there, in steps, so that the same place
            // is known again from the next picture. At a slant it is longer.
            const double size = depth * pixel / stretch;
            const int level = static_cast<int>(std::ceil(std::log2(size)));
            const double cell = std::exp2(level);
            const Triangle& t = _model->triangles[face];
            const std::vector<Vec3>& rest = _model->atRest();
            const Vec3 at = rest[t.a] + (rest[t.b] - rest[t.a]) * dab.u + (rest[t.c] - rest[t.a]) * dab.v;
            uint64_t key = (static_cast<uint64_t>(t.part) << 8) ^ static_cast<uint64_t>(level + 64);
            for (const double v : {at.x, at.y, at.z})
                key = (key ^ static_cast<uint64_t>(static_cast<int64_t>(std::floor(v / cell)))) * 0x9E3779B97F4A7C15ull;
            if (!_taken.insert(key ^ (key >> 29)).second)
                continue;
            dab.width = dab.height = static_cast<float>(cell * 1.5);
            _marks.push_back(dab);
        }
    }
}

std::vector<SurfaceStroke> BareSpots::marks(const Color& color) const
{
    std::vector<SurfaceStroke> strokes(_marks.size());
    for (size_t i = 0; i < _marks.size(); ++i)
    {
        strokes[i].dabs.push_back(_marks[i]);
        strokes[i].color = color;
        strokes[i].part = _model->triangles[_marks[i].triangle].part;
        strokes[i].haze = 0.0f;
    }
    return strokes;
}

void BareSpots::cover(const Model& model, const std::vector<SurfaceStroke>& painted, std::vector<SurfaceStroke>& marks)
{
    struct Sweep
    {
        Vec3 from;
        Vec3 to;
        double radius = 0.0;
    };
    std::vector<Sweep> sweeps;
    Bounds all;
    for (const SurfaceStroke& stroke : painted)
    {
        for (size_t i = 0; i < stroke.dabs.size(); ++i)
        {
            const SurfaceDab& a = stroke.dabs[i];
            const SurfaceDab& b = stroke.dabs[std::min(i + 1, stroke.dabs.size() - 1)];
            const double radius = 0.5 * std::max(a.width, b.width) * model.stretch(a.triangle);
            sweeps.push_back({model.at(a), model.at(b), radius});
            for (const Vec3& p : {sweeps.back().from, sweeps.back().to})
            {
                all.add(p - Vec3{radius, radius, radius});
                all.add(p + Vec3{radius, radius, radius});
            }
        }
    }
    std::vector<uint8_t> covered(marks.size(), 0);
    fla::parallelFor(marks.size(), 1024, [&](size_t from, size_t to) {
        for (size_t i = from; i < to; ++i)
        {
            const Vec3 at = model.at(marks[i].dabs[0]);
            if (all.nearest(at) > 0.0)
                continue;
            covered[i] = std::any_of(sweeps.begin(), sweeps.end(), [&](const Sweep& sweep) {
                const Vec3 way = sweep.to - sweep.from;
                const double whole = dot(way, way);
                const double t = whole > 0.0 ? std::clamp(dot(at - sweep.from, way) / whole, 0.0, 1.0) : 0.0;
                return length(at - sweep.from - way * t) < sweep.radius;
            });
        }
    });
    size_t kept = 0;
    for (size_t i = 0; i < marks.size(); ++i)
        if (!covered[i])
        {
            if (kept != i)
                marks[kept] = std::move(marks[i]);
            ++kept;
        }
    marks.resize(kept);
}

} // namespace painted3d
