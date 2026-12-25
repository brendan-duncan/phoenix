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
        // What is under the paint, where it shows.
        const Picture clay = options.guide ? guidePicture(_model, camera) : Picture();
        if (paper || options.guide)
        {
            const float sheet[3] = {paper ? paper->r : 0.0f, paper ? paper->g : 0.0f, paper ? paper->b : 0.0f};
            for (size_t i = 0; i < picture.rgba.size(); i += 4)
            {
                const int rest = 255 - picture.rgba[i + 3];
                const bool model = options.guide && clay.rgba[i + 3] > 0;
                if (rest == 0 || (!model && !paper))
                    continue;
                for (size_t k = 0; k < 3; ++k)
                {
                    const int under = model ? clay.rgba[i + k] : static_cast<int>(sheet[k] * 255.0f + 0.5f);
                    picture.rgba[i + k] = static_cast<uint8_t>(std::min(255, picture.rgba[i + k] + (under * rest + 127) / 255));
                }
                picture.rgba[i + 3] = 255;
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
