#pragma once

#include "../paint3d/painter.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace painted3d {

/// A picture that is still on the graphics card.
class CardPicture
{
public:
    CardPicture(void* texture, int width, int height);
    ~CardPicture();
    CardPicture(const CardPicture&) = delete;
    CardPicture& operator=(const CardPicture&) = delete;

    /// A WGPUTexture, its colors multiplied by their alpha.
    void* const texture;
    const int width;
    const int height;
};

/// Draws painted strokes with WebGPU. The strokes are handed to the graphics
/// card once, and again only where they change; each frame sends it only the camera and the order of the
/// objects. The same steps as render() and rasterize(), but the strokes are
/// never made into outlines, so there is nothing to simplify differently
/// from one frame to the next.
class GpuPainter : public Painter
{
public:
    /// Null, with \a error said, when there is no graphics card to use or it
    /// can't hold the painting. \a model and \a strokes are only read here.
    /// \a on is the device to use, one with room for a painting, or null for
    /// one of its own.
    struct On
    {
        /// A WGPUInstance and a WGPUDevice, and what the graphics card is called.
        void* instance = nullptr;
        void* device = nullptr;
        std::string name;
    };
    static std::unique_ptr<GpuPainter> make(const Model& model, const std::vector<SurfaceStroke>& strokes, std::string& error,
        const On* on = nullptr);
    ~GpuPainter() override;
#ifdef __EMSCRIPTEN__
    /// Whether the browser has yet to say if there is a graphics card. It is
    /// asked the first time, and until it answers there is nothing to make.
    static bool pending();
    /// Has \a changed called when it has, and when the card fails later on:
    /// what was drawn since the last picture may then be missing.
    static void whenChanged(std::function<void()> changed);
#endif

    bool change(const std::vector<SurfaceStroke>& strokes, size_t first, std::string& error) override;
    void posed(const std::vector<SurfaceStroke>& strokes) override;
    void hide(size_t stroke, bool hidden) override;
    Picture render(const Camera& camera, const RenderSettings& settings, const Color* paper, const PictureOptions& options,
        std::string& error, PictureStats* stats = nullptr) override;
    /// The same picture, over nothing, left on the graphics card for others
    /// that draw with the same device. It is not smoothed further for
    /// options.fine. Null, with \a error said, when it failed.
    std::shared_ptr<CardPicture> renderOnCard(const Camera& camera, const RenderSettings& settings, const PictureOptions& options,
        std::string& error);
    /// The WGPUDevice it draws with.
    void* card() const;
    /// Whether others draw with that device too.
    bool shares() const;
    /// The graphics card, and the memory the painting takes on it in MB.
    std::string device() const override;
    size_t megabytes() const;
    /// How many dabs to draw at one time when there are more in view. More
    /// at a time takes more memory.
    void drawAtOnce(size_t dabs);

private:
    struct State;
    GpuPainter();
    std::unique_ptr<State> _state;
};

} // namespace painted3d
