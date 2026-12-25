#include "brush_material.h"

#include "../util/parallel.h"

#include <QPainter>
#include <QRadialGradient>

#include <cmath>

namespace brushpaint
{

QBrush materialBrush(const QColor& color, const fla::texture::Spec& spec, const fla::material::Profile& profile,
                     const QImage& library)
{
    fla::texture::Tile tile;
    if (library.isNull())
        tile = fla::texture::builtInTile(spec.name);
    else
    {
        tile.size = std::min(library.width(), library.height());
        tile.coverage.reserve(size_t(tile.size) * tile.size);
        for (int y = 0; y < tile.size; ++y)
            tile.coverage.insert(tile.coverage.end(), library.constScanLine(y),
                                 library.constScanLine(y) + tile.size);
    }
    const auto mask = fla::material::render(profile, spec, tile);
    if (mask.alpha.empty())
        return {};
    QImage paint(mask.width, mask.height, QImage::Format_ARGB32_Premultiplied);
    if (paint.isNull())
        return {};
    QRgb palette[256];
    for (int a = 0; a < 256; ++a)
        palette[a] =
            qPremultiply(qRgba(color.red(), color.green(), color.blue(), (color.alpha() * a + 127) / 255));
    for (int y = 0; y < mask.height; ++y)
    {
        auto* line = reinterpret_cast<QRgb*>(paint.scanLine(y));
        for (int x = 0; x < mask.width; ++x)
            line[x] = palette[mask.alpha[size_t(y) * mask.width + x]];
    }
    QBrush brush(paint);
    QTransform placement;
    placement.translate(mask.x, mask.y);
    placement.scale(mask.step, mask.step);
    brush.setTransform(placement);
    return brush;
}

QBrush tiledBrush(const QColor& color, const fla::texture::Spec& spec, const QImage& tile)
{
    if (tile.isNull())
        return QBrush(color);
    // The color, its alpha taken down where the grain is light.
    QImage paint(tile.size(), QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < tile.height(); ++y)
    {
        const uchar* from = tile.constScanLine(y);
        QRgb* to = reinterpret_cast<QRgb*>(paint.scanLine(y));
        for (int x = 0; x < tile.width(); ++x)
        {
            const double cover = 1.0 - spec.strength + spec.strength * from[x] / 255.0;
            const int a = static_cast<int>(std::lround(color.alpha() * cover));
            to[x] = qPremultiply(qRgba(color.red(), color.green(), color.blue(), a));
        }
    }
    QBrush brush(paint);
    QTransform placed;
    placed.translate(spec.offsetX, spec.offsetY);
    placed.rotate(spec.rotation);
    placed.scale(spec.scale, spec.scale);
    brush.setTransform(placed);
    return brush;
}

QImage bitmapTip(const fla::DrawingStyle& style, const QColor& color, const fla::BrushDab& dab,
                 const QImage& stamp, const QBrush& grain)
{
    constexpr int kSize = 128;
    // Coverage first, white on clear.
    QImage coverage(kSize, kSize, QImage::Format_ARGB32_Premultiplied);
    coverage.fill(Qt::transparent);
    {
        QPainter paint(&coverage);
        paint.setRenderHint(QPainter::Antialiasing);
        paint.setRenderHint(QPainter::SmoothPixmapTransform);
        if (!stamp.isNull())
        {
            // A library bitmap: its alpha where it has one, else dark is
            // paint, as ink on paper.
            QImage source = stamp.convertToFormat(QImage::Format_ARGB32)
                                .scaled(kSize, kSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            bool transparent = false;
            for (int y = 0; y < source.height() && !transparent; ++y)
            {
                const QRgb* line = reinterpret_cast<const QRgb*>(source.constScanLine(y));
                for (int x = 0; x < source.width(); ++x)
                    transparent = transparent || qAlpha(line[x]) < 250;
            }
            for (int y = 0; y < source.height(); ++y)
            {
                QRgb* line = reinterpret_cast<QRgb*>(source.scanLine(y));
                for (int x = 0; x < source.width(); ++x)
                {
                    const int a = transparent ? qAlpha(line[x]) : 255 - qGray(line[x]);
                    line[x] = qPremultiply(qRgba(255, 255, 255, a));
                }
            }
            paint.drawImage(QPointF((kSize - source.width()) / 2.0, (kSize - source.height()) / 2.0), source);
        }
        else if (dab.shape && dab.shape->size() >= 3)
        {
            // The tip's outline, filled.
            QPolygonF ring;
            for (const fla::Point& point : *dab.shape)
                ring << QPointF((point.x + 0.5) * kSize, (point.y + 0.5) * kSize);
            paint.setPen(Qt::NoPen);
            paint.setBrush(Qt::white);
            paint.drawPolygon(ring);
        }
        else if (dab.rectangular)
        {
            paint.fillRect(QRectF(0, 0, kSize, kSize), Qt::white);
        }
        else
        {
            // The round tip: solid to where the softness begins, then falling
            // away, slowly when hard and quickly when not.
            const double softness = std::clamp(style.bitmapSoftness / 100.0, 0.0, 0.99);
            const double hardness = std::clamp(style.bitmapHardness / 100.0, 0.0, 1.0);
            const double exponent = 3.0 - 2.7 * hardness;
            QRadialGradient gradient(QPointF(kSize / 2.0, kSize / 2.0), kSize / 2.0);
            gradient.setColorAt(0.0, Qt::white);
            gradient.setColorAt(1.0 - softness, Qt::white);
            for (int k = 1; k <= 6; ++k)
            {
                const double u = k / 7.0;
                QColor shade(255, 255, 255, static_cast<int>(std::lround(255.0 * std::pow(1.0 - u, exponent))));
                gradient.setColorAt(1.0 - softness + softness * u, shade);
            }
            gradient.setColorAt(1.0, QColor(255, 255, 255, 0));
            paint.setPen(Qt::NoPen);
            // At zero softness all gradient stops coincide at the edge.
            // The transparent last stop would replace the opaque one.
            paint.setBrush(softness > 0 ? QBrush(gradient) : QBrush(Qt::white));
            paint.drawEllipse(QRectF(0, 0, kSize, kSize));
        }
        // The tip's own texture, turning with it.
        if (grain.style() != Qt::NoBrush)
        {
            paint.setCompositionMode(QPainter::CompositionMode_DestinationIn);
            paint.fillRect(QRectF(0, 0, kSize, kSize), grain);
        }
    }
    // Then the color, through the coverage.
    QImage tip(kSize, kSize, QImage::Format_ARGB32_Premultiplied);
    tip.fill(color);
    QPainter tint(&tip);
    tint.setCompositionMode(QPainter::CompositionMode_DestinationIn);
    tint.drawImage(0, 0, coverage);
    return tip;
}

void eachBand(QImage& image, const QRect& rows, const std::function<void(QImage&, const QRect&)>& body)
{
    if (rows.isEmpty())
        return;
    // Detached here, once, rather than by the threads.
    uchar* bits = image.bits();
    const qsizetype stride = image.bytesPerLine();
    fla::parallelFor(static_cast<size_t>(rows.height()), 24, [&](size_t from, size_t to) {
        const QRect band(0, rows.top() + static_cast<int>(from), image.width(), static_cast<int>(to - from));
        QImage view(bits + stride * band.top(), band.width(), band.height(), stride, image.format());
        body(view, band);
    });
}

void layOver(QImage& shown, const QImage& coverage, const QRect& dirty, const QTransform& toPixels,
             const QBrush& brush, QPainter::CompositionMode mode, bool smooth)
{
    eachBand(shown, dirty, [&](QImage& view, const QRect& band) {
        const QRect part = dirty & band;
        QPainter painter(&view);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, smooth);
        painter.translate(0, -band.top());
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.drawImage(part.topLeft(), coverage, part);
        painter.setClipRect(part);
        painter.setCompositionMode(mode);
        painter.setWorldTransform(toPixels * painter.worldTransform());
        painter.fillRect(toPixels.inverted().mapRect(QRectF(part)).adjusted(-1, -1, 1, 1), brush);
    });
}

bool buildsUp(const fla::DrawingStyle& style)
{
    return style.bitmapFlow < 99.9 || style.bitmapFlowPressure;
}

void addImprints(std::vector<Imprint>& to, const fla::DrawingStyle& style, const std::vector<fla::BrushDab>& stamps,
                 const QTransform& toPixels, const QSize& tip, bool mirrored)
{
    const double flow = std::clamp(style.bitmapFlow / 100.0, 0.01, 1.0);
    const bool buildUp = buildsUp(style);
    for (const fla::BrushDab& dab : stamps)
    {
        Imprint imprint;
        imprint.alpha = dab.opacity;
        if (style.bitmapOpacityPressure)
            imprint.alpha *= dab.pressure;
        if (buildUp)
            imprint.alpha *= flow * (style.bitmapFlowPressure ? dab.pressure : 1.0);
        if (imprint.alpha <= 0.001)
            continue;
        imprint.alpha = std::clamp(imprint.alpha, 0.0, 1.0);
        imprint.onto.translate(dab.x, dab.y);
        imprint.onto.rotateRadians(dab.angle);
        imprint.onto.scale(std::max(dab.width, 0.25) / tip.width(),
                           (mirrored ? -1.0 : 1.0) * std::max(dab.height, 0.25) / tip.height());
        imprint.onto.translate(-tip.width() / 2., -tip.height() / 2.);
        imprint.onto *= toPixels;
        // Smoothing can touch a pixel past the tip's edge.
        imprint.box = imprint.onto.mapRect(QRectF(QPointF(), QSizeF(tip))).toAlignedRect().adjusted(-1, -1, 1, 1);
        to.push_back(imprint);
    }
}

void press(QImage& layer, const std::vector<Imprint>& imprints, const QImage& tip, bool buildUp)
{
    QRect all;
    for (const Imprint& imprint : imprints)
        all |= imprint.box;
    eachBand(layer, all & layer.rect(), [&](QImage& view, const QRect& band) {
        QPainter paint;
        if (buildUp)
        {
            paint.begin(&view);
            paint.setRenderHint(QPainter::Antialiasing);
            paint.setRenderHint(QPainter::SmoothPixmapTransform);
        }
        QImage scratch;
        QPainter single;
        for (const Imprint& imprint : imprints)
        {
            const QRect box = imprint.box & band;
            if (box.isEmpty())
                continue;
            if (buildUp)
            {
                paint.setWorldTransform(imprint.onto * QTransform::fromTranslate(0, -band.top()));
                paint.setOpacity(imprint.alpha);
                paint.drawImage(QPointF(), tip);
                continue;
            }
            // Lighten blends RGB but still accumulates alpha. For a single
            // coat keep the strongest premultiplied sample at each pixel.
            // Reuse the raster painter across stamps. Restore identity and
            // full opacity before clearing the previous sample.
            if (scratch.width() < box.width() || scratch.height() < box.height())
            {
                if (single.isActive())
                    single.end();
                scratch = QImage(box.size().expandedTo(scratch.size()), layer.format());
                if (scratch.isNull() || !single.begin(&scratch))
                    return;
                single.setCompositionMode(QPainter::CompositionMode_Source);
                single.setRenderHint(QPainter::SmoothPixmapTransform);
            }
            single.resetTransform();
            single.setOpacity(1.0);
            single.fillRect(QRect(QPoint(), box.size()), Qt::transparent);
            single.setWorldTransform(imprint.onto * QTransform::fromTranslate(-box.x(), -box.y()));
            single.setOpacity(imprint.alpha);
            single.drawImage(QPointF(), tip);
            for (int y = 0; y < box.height(); ++y)
            {
                auto* dest = reinterpret_cast<QRgb*>(view.scanLine(box.y() - band.top() + y)) + box.x();
                const auto* src = reinterpret_cast<const QRgb*>(scratch.constScanLine(y));
                for (int x = 0; x < box.width(); ++x)
                    if (qAlpha(src[x]) > qAlpha(dest[x]))
                        dest[x] = src[x];
            }
        }
    });
}

QImage bitmapLayer(const fla::DrawingStyle& style, const std::vector<fla::BrushDab>& dabs, const QPolygonF& loop,
                   const std::vector<QTransform>& copies, const QTransform& toPixels, const QRect& dirty,
                   const QImage& tip, const QBrush& paper)
{
    // The stroke on its own first, so its opacity, blend and the paper's
    // grain apply to it as a whole. At full flow the dabs do not build up
    // where they overlap (each pixel keeps the strongest), so a stroke is
    // even; below it they do, as an airbrush's.
    QImage layer(dirty.size(), QImage::Format_ARGB32_Premultiplied);
    if (layer.isNull() || tip.isNull())
        return {};
    layer.fill(Qt::transparent);
    const QTransform pixels = toPixels * QTransform::fromTranslate(-dirty.x(), -dirty.y());
    // The original loop and its copies are separate islands. Never
    // connect the last dab of one to the first dab of the next.
    if (!loop.isEmpty())
    {
        QPainter paint(&layer);
        paint.setRenderHint(QPainter::Antialiasing);
        paint.setWorldTransform(pixels);
        paint.setPen(Qt::NoPen);
        paint.setBrush(QColor(style.fillColor[0], style.fillColor[1], style.fillColor[2], style.fillColor[3]));
        paint.drawPolygon(loop);
        for (const auto& copy : copies)
            paint.drawPolygon(copy.map(loop));
    }
    const size_t count = dabs.size() / (copies.size() + 1);
    // Measure from the last stamp, preserving fractional spacing through
    // turns. The vector sweep's screen-dependent samples are only guides.
    const double spacing = std::max(0.01, style.bitmapSpacing / 100.0);
    std::vector<Imprint> imprints;
    for (size_t copy = 0; count && copy <= copies.size(); ++copy)
        addImprints(imprints, style, fla::material::stamps(dabs.data() + copy * count, count, spacing), pixels,
                    tip.size(), copy > 0 && copies[copy - 1].determinant() < 0.0);
    press(layer, imprints, tip, buildsUp(style));
    if (paper.style() != Qt::NoBrush)
    {
        QPainter paint(&layer);
        paint.setRenderHint(QPainter::SmoothPixmapTransform, buildsUp(style));
        paint.setWorldTransform(pixels);
        paint.setCompositionMode(QPainter::CompositionMode_DestinationIn);
        paint.fillRect(toPixels.inverted().mapRect(QRectF(dirty)), paper);
    }
    return layer;
}

} // namespace brushpaint
