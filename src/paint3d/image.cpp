#include "image.h"

#include "../play/script/bindings.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace painted3d {

namespace {

ImageReader& imageReader()
{
    static ImageReader reader;
    return reader;
}

int wrapped(int i, int size, Wrap wrap)
{
    if (wrap == Wrap::Clamp)
        return std::clamp(i, 0, size - 1);
    const int round = wrap == Wrap::Mirror ? size * 2 : size;
    i %= round;
    i += i < 0 ? round : 0;
    return i < size ? i : round - 1 - i;
}

bool readPng(const std::vector<uint8_t>& file, Image::Level& out)
{
    std::vector<uint32_t> argb;
    if (!fla::play::script::decodePng(file, out.width, out.height, argb) || out.width < 1 || out.height < 1)
        return false;
    out.rgba.resize(argb.size() * 4);
    for (size_t i = 0; i < argb.size(); ++i)
        for (int k = 0; k < 4; ++k)
            out.rgba[i * 4 + k] = static_cast<uint8_t>(argb[i] >> (k == 3 ? 24 : 16 - k * 8));
    return true;
}

Image::Level halved(const Image::Level& from)
{
    Image::Level to;
    to.width = std::max(from.width / 2, 1);
    to.height = std::max(from.height / 2, 1);
    to.rgba.resize(static_cast<size_t>(to.width) * to.height * 4);
    for (int y = 0; y < to.height; ++y)
        for (int x = 0; x < to.width; ++x)
            for (int k = 0; k < 4; ++k)
            {
                int sum = 2;
                for (const int row : {y * 2, std::min(y * 2 + 1, from.height - 1)})
                    for (const int column : {x * 2, std::min(x * 2 + 1, from.width - 1)})
                        sum += from.rgba[(static_cast<size_t>(row) * from.width + column) * 4 + k];
                to.rgba[(static_cast<size_t>(y) * to.width + x) * 4 + k] = static_cast<uint8_t>(sum / 4);
            }
    return to;
}

} // namespace

Color Image::at(double u, double v, Wrap across, Wrap down, double level, float* alpha) const
{
    if (alpha)
        *alpha = 1.0f;
    if (levels.empty() || !std::isfinite(u) || !std::isfinite(v) || std::fabs(u) > 1e5 || std::fabs(v) > 1e5)
        return {1.0f, 1.0f, 1.0f};
    const Level& from = levels[static_cast<size_t>(std::clamp(level + 0.5, 0.0, static_cast<double>(levels.size() - 1)))];
    const double x = u * from.width - 0.5;
    const double y = v * from.height - 0.5;
    const int left = static_cast<int>(std::floor(x));
    const int top = static_cast<int>(std::floor(y));
    double sum[4] = {};
    for (const int dy : {0, 1})
        for (const int dx : {0, 1})
        {
            const double share = (dx ? x - left : 1.0 - (x - left)) * (dy ? y - top : 1.0 - (y - top));
            const uint8_t* texel = &from.rgba[(static_cast<size_t>(wrapped(top + dy, from.height, down)) * from.width
                                                  + wrapped(left + dx, from.width, across))
                * 4];
            for (int k = 0; k < 4; ++k)
                sum[k] += share * texel[k] / 255.0;
        }
    if (alpha)
        *alpha = static_cast<float>(sum[3]);
    return {static_cast<float>(sum[0]), static_cast<float>(sum[1]), static_cast<float>(sum[2])};
}

std::shared_ptr<const Image> readImage(std::vector<uint8_t> file)
{
    auto image = std::make_shared<Image>();
    Image::Level whole;
    // More than anything is painted by, and as much as a graphics card takes.
    constexpr int kMost = 16384;
    const bool read = readPng(file, whole)
        || (imageReader() && imageReader()(file, whole.width, whole.height, whole.rgba) && whole.width > 0 && whole.height > 0
            && whole.rgba.size() == static_cast<size_t>(whole.width) * whole.height * 4);
    image->file = std::move(file);
    if (!read || whole.width > kMost || whole.height > kMost)
        return image;
    image->levels.push_back(std::move(whole));
    while (image->levels.back().width > 1 || image->levels.back().height > 1)
        image->levels.push_back(halved(image->levels.back()));
    return image;
}

void setImageReader(ImageReader reader)
{
    imageReader() = std::move(reader);
}

} // namespace painted3d
