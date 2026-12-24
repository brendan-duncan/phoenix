#pragma once

#include "../edit/brush_material.h"
#include "../edit/drawing_style.h"

#include <QBrush>
#include <QImage>
#include <QPolygonF>

#include <algorithm>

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

QImage bitmapLayer(const fla::DrawingStyle& style, const std::vector<fla::BrushDab>& dabs, const QPolygonF& loop,
                   const std::vector<QTransform>& copies, const QTransform& toPixels, const QRect& dirty,
                   const QImage& tip, const QBrush& paper);

} // namespace brushpaint
