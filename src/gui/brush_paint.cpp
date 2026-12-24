#include "brush_material.h"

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
    {
        QPainter paint(&layer);
        paint.setRenderHint(QPainter::Antialiasing);
        paint.setRenderHint(QPainter::SmoothPixmapTransform);
        paint.setWorldTransform(toPixels * QTransform::fromTranslate(-dirty.x(), -dirty.y()));
        paint.setPen(Qt::NoPen);
        const QColor color(style.fillColor[0], style.fillColor[1], style.fillColor[2], style.fillColor[3]);
        const double flow = std::clamp(style.bitmapFlow / 100.0, 0.01, 1.0);
        const bool buildsUp = flow < 0.999 || style.bitmapFlowPressure;
        // The original loop and its copies are separate islands. Never
        // connect the last dab of one to the first dab of the next.
        if (!loop.isEmpty())
        {
            paint.setBrush(color);
            paint.drawPolygon(loop);
            for (const auto& copy : copies)
                paint.drawPolygon(copy.map(loop));
        }
        const size_t count = dabs.size() / (copies.size() + 1);
        // Measure from the last stamp, preserving fractional spacing through
        // turns. The vector sweep's screen-dependent samples are only guides.
        const double spacing = std::max(0.01, style.bitmapSpacing / 100.0);
        const QTransform pixels = paint.worldTransform();
        if (!buildsUp)
            paint.end();
        QImage scratch;
        QPainter imprint;
        for (size_t start = 0; count && start < dabs.size(); start += count)
        {
            for (const auto& dab : fla::material::stamps(dabs.data() + start, count, spacing))
            {
                double alpha = dab.opacity;
                if (style.bitmapOpacityPressure)
                    alpha *= dab.pressure;
                if (buildsUp)
                    alpha *= flow * (style.bitmapFlowPressure ? dab.pressure : 1.0);
                if (alpha <= 0.001)
                    continue;
                QTransform stamp;
                stamp.translate(dab.x, dab.y);
                stamp.rotateRadians(dab.angle);
                stamp.scale(std::max(dab.width, 0.25) / tip.width(), std::max(dab.height, 0.25) / tip.height());
                stamp.translate(-tip.width() / 2., -tip.height() / 2.);
                stamp *= pixels;
                if (buildsUp)
                {
                    paint.setWorldTransform(stamp);
                    paint.setOpacity(std::clamp(alpha, 0.0, 1.0));
                    paint.drawImage(QPointF(), tip);
                    continue;
                }
                // Lighten blends RGB but still accumulates alpha. For a single
                // coat keep the strongest premultiplied sample at each pixel.
                const QRect box = stamp.mapRect(QRectF(tip.rect())).toAlignedRect().intersected(layer.rect());
                if (box.isEmpty())
                    continue;
                // Reuse the raster painter across stamps. Restore identity and
                // full opacity before clearing the previous sample.
                if (scratch.width() < box.width() || scratch.height() < box.height())
                {
                    if (imprint.isActive())
                        imprint.end();
                    scratch = QImage(box.size().expandedTo(scratch.size()), layer.format());
                    if (scratch.isNull() || !imprint.begin(&scratch))
                        return {};
                    imprint.setCompositionMode(QPainter::CompositionMode_Source);
                    imprint.setRenderHint(QPainter::SmoothPixmapTransform);
                }
                imprint.resetTransform();
                imprint.setOpacity(1.0);
                imprint.fillRect(QRect(QPoint(), box.size()), Qt::transparent);
                imprint.setWorldTransform(stamp * QTransform::fromTranslate(-box.x(), -box.y()));
                imprint.setOpacity(std::clamp(alpha, 0.0, 1.0));
                imprint.drawImage(QPointF(), tip);
                for (int y = 0; y < box.height(); ++y)
                {
                    auto* dest = reinterpret_cast<QRgb*>(layer.scanLine(box.y() + y)) + box.x();
                    const auto* src = reinterpret_cast<const QRgb*>(scratch.constScanLine(y));
                    for (int x = 0; x < box.width(); ++x)
                        if (qAlpha(src[x]) > qAlpha(dest[x]))
                            dest[x] = src[x];
                }
            }
        }
        if (paper.style() != Qt::NoBrush)
        {
            if (!paint.isActive())
                paint.begin(&layer);
            paint.setWorldTransform(pixels);
            paint.setOpacity(1.0);
            paint.setCompositionMode(QPainter::CompositionMode_DestinationIn);
            paint.fillRect(toPixels.inverted().mapRect(QRectF(dirty)), paper);
        }
    }
    return layer;
}

} // namespace brushpaint
