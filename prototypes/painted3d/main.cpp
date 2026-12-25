#include "../../src/paint3d/painted3d.h"
#ifdef PHOENIX_GPU
#include "../../src/gpu/gpu_painter.h"
#endif
#include "../../src/data/document.h"
#include "../../src/data/frame.h"
#include "../../src/data/layer.h"
#include "../../src/data/timeline.h"
#include "../../src/edit/scene3d.h"
#include "../../src/edit/timeline_edit.h"
#include "../../src/phx/phx_document.h"
#include "village.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <deque>
#include <fstream>
#include <future>
#include <string>
#include <vector>

/// Renders the painted village's fly-through as numbered PNG pictures:
///
///     painted3d <village.glb> <out folder> [--size 1280x720] [--fps 24]
///         [--frame N] [--density 1] [--guide] [--svg] [--turntable]
///         [--gpu] [--fine] [--compare] [--time]
///
/// --pick X,Y says which stroke shows at a pixel, for finding out why.
/// --frame draws that frame (from 0) alone, or several given more than once, --guide adds the unpainted model beside
/// each, and --svg writes each frame's shapes as a vector file too.
/// --turntable circles the village instead of flying through it.
/// --gpu draws with the graphics card, and --fine then smooths the edges
/// further; --compare draws both ways and says how far apart they are.
/// --phx saves the painted scene and its camera as a Phoenix document instead.
/// --time saves no pictures, so that saving them does not slow the drawing.
namespace {

const painted3d::Color kPaper{0.42f, 0.38f, 0.36f};

/// The village as a document: a 3D scene on a layer, its camera keyed twice
/// a second along the flight.
bool savePhx(const painted3d::Model& model, const std::vector<painted3d::SurfaceStroke>& strokes, const std::string& path, int width,
    int height, double fps, std::string& error)
{
    using namespace fla;
    Document document(nullptr);
    document.width = width;
    document.height = height;
    document.frameRate = fps;
    // The paper of the pictures, for where there is no paint.
    for (int i = 0; i < 3; ++i)
        document.backgroundColor[i] = static_cast<uint8_t>(std::lround((i == 0 ? kPaper.r : i == 1 ? kPaper.g : kPaper.b) * 255.0f));
    auto* timeline = new Timeline(&document);
    timeline->name = "Scene 1";
    document.timelines.push_back(timeline);
    const scene3d::ScenePtr scene = scene3d::make(document, model, strokes, error);
    if (!scene)
        return false;
    scene3d::AddSceneCommand(&document, scene).redo();
    const int frames = static_cast<int>(painted3d::villageFlightLength() * fps) + 1;
    Layer* layer = scene3d::newSceneLayer(*timeline, *scene, frames);
    layer->name = "Village";
    scene3d::setAir(layer->extraAttributes, painted3d::villageAir());
    timeline->layers.push_back(layer);
    const std::vector<painted3d::CameraKey> flight = painted3d::villageFlight();
    const int step = std::max(1, static_cast<int>(fps / 2.0));
    scene3d::Shot last;
    for (int at = 0; at < frames; at += step)
    {
        const painted3d::Camera camera = painted3d::cameraAt(flight, at / fps, width, height);
        const painted3d::Vec3 away = camera.eye - camera.target;
        painted3d::Orbit orbit;
        orbit.target = camera.target;
        orbit.distance = painted3d::length(away);
        orbit.turn = std::atan2(away.x, away.z) * 180.0 / 3.14159265358979;
        orbit.rise = std::asin(away.y / orbit.distance) * 180.0 / 3.14159265358979;
        orbit.fov = camera.fov;
        last = last.from(orbit);
        last.roll = camera.roll;
        Frame* key = timeline::insertKeyframe(*layer, at, false);
        scene3d::setShot(key->extraAttributes, last);
        key->tweenType = TweenType::Motion;
    }
    return phx::save(document, path, {}, error);
}

} // namespace

int main(int argc, char** argv)
{
    using namespace painted3d;
    std::string modelPath;
    std::string folder;
    int width = 1280;
    int height = 720;
    double fps = 24.0;
    double density = 1.0;
    std::vector<int> only;
    bool guide = false;
    bool svg = false;
    bool turntable = false;
    bool gpu = false;
    bool fine = false;
    bool compare = false;
    bool timing = false;
    std::vector<std::pair<int, int>> picks;
    std::string phx;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        const char* value = i + 1 < argc ? argv[i + 1] : "";
        if (arg == "--size" && std::sscanf(value, "%dx%d", &width, &height) == 2)
            ++i;
        else if (arg == "--fps")
            fps = std::atof(value), ++i;
        else if (arg == "--density")
            density = std::atof(value), ++i;
        else if (arg == "--frame")
            only.push_back(std::atoi(value)), ++i;
        else if (arg == "--guide")
            guide = true;
        else if (arg == "--pick")
        {
            std::pair<int, int> at;
            if (std::sscanf(value, "%d,%d", &at.first, &at.second) == 2)
                picks.push_back(at);
            ++i;
        }
        else if (arg == "--phx")
            phx = value, ++i;
        else if (arg == "--svg")
            svg = true;
        else if (arg == "--turntable")
            turntable = true;
        else if (arg == "--gpu")
            gpu = true;
        else if (arg == "--fine")
            fine = true;
        else if (arg == "--compare")
            compare = true;
        else if (arg == "--time")
            timing = true;
        else if (modelPath.empty())
            modelPath = arg;
        else
            folder = arg;
    }
    if ((folder.empty() && phx.empty()) || width < 16 || height < 16 || width > 16384 || height > 16384 || !(fps > 0.0) || !(density > 0.0))
    {
        std::printf("painted3d <model.glb> <out folder> [--size WxH] [--fps N] [--frame N] [--density N] [--guide] [--svg] [--turntable] [--gpu] [--fine] [--compare] [--time] [--phx <file>]\n");
        return 2;
    }

    const auto clock = [] { return std::chrono::steady_clock::now(); };
    const auto ms = [&](auto since) { return std::chrono::duration<double, std::milli>(clock() - since).count(); };
    Model model;
    std::string error;
    if (!loadGltf(modelPath, model, error))
    {
        std::printf("%s\n", error.c_str());
        return 1;
    }
    if (!folder.empty())
        std::filesystem::create_directories(folder);
    auto since = clock();
    VillagePaint paintSettings;
    paintSettings.density = density;
    const std::vector<SurfaceStroke> strokes = paintVillage(model, paintSettings);
    size_t dabs = 0;
    for (const SurfaceStroke& stroke : strokes)
        dabs += stroke.dabs.size();
    std::printf("%zu objects, %zu triangles; painted %zu strokes (%zu dabs, %zu MB) in %.1f s\n", model.parts.size(),
        model.triangles.size(), strokes.size(), dabs, (dabs * sizeof(SurfaceDab) + strokes.size() * sizeof(SurfaceStroke)) >> 20,
        ms(since) / 1000.0);

    if (!phx.empty())
    {
        since = clock();
        if (!savePhx(model, strokes, phx, width, height, fps, error))
        {
            std::printf("%s\n", error.c_str());
            return 1;
        }
        std::printf("Saved in %.1f s\n", ms(since) / 1000.0);
        return 0;
    }
    gpu = gpu || compare;
#ifdef PHOENIX_GPU
    std::unique_ptr<GpuPainter> painter;
    if (gpu)
    {
        since = clock();
        painter = GpuPainter::make(model, strokes, error);
        if (!painter)
        {
            std::printf("%s\n", error.c_str());
            return 1;
        }
        std::printf("%s: %zu MB, ready in %.1f s\n", painter->device().c_str(), painter->megabytes(), ms(since) / 1000.0);
    }
#else
    if (gpu)
    {
        std::printf("This was built without WebGPU.\n");
        return 1;
    }
#endif

    const std::vector<CameraKey> flight = villageFlight();
    const double seconds = turntable ? 12.0 : villageFlightLength();
    const int frames = static_cast<int>(seconds * fps) + 1;
    const Color paper = kPaper;
    double total = 0.0;
    double worst = 0.0;
    std::vector<double> times;
    int drawn = 0;
    // Pictures are packed and written while the next ones are drawn.
    std::deque<std::future<bool>> writing;
    bool written = true;
    for (int frame = 0; frame < frames; ++frame)
    {
        if (!only.empty() && std::find(only.begin(), only.end(), frame) == only.end())
            continue;
        const double time = frame / fps;
        Camera camera = cameraAt(flight, time, width, height);
        if (turntable)
        {
            const double turn = 2.0 * 3.14159265358979323846 * time / seconds;
            camera = Camera();
            camera.width = width;
            camera.height = height;
            camera.eye = {70.0 * std::cos(turn), 30.0, 70.0 * std::sin(turn)};
            camera.target = {0.0, 2.0, -4.0};
        }
        RenderStats stats;
        std::vector<PaintedShape> shapes;
        Picture picture;
        double project = 0.0;
        double fill = 0.0;
        if (!gpu || compare || svg)
        {
            since = clock();
            shapes = render(model, strokes, camera, villageAir(), &stats);
            project = ms(since);
            since = clock();
            picture = rasterize(shapes, width, height, &paper);
            fill = ms(since);
        }
        const bool say = !only.empty() || frame % 24 == 0;
#ifdef PHOENIX_GPU
        if (painter)
        {
            PictureStats gpuStats;
            Picture fast = painter->render(camera, villageAir(), &paper, {fine, Guide::None}, error, &gpuStats);
            if (fast.rgba.empty())
            {
                std::printf("%s\n", error.c_str());
                return 1;
            }
            if (gpuStats.dropped > 0)
                std::printf("frame %d: no room for %u pieces\n", frame + 1, gpuStats.dropped);
            if (say)
                std::printf("frame %d, GPU: %u wide pieces, %u thin; prepared in %.1f ms, drawn in %.1f ms, read back in %.1f ms\n",
                    frame + 1, gpuStats.wide, gpuStats.thin, gpuStats.prepareMs, gpuStats.drawMs, gpuStats.readMs);
            if (compare)
            {
                size_t apart = 0;
                double sum = 0.0;
                for (size_t i = 0; i < fast.rgba.size(); i += 4)
                {
                    int most = 0;
                    for (size_t k = 0; k < 3; ++k)
                        most = std::max(most, std::abs(fast.rgba[i + k] - picture.rgba[i + k]));
                    sum += most;
                    apart += most > 40;
                }
                const double pixels = static_cast<double>(width) * height;
                std::printf("frame %d: the two differ by %.2f of 255 on average, and by over 40 in %.2f%% of pixels\n", frame + 1,
                    sum / pixels, 100.0 * apart / pixels);
                char slow[64];
                std::snprintf(slow, sizeof(slow), "/cpu%04d.png", frame + 1);
                savePng(picture, folder + slow);
            }
            else
            {
                project = gpuStats.prepareMs + gpuStats.drawMs;
                fill = 0.0;
            }
            picture = std::move(fast);
        }
#endif
        total += project + fill;
        worst = std::max(worst, project + fill);
        times.push_back(project + fill);
        ++drawn;
        char name[64];
        std::snprintf(name, sizeof(name), "/frame%04d.png", frame + 1);
        if (!timing)
            writing.push_back(std::async(std::launch::async,
            [picture, path = folder + name] { return savePng(picture, path); }));
        while (writing.size() > 8)
        {
            written = writing.front().get() && written;
            writing.pop_front();
        }
        for (const std::pair<int, int>& at : picks)
        {
            const int found = strokeAt(model, strokes, camera, at.first + 0.5, at.second + 0.5);
            if (found < 0)
                continue;
            const SurfaceStroke& stroke = strokes[found];
            std::printf("%d,%d: stroke %d on %s, %s, %zu dabs, %.2f wide\n", at.first, at.second, found,
                model.parts[stroke.part].name.c_str(),
                model.materials[model.triangles[stroke.dabs[0].triangle].material].name.c_str(), stroke.dabs.size(),
                stroke.dabs[stroke.dabs.size() / 2].width);
        }
        if (guide)
        {
            std::snprintf(name, sizeof(name), "/guide%04d.png", frame + 1);
            savePng(guidePicture(model, camera, Guide::Materials), folder + name);
        }
        if (svg)
        {
            std::snprintf(name, sizeof(name), "/frame%04d.svg", frame + 1);
            std::ofstream(folder + name, std::ios::binary) << toSvg(shapes, width, height);
        }
        if (say && !shapes.empty())
            std::printf("frame %d: %zu strokes, %zu shapes, %zu points; depth %.0f ms, strokes %.0f ms, fill %.0f ms\n", frame + 1,
                stats.strokesDrawn, stats.shapes, stats.points, stats.depthMs, stats.strokesMs, fill);
        std::fflush(stdout);
    }
    for (std::future<bool>& one : writing)
        written = one.get() && written;
    if (!written)
    {
        std::printf("Not every picture could be written to %s\n", folder.c_str());
        return 1;
    }
    if (drawn > 0)
    {
        std::nth_element(times.begin(), times.begin() + times.size() / 2, times.end());
        std::printf("%d frames, %.1f ms each on average, %.1f ms in the middle, %.1f ms at worst (not counting writing them)\n", drawn,
            total / drawn, times[times.size() / 2], worst);
    }
    return 0;
}
