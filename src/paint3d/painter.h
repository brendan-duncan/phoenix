#pragma once

#include "painted3d.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace painted3d {

struct PictureStats
{
    /// Getting the frame ready and drawing it.
    double prepareMs = 0.0;
    double drawMs = 0.0;
    /// Copying it back from a graphics card.
    double readMs = 0.0;
    /// Pieces of stroke a graphics card drew, wide ones and thin ones, and
    /// those there was no room for: 0 unless something is wrong.
    uint32_t wide = 0;
    uint32_t thin = 0;
    uint32_t dropped = 0;
};

struct PictureOptions
{
    /// Smoother edges, for a picture that is kept.
    bool fine = false;
    /// The model itself, under the paint.
    Guide guide = Guide::None;
    /// The edges of its triangles, over the guide and under the paint.
    bool wire = false;
};

/// Draws one painting again and again. It has the strokes from when it is
/// made, and hears only of those that change.
class Painter
{
public:
    virtual ~Painter() = default;

    /// Takes the strokes from \a first on again, those before being as they
    /// were. False, with \a error said, when there is no room for them.
    virtual bool change(const std::vector<SurfaceStroke>& strokes, size_t first, std::string& error) = 0;
    /// Takes in that the model stands otherwise than when it last drew.
    /// \a strokes are those it has.
    virtual void posed(const std::vector<SurfaceStroke>& strokes) = 0;
    /// Leaves out a stroke, or brings it back, without the rest of it.
    virtual void hide(size_t stroke, bool hidden) = 0;
    /// The strokes over \a paper, or over nothing when it is null, the
    /// colors then multiplied by their alpha. Empty, with \a error said,
    /// when it failed.
    virtual Picture render(const Camera& camera, const RenderSettings& settings, const Color* paper, const PictureOptions& options,
        std::string& error, PictureStats* stats = nullptr) = 0;
    /// What it draws with.
    virtual std::string device() const = 0;
};

/// Draws without a graphics card. \a model is only read here and has to
/// outlive it.
std::unique_ptr<Painter> makeCpuPainter(const Model& model, const std::vector<SurfaceStroke>& strokes);

} // namespace painted3d
