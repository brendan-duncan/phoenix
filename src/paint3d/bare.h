#pragma once

#include "painted3d.h"

#include <cstdint>
#include <unordered_set>
#include <vector>

namespace painted3d {

/// Finds where a model is still bare to a camera that goes past it: look() is
/// called for one picture after another of its flight, small ones will do, and
/// the places found are marked on the model's surface.
class BareSpots
{
public:
    explicit BareSpots(const Model& model)
        : _model(&model)
    {}

    /// \a paint is the paint alone as \a camera sees it, over nothing, with
    /// the model standing as it does now.
    void look(const Camera& camera, const Picture& paint);
    bool full() const { return _marks.size() >= kMost; }

    /// A spot of \a color on each place found, to draw on the same model.
    std::vector<SurfaceStroke> marks(const Color& color) const;

    /// Leaves out those of \a marks that \a painted went over.
    static void cover(const Model& model, const std::vector<SurfaceStroke>& painted, std::vector<SurfaceStroke>& marks);

private:
    /// More of them than say where to paint.
    static constexpr size_t kMost = 120000;

    const Model* _model;
    std::vector<SurfaceDab> _marks;
    std::unordered_set<uint64_t> _taken;
};

} // namespace painted3d
