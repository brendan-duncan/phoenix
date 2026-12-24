#pragma once

#include "brush_stroke.h"
#include "brush_texture.h"

namespace fla::material
{

struct Grade
{
    const char* name;
    double size;
    double softness;
    double stretch;
};

const std::vector<Grade>& grades();
const Grade* grade(const std::string& name);
constexpr const char* kBristles = "Dry Bristle";

// The outline stays ordinary vector geometry. This profile describes the
// paint inside it, in the shape's local coordinates. Symmetry copies have
// equal numbers of dabs and start their own paths.
struct Profile
{
    std::vector<BrushDab> dabs;
    size_t count = 0;
    bool pressure = false;
    bool fill = false;
};

bool needsProfile(const texture::Spec& spec, bool pressure);
void set(DOMElement& shape, const Profile& path);
// Borrowed until the shape's attributes change. Empty if no profile is stored.
const std::string& encoded(const DOMElement& shape);
Profile of(const DOMElement& shape);

// One bounded, non-square coverage image, shared by the canvas and XFL.
struct Mask
{
    int width = 0, height = 0;
    double x = 0, y = 0, step = 1;
    std::vector<uint8_t> alpha;
};

Mask render(const Profile& path, const texture::Spec& spec, const texture::Tile& grain);

// Re-space filtered dabs by distance in document units, interpolating
// between them even when drawing at a low screen magnification.
std::vector<BrushDab> stamps(const BrushDab* dabs, size_t count, double spacing);

} // namespace fla::material
