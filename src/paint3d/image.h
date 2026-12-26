#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace painted3d {

struct Color
{
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;

    bool operator==(const Color&) const = default;
};

/// How a picture goes on past its edges.
enum class Wrap : uint8_t
{
    Repeat,
    Clamp,
    Mirror
};

/// A picture on a model's surface.
struct Image
{
    struct Level
    {
        int width = 0;
        int height = 0;
        /// Red, green, blue and alpha, a byte each.
        std::vector<uint8_t> rgba;
    };

    /// The file it came in, PNG or JPEG, which is what is kept.
    std::vector<uint8_t> file;
    /// The picture, then each half the size of the one before, down to one
    /// pixel. None when the file can't be read.
    std::vector<Level> levels;

    /// The color at a place, \a u across and \a v down from 0 to 1, out of
    /// the level nearest to \a level.
    /// How solid it is there goes to \a alpha.
    Color at(double u, double v, Wrap across, Wrap down, double level = 0.0, float* alpha = nullptr) const;
};

/// Never null: an image that can't be read has no levels.
std::shared_ptr<const Image> readImage(std::vector<uint8_t> file);

/// Reads the kinds of picture this can't by itself, which is all but PNG:
/// the size and the pixels as in a Level. Set once, before any model is
/// read, as models may be read on any thread.
using ImageReader = std::function<bool(const std::vector<uint8_t>& file, int& width, int& height, std::vector<uint8_t>& rgba)>;
void setImageReader(ImageReader reader);

} // namespace painted3d
