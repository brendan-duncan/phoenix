// The lines drawn along the edges of a 3D scene's models with a brush.

#include "scene3d.h"

#include "brush_library.h"

#include "../data/document.h"
#include "../paint3d/lines.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <map>
#include <mutex>

namespace fla::scene3d {

namespace {

struct Brush
{
    PaintBrushDefinition definition;
    std::shared_ptr<const PaintBrushArt> art;
};

/// The brush with a guid: one of Phoenix's own, or the document's.
Brush brushOf(const Document& document, const std::string& guid)
{
    if (guid.empty())
        return {};
    if (const BrushLibraryEntry* own = findInBrushLibrary(phoenixBrushes(), guid))
    {
        static std::mutex mutex;
        static std::map<std::string, std::shared_ptr<const PaintBrushArt>> arts;
        const std::lock_guard<std::mutex> lock(mutex);
        std::shared_ptr<const PaintBrushArt>& art = arts[guid];
        if (!art)
            art = std::make_shared<const PaintBrushArt>(paintBrushArt(own->definition));
        return {own->definition, art};
    }
    if (const std::shared_ptr<const PaintBrushLibrary> library = paintBrushesOf(document))
        for (const PaintBrushDefinition& definition : library->definitions)
            if (definition.guid() == guid)
                return {definition, library->art(definition.index)};
    return {};
}

/// A plain pen's line, pressed less at its ends.
PaintBrushArt::Piece penned(const std::vector<Point>& points, double width, const PaintBrushArt::Color& color)
{
    std::vector<BrushDab> dabs;
    const double last = static_cast<double>(points.size() - 1);
    // Over so many points, however long the line.
    const double taper = std::min(last * 0.35, 12.0);
    for (size_t i = 0; i < points.size(); ++i)
    {
        const double in = std::clamp(std::min<double>(i, last - i) / std::max(taper, 1e-9), 0.0, 1.0);
        BrushDab dab;
        dab.x = points[i].x;
        dab.y = points[i].y;
        dab.width = dab.height = width * (0.3 + 0.7 * in * (2.0 - in));
        dabs.push_back(dab);
    }
    PaintBrushArt::Piece piece;
    piece.color = color;
    for (const std::vector<Point>& hull : BrushStroke::sweep(BrushStroke::reduceDabs(dabs, 0.08), 1.0))
    {
        piece.rings.emplace_back();
        for (const Point& p : hull)
            piece.rings.back().push_back({p.x, p.y});
    }
    return piece;
}

} // namespace

std::vector<PaintBrushArt::Piece> drawLines(const Document& document, Scene& scene, const painted3d::Camera& camera, const LineStyle& style,
    const painted3d::RenderSettings& settings)
{
    if (!style.any() || style.width * settings.thickness <= 0.0)
        return {};
    const painted3d::Model& model = *scene.model;
    if (scene.edgesOf != scene.model)
    {
        scene.edges.clear();
        for (const painted3d::Item& item : model.items)
            scene.edges.push_back(painted3d::edgesOf(model, item));
        scene.edgesOf = scene.model;
    }
    painted3d::LineOptions options;
    options.outlines = style.outlines;
    options.creases = style.creases;
    options.without = style.without;
    const double width = style.width * settings.thickness * (camera.wholeHeight > 0 ? camera.wholeHeight : camera.height) / std::max(1, document.height);
    options.shortest = std::max(6.0, width * 1.5);
    const std::vector<painted3d::ModelLine> lines = painted3d::linesSeen(model, scene.edges, camera, painted3d::depthBuffer(model, camera), options, settings);
    const Brush brush = brushOf(document, style.brush);
    const bool plain = !brush.art || brush.art->pieces.empty();
    std::vector<PaintBrushArt::Piece> pieces;
    for (const painted3d::ModelLine& line : lines)
    {
        painted3d::Color color = style.color;
        if (settings.hazeHalf > 0.0)
        {
            const float far = static_cast<float>(1.0 - std::pow(0.5, line.depth / settings.hazeHalf));
            color.r += (settings.haze.r - color.r) * far;
            color.g += (settings.haze.g - color.g) * far;
            color.b += (settings.haze.b - color.b) * far;
        }
        const auto byte = [](float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
        const PaintBrushArt::Color ink{byte(color.r), byte(color.g), byte(color.b), 255};
        if (plain)
        {
            pieces.push_back(penned(line.points, width, ink));
            continue;
        }
        std::vector<PaintBrushArt::Point> along;
        for (const Point& p : line.points)
            along.push_back({p.x, p.y});
        std::vector<PaintBrushArt::Piece> laid = layPaintBrush(brush.definition, *brush.art, along, false, width, ink);
        std::move(laid.begin(), laid.end(), std::back_inserter(pieces));
    }
    return pieces;
}

} // namespace fla::scene3d
