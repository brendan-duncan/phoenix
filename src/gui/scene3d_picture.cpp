#include "scene3d_picture.h"

#ifdef PHOENIX_GPU
#include "../gpu/gpu_painter.h"
#endif

#include <QApplication>
#include <QWidget>

namespace scene3d_picture {

namespace {

int epochs = 0;

/// Whether there may yet be a graphics card to draw with.
bool waiting()
{
#if defined(PHOENIX_GPU) && defined(__EMSCRIPTEN__)
    static const bool listening = [] {
        painted3d::GpuPainter::whenChanged([] {
            ++epochs;
            for (QWidget* widget : QApplication::allWidgets())
                widget->update();
        });
        return true;
    }();
    Q_UNUSED(listening);
    return painted3d::GpuPainter::pending();
#else
    return false;
#endif
}

} // namespace

int epoch()
{
    return epochs;
}

void readImages()
{
    painted3d::setImageReader([](const std::vector<uint8_t>& file, int& width, int& height, std::vector<uint8_t>& rgba) {
        QImage image;
        if (!image.loadFromData(file.data(), static_cast<int>(file.size())))
            return false;
        image = image.convertToFormat(QImage::Format_RGBA8888);
        width = image.width();
        height = image.height();
        rgba.clear();
        for (int y = 0; y < height; ++y)
            rgba.insert(rgba.end(), image.constScanLine(y), image.constScanLine(y) + static_cast<std::ptrdiff_t>(width) * 4);
        return true;
    });
}

painted3d::Painter& painter(fla::scene3d::Scene& scene)
{
    const std::vector<painted3d::SurfaceStroke>& strokes = scene.painting.strokes();
    std::string error;
    const bool wait = waiting();
    if (scene.standIn && !wait)
        scene.painter.reset();
    scene.standIn = wait;
    if (scene.painter && scene.unseen < SIZE_MAX && !scene.painter->change(strokes, scene.unseen, error))
    {
        qWarning("3D scene: %s", error.c_str());
        scene.painter = painted3d::makeCpuPainter(*scene.model, strokes);
    }
#ifdef PHOENIX_GPU
    if (!scene.painter && !wait)
    {
        scene.painter = painted3d::GpuPainter::make(*scene.model, strokes, error);
        if (!scene.painter)
            qWarning("3D scene: %s", error.c_str());
    }
#endif
    if (!scene.painter)
        scene.painter = painted3d::makeCpuPainter(*scene.model, strokes);
    scene.unseen = SIZE_MAX;
    scene.painter->posed(strokes);
    return *scene.painter;
}

QImage draw(fla::scene3d::Scene& scene, const painted3d::Pose& pose, const painted3d::Camera& camera, const painted3d::RenderSettings& air,
    const painted3d::PictureOptions& options, const painted3d::Color* paper, painted3d::PictureStats* stats)
{
    // Soon there in a browser, and drawn again then; the processor could take
    // longer than that. What is exported can't wait.
    if (!options.fine && waiting())
        return QImage();
    std::string error;
    scene.model->pose(pose);
    auto picture = std::make_unique<painted3d::Picture>(painter(scene).render(camera, air, paper, options, error, stats));
    if (picture->rgba.empty())
    {
        // The graphics card was lost, or has no room for one this large.
        qWarning("3D scene: %s", error.c_str());
        scene.painter = painted3d::makeCpuPainter(*scene.model, scene.painting.strokes());
        *picture = scene.painter->render(camera, air, paper, options, error, stats);
        if (picture->rgba.empty())
            return QImage();
    }
    const int width = picture->width;
    const int height = picture->height;
    painted3d::Picture* held = picture.release();
    return QImage(held->rgba.data(), width, height, width * 4, QImage::Format_RGBA8888_Premultiplied,
        [](void* kept) { delete static_cast<painted3d::Picture*>(kept); }, held);
}

} // namespace scene3d_picture
