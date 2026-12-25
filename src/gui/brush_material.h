#pragma once

#include "../edit/brush_material.h"
#include "../edit/drawing_style.h"

#include <QBrush>
#include <QImage>
#include <QPainter>
#include <QPolygonF>

#include <algorithm>
#include <functional>
#include <vector>

namespace brushpaint
{

inline fla::texture::Spec texture(const fla::DrawingStyle& style)
{
    fla::texture::Spec spec{style.brushTexture,
            std::max(.01, style.brushTextureScale / 100.),
            std::clamp(style.brushTextureStrength / 100., 0., 1.),
            style.brushTextureOffsetX,
            style.brushTextureOffsetY,
            style.brushTextureRotation,
            style.brushTextureFixed};
    if (fla::material::needsProfile(spec, style.brushTexturePressure))
        spec.fixed = false;
    return spec;
}

QBrush materialBrush(const QColor& color, const fla::texture::Spec& spec, const fla::material::Profile& profile,
                     const QImage& library = {});

QBrush tiledBrush(const QColor& color, const fla::texture::Spec& spec, const QImage& tile);

QImage bitmapTip(const fla::DrawingStyle& style, const QColor& color, const fla::BrushDab& dab,
                 const QImage& stamp, const QBrush& grain);

/// One stamp of the bitmap brush's tip: where the tip's image goes, the
/// pixels it can touch and how strongly it paints.
struct Imprint
{
    QTransform onto;
    QRect box;
    double alpha = 1.0;
};

/// Whether stamps add up where they overlap (flow below full, or by
/// pressure) rather than each pixel keeping the strongest.
bool buildsUp(const fla::DrawingStyle& style);

/// \a stamps as imprints of a \a tip that size, by \a toPixels. \a mirrored
/// turns the tip over, for a copy across a mirror axis.
void addImprints(std::vector<Imprint>& to, const fla::DrawingStyle& style, const std::vector<fla::BrushDab>& stamps,
                 const QTransform& toPixels, const QSize& tip, bool mirrored);

/// Presses \a imprints of \a tip into \a layer, its rows shared out across
/// cores.
void press(QImage& layer, const std::vector<Imprint>& imprints, const QImage& tip, bool buildUp);

/// \a body for bands of \a rows, each on a view of that part of \a image,
/// with the band's place in it. No two bands share a pixel.
void eachBand(QImage& image, const QRect& rows, const std::function<void(QImage&, const QRect&)>& body);

/// The \a dirty part of \a shown made again: \a coverage with \a brush laid
/// over it by \a mode, SourceIn for the brush's paint in the coverage or
/// DestinationIn for the coverage's paint through the brush.
void layOver(QImage& shown, const QImage& coverage, const QRect& dirty, const QTransform& toPixels,
             const QBrush& brush, QPainter::CompositionMode mode, bool smooth);

QImage bitmapLayer(const fla::DrawingStyle& style, const std::vector<fla::BrushDab>& dabs, const QPolygonF& loop,
                   const std::vector<QTransform>& copies, const QTransform& toPixels, const QRect& dirty,
                   const QImage& tip, const QBrush& paper);

} // namespace brushpaint
