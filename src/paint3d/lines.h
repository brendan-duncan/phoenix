#pragma once

#include "edges.h"
#include "painted3d.h"

#include <vector>

namespace painted3d {

/// A line along the edges of a model, as it is seen in a picture.
struct ModelLine
{
    /// A few pixels apart, in the picture's.
    std::vector<fla::Point> points;
    /// How far off it is, about, and a number that stays with it.
    double depth = 0.0;
    uint32_t seed = 0;
};

struct LineOptions
{
    /// Round the models, where a face turned to the camera meets one turned
    /// away, and where a surface ends.
    bool outlines = true;
    /// Where faces meet at an angle.
    bool creases = true;
    /// Lines shorter than this in the picture are left out.
    double shortest = 6.0;
    /// The items that have none.
    std::vector<size_t> without;
};

/// The lines of a model with \a edges, those of each of its items, that are
/// not behind anything: \a depths is depthBuffer() for the same camera. Takes
/// of \a settings how far lines stray, how much of each is drawn and what
/// is near enough.
std::vector<ModelLine> linesSeen(const Model& model, const std::vector<ModelEdges>& edges, const Camera& camera,
    const std::vector<float>& depths, const LineOptions& options, const RenderSettings& settings);

} // namespace painted3d
