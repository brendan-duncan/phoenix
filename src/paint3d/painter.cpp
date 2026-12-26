#include "painter.h"

#include <algorithm>
#include <chrono>

namespace painted3d {

namespace {

class CpuPainter : public Painter
{
public:
    CpuPainter(const Model& model, const std::vector<SurfaceStroke>& strokes)
        : _model(model)
        , _strokes(strokes)
    {}

    bool change(const std::vector<SurfaceStroke>& strokes, size_t first, std::string&) override
    {
        first = std::min({first, _strokes.size(), strokes.size()});
        _strokes.resize(first);
        _strokes.insert(_strokes.end(), strokes.begin() + static_cast<std::ptrdiff_t>(first), strokes.end());
        return true;
    }
    void posed(const std::vector<SurfaceStroke>&) override {}
    void hide(size_t stroke, bool hidden) override
    {
        if (stroke < _strokes.size())
            _strokes[stroke].hidden = hidden;
    }
    Picture render(const Camera& camera, const RenderSettings& settings, const Color* paper, const PictureOptions& options,
        std::string& error, PictureStats* stats) override
    {
        if (camera.width < 1 || camera.height < 1)
        {
            error = "The picture has no size.";
            return {};
        }
        const auto started = std::chrono::steady_clock::now();
        Picture picture = rasterize(painted3d::render(_model, _strokes, camera, settings), camera.width, camera.height);
        for (size_t i = 0; i < picture.rgba.size(); i += 4)
        {
            const int alpha = picture.rgba[i + 3];
            for (size_t k = 0; k < 3; ++k)
                picture.rgba[i + k] = static_cast<uint8_t>((picture.rgba[i + k] * alpha + 127) / 255);
        }
        // What is under the paint, where it shows: the model, and the paper
        // under that. The model at twice the size, so its edges are smooth.
        Camera twice = camera;
        twice.width *= 2;
        twice.height *= 2;
        const bool shown = options.guide != Guide::None || options.wire;
        Picture model = shown ? guidePicture(_model, twice, options.guide, settings, options.wire ? 2.0 : 0.0) : Picture();
        for (size_t i = 0; options.guide == Guide::None && i < model.rgba.size(); i += 4)
            for (size_t k = 0; k < 3; ++k)
                model.rgba[i + k] = static_cast<uint8_t>((model.rgba[i + k] * model.rgba[i + 3] + 127) / 255);
        const float sheet[3] = {paper ? paper->r : 0.0f, paper ? paper->g : 0.0f, paper ? paper->b : 0.0f};
        for (size_t i = 0; (paper || shown) && i < picture.rgba.size(); i += 4)
        {
            const int rest = 255 - picture.rgba[i + 3];
            if (rest == 0)
                continue;
            int under[4] = {};
            if (shown)
            {
                const size_t row = i / 4 / camera.width * 2 * twice.width;
                const size_t corner = (row + i / 4 % camera.width * 2) * 4;
                for (const size_t at : {corner, corner + 4, corner + twice.width * size_t(4), corner + twice.width * size_t(4) + 4})
                    for (size_t k = 0; k < 4; ++k)
                        under[k] += model.rgba[at + k];
            }
            // In quarters of a step until here.
            for (size_t k = 0; k < 4; ++k)
            {
                const float bare = paper ? (k < 3 ? sheet[k] : 1.0f) * static_cast<float>(1020 - under[3]) : 0.0f;
                const float all = (static_cast<float>(under[k]) + bare) * 0.25f;
                picture.rgba[i + k] = static_cast<uint8_t>(std::min(255.0f, picture.rgba[i + k] + all * static_cast<float>(rest) / 255.0f + 0.5f));
            }
        }
        if (stats)
        {
            *stats = {};
            stats->drawMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        }
        return picture;
    }
    std::string device() const override { return "Processor"; }

private:
    const Model& _model;
    std::vector<SurfaceStroke> _strokes;
};

} // namespace

std::unique_ptr<Painter> makeCpuPainter(const Model& model, const std::vector<SurfaceStroke>& strokes)
{
    return std::make_unique<CpuPainter>(model, strokes);
}

} // namespace painted3d
