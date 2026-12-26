#pragma once

#include "painted3d.h"

namespace painted3d {

/// \a model as it was made: its points at rest, and nothing hidden, moved or
/// bent. Triangles and objects have the same numbers.
Model asMade(const Model& model);

/// Which way strokes would run on each triangle of \a part of a model as it
/// was made: along its curves, as down a trunk, and level where it has none
/// to follow. A line has no front, so the opposite way is the same.
std::vector<Vec3> curvesOf(const Model& still, uint32_t part);

struct FillOptions
{
    /// How many there are of them; with 1 they cover it nearly everywhere.
    double density = 1.0;
    uint32_t seed = 1;
    /// They take the model's own color where they are.
    bool modelColor = false;
    /// No more than this many.
    size_t most = 12000;
};

/// Strokes like \a examples all over \a part of the model, on which those
/// are, and none on them: each like one of them, bent over the surface, and
/// at the same angle to its curves.
std::vector<SurfaceStroke> filledLike(const Model& model, const std::vector<SurfaceStroke>& examples, uint32_t part,
    const FillOptions& options);

/// Strokes painted on \a from as they lie on \a to, an edited version of
/// that model: each dab where it was, or on the nearest place there is by
/// then. Objects go by their names, and where one is gone its paint goes to
/// whatever is nearest. What has nothing near is left out; \a lost says how
/// many strokes went that way altogether, and \a of which each was.
std::vector<SurfaceStroke> repainted(const Model& from, const Model& to, const std::vector<SurfaceStroke>& strokes, size_t* lost = nullptr,
    std::vector<size_t>* of = nullptr);

} // namespace painted3d
