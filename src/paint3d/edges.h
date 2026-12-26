#pragma once

#include "painted3d.h"

#include <cstdint>
#include <vector>

/// Where the faces of a model meet, for what goes by its edges: snapping one
/// model to another and drawing its lines.
namespace painted3d {

struct ModelEdges
{
    static constexpr uint32_t kNone = UINT32_MAX;
    struct Edge
    {
        /// Its ends, by their numbers among the model's points.
        uint32_t a = 0;
        uint32_t b = 0;
        /// The triangles that meet in it: the second is none where the
        /// surface ends, or where more than two do.
        uint32_t one = 0;
        uint32_t other = kNone;
        /// The faces at rest meet at an angle, or the surface ends there.
        bool hard = false;
    };
    std::vector<Edge> edges;
    /// Points where hard edges end, turn or meet.
    std::vector<uint32_t> corners;
};

/// The edges of one item, points that lie in one place taken as one. A model
/// file has a point more than once where its color or its shading changes.
/// Faces that turn by more than \a degrees meet in a hard edge.
ModelEdges edgesOf(const Model& model, const Item& item, double degrees = 35.0);

} // namespace painted3d
