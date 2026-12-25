#include "painted3d.h"
#include "village.h"

#include <algorithm>
#include <chrono>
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
///
/// --pick X,Y says which stroke shows at a pixel, for finding out why.
/// --frame draws that frame (from 0) alone, or several given more than once, --guide adds the unpainted model beside
/// each, and --svg writes each frame's shapes as a vector file too.
/// --turntable circles the village instead of flying through it.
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
    std::vector<std::pair<int, int>> picks;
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
        else if (arg == "--svg")
            svg = true;
        else if (arg == "--turntable")
            turntable = true;
        else if (modelPath.empty())
            modelPath = arg;
        else
            folder = arg;
    }
    if (folder.empty() || width < 16 || height < 16 || width > 16384 || height > 16384 || !(fps > 0.0) || !(density > 0.0))
    {
        std::printf("painted3d <model.glb> <out folder> [--size WxH] [--fps N] [--frame N] [--density N] [--guide] [--svg] [--turntable]\n");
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

    const std::vector<CameraKey> flight = villageFlight();
    const double seconds = turntable ? 12.0 : villageFlightLength();
    const int frames = static_cast<int>(seconds * fps) + 1;
    const Color paper{0.42f, 0.38f, 0.36f};
    double total = 0.0;
    double worst = 0.0;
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
        since = clock();
        const std::vector<PaintedShape> shapes = render(model, strokes, camera, villageAir(), &stats);
        const double project = ms(since);
        since = clock();
        const Picture picture = rasterize(shapes, width, height, &paper);
        const double fill = ms(since);
        total += project + fill;
        worst = std::max(worst, project + fill);
        ++drawn;
        char name[64];
        std::snprintf(name, sizeof(name), "/frame%04d.png", frame + 1);
        writing.push_back(std::async(std::launch::async,
            [picture, path = folder + name] { return savePng(picture, path); }));
        while (writing.size() > 8)
        {
            written = writing.front().get() && written;
            writing.pop_front();
        }
        for (const std::pair<int, int>& at : picks)
        {
            // The last shape to cover the pixel is the one that shows.
            for (size_t k = shapes.size(); k-- > 0;)
            {
                const PaintedShape& shape = shapes[k];
                if (shape.left > at.first || shape.right < at.first || shape.top > at.second || shape.bottom < at.second
                    || rasterize({shape}, width, height).rgba[(static_cast<size_t>(at.second) * width + at.first) * 4 + 3] < 128)
                    continue;
                const SurfaceStroke& stroke = strokes[shape.stroke];
                std::printf("%d,%d: stroke %u on %s, %s, %zu dabs, %.2f wide\n", at.first, at.second, shape.stroke,
                    model.parts[stroke.part].name.c_str(),
                    model.materials[model.triangles[stroke.dabs[0].triangle].material].name.c_str(), stroke.dabs.size(),
                    stroke.dabs[stroke.dabs.size() / 2].width);
                break;
            }
        }
        if (guide)
        {
            std::snprintf(name, sizeof(name), "/guide%04d.png", frame + 1);
            savePng(guidePicture(model, camera), folder + name);
        }
        if (svg)
        {
            std::snprintf(name, sizeof(name), "/frame%04d.svg", frame + 1);
            std::ofstream(folder + name, std::ios::binary) << toSvg(shapes, width, height);
        }
        if (!only.empty() || frame % 24 == 0)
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
        std::printf("%d frames, %.0f ms each on average, %.0f ms at worst (not counting writing them)\n", drawn, total / drawn, worst);
    return 0;
}
