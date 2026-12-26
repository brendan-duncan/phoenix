#include "scene3d_picture.h"

#ifdef PHOENIX_GPU
#include "../gpu/gpu_device.h"
#include "../gpu/gpu_painter.h"
#endif
#include "coloring_engine.h"

#include <QApplication>
#include <QPaintEngine>
#include <QPainter>
#include <QWidget>

namespace scene3d_picture {

namespace {

int epochs = 0;

#ifdef PHOENIX_GPU
/// The stage's device, so that pictures of scenes can go straight onto it.
/// Null when there is none, or it failed: scenes then have their own.
GpuDevice* sharedDevice()
{
    return GpuDevice::broken() ? nullptr : GpuDevice::get();
}
#endif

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
    if (GpuDevice::pending())
    {
        static bool asked = false;
        if (!asked)
        {
            asked = true;
            GpuDevice::whenReady([](bool) {
                ++epochs;
                for (QWidget* widget : QApplication::allWidgets())
                    widget->update();
            });
        }
        return true;
    }
    return !sharedDevice() && painted3d::GpuPainter::pending();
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
#ifdef PHOENIX_GPU
    if (GpuDevice::broken() && scene.painter)
        if (const auto* card = dynamic_cast<painted3d::GpuPainter*>(scene.painter.get()); card && card->shares())
            scene.painter.reset();
#endif
    scene.standIn = wait;
    if (scene.painter && scene.unseen < SIZE_MAX && !scene.painter->change(strokes, scene.unseen, error))
    {
        qWarning("3D scene: %s", error.c_str());
        scene.painter = painted3d::makeCpuPainter(*scene.model, strokes);
    }
#ifdef PHOENIX_GPU
    if (!scene.painter && !wait)
    {
        painted3d::GpuPainter::On on;
        if (GpuDevice* device = sharedDevice())
            on = {device->instance(), device->device(), device->description().toStdString()};
        scene.painter = painted3d::GpuPainter::make(*scene.model, strokes, error, on.device ? &on : nullptr);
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

int Shown::width() const
{
#ifdef PHOENIX_GPU
    if (card)
        return card->width;
#endif
    return image.width();
}

int Shown::height() const
{
#ifdef PHOENIX_GPU
    if (card)
        return card->height;
#endif
    return image.height();
}

bool onCard(const QPainter& painter, fla::scene3d::Scene& scene)
{
#ifdef PHOENIX_GPU
    const auto* engine = dynamic_cast<ColoringEngine*>(painter.paintEngine());
    if (!engine || !engine->textureDevice() || waiting())
        return false;
    const auto* card = dynamic_cast<painted3d::GpuPainter*>(&scene3d_picture::painter(scene));
    return card && card->card() == engine->textureDevice();
#else
    Q_UNUSED(painter);
    Q_UNUSED(scene);
    return false;
#endif
}

Shown show(fla::scene3d::Scene& scene, const painted3d::Pose& pose, const painted3d::Camera& camera, const painted3d::RenderSettings& air,
    const painted3d::PictureOptions& options, bool card)
{
#ifdef PHOENIX_GPU
    if (card)
    {
        scene.model->pose(pose);
        std::string error;
        if (auto* gpu = dynamic_cast<painted3d::GpuPainter*>(&painter(scene)))
            if (std::shared_ptr<painted3d::CardPicture> made = gpu->renderOnCard(camera, air, options, error))
                return {{}, std::move(made)};
        if (!error.empty())
            qWarning("3D scene: %s", error.c_str());
    }
#else
    Q_UNUSED(card);
#endif
    return {draw(scene, pose, camera, air, options), nullptr};
}

Lines linesOf(const fla::Document& document, fla::scene3d::Scene& scene, const painted3d::Pose& pose, const painted3d::Camera& camera,
    const fla::scene3d::LineStyle& style, const painted3d::RenderSettings& settings)
{
    if (!style.any())
        return {};
    scene.model->pose(pose);
    Lines lines;
    for (const fla::PaintBrushArt::Piece& piece : fla::scene3d::drawLines(document, scene, camera, style, settings))
    {
        QPainterPath path;
        path.setFillRule(piece.evenOdd ? Qt::OddEvenFill : Qt::WindingFill);
        for (const auto& ring : piece.rings)
        {
            QPolygonF outline;
            outline.reserve(static_cast<qsizetype>(ring.size()));
            for (const fla::PaintBrushArt::Point& p : ring)
                outline << QPointF(p.x, p.y);
            path.addPolygon(outline);
            path.closeSubpath();
        }
        lines.emplace_back(path, QColor(piece.color[0], piece.color[1], piece.color[2], piece.color[3]));
    }
    return lines;
}

void put(QPainter& painter, const QRectF& rect, const Shown& shown)
{
#ifdef PHOENIX_GPU
    if (shown.card)
    {
        auto* engine = dynamic_cast<ColoringEngine*>(painter.paintEngine());
        if (!engine || !engine->lendTexture(shown.card->texture, QSize(shown.card->width, shown.card->height)))
            return;
        static const QImage stand = [] {
            QImage one(1, 1, QImage::Format_RGBA8888_Premultiplied);
            one.fill(0);
            return one;
        }();
        painter.drawImage(rect, stand);
        return;
    }
#endif
    painter.drawImage(rect, shown.image);
}

} // namespace scene3d_picture
