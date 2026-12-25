#pragma once

#include "painted3d.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace painted3d {

struct GpuStats
{
    /// Working out the object order and handing the frame over, and the
    /// graphics card's drawing it, up to when it is done.
    double prepareMs = 0.0;
    double drawMs = 0.0;
    /// Copying the picture back, which showing it on screen does without.
    double readMs = 0.0;
    /// Pieces of stroke drawn, wide ones and thin ones.
    uint32_t wide = 0;
    uint32_t thin = 0;
    /// Pieces there was no room for: 0 unless something is wrong.
    uint32_t dropped = 0;
};

struct GpuView
{
    /// Drawn at twice the size and brought down, for smoother edges.
    bool fine = false;
    /// The model, shaded as clay, under the paint.
    bool guide = false;
};

/// Draws painted strokes with WebGPU. The strokes are handed to the graphics
/// card once, and again only where they change; each frame sends it only the camera and the order of the
/// objects. The same steps as render() and rasterize(), but the strokes are
/// never made into outlines, so there is nothing to simplify differently
/// from one frame to the next.
class GpuPainter
{
public:
    /// Null, with \a error said, when there is no graphics card to use or it
    /// can't hold the painting. \a model and \a strokes are only read here.
    static std::unique_ptr<GpuPainter> make(const Model& model, const std::vector<SurfaceStroke>& strokes, std::string& error);
    ~GpuPainter();

    /// Hands over the strokes from \a first on again, those before being as
    /// they were. False, with \a error said, when there is no room for them.
    bool change(const std::vector<SurfaceStroke>& strokes, size_t first, std::string& error);
    /// Leaves out a stroke, or brings it back, without handing it over again.
    void hide(size_t stroke, bool hidden);

    /// The strokes over \a paper. Empty, with \a error said, when the
    /// graphics card failed.
    Picture render(const Camera& camera, const RenderSettings& settings, const Color& paper, const GpuView& view, std::string& error,
        GpuStats* stats = nullptr);

    /// The graphics card, and the memory the painting takes on it in MB.
    std::string device() const;
    size_t megabytes() const;

private:
    struct State;
    GpuPainter();
    std::unique_ptr<State> _state;
};

} // namespace painted3d
