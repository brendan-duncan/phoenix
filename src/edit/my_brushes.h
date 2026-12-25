#pragma once

#include "drawing_style.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace fla {

/// My Brushes: the brushes a person keeps at hand, of every kind in one
/// list. Each names the tool it paints with and carries all of that tool's
/// settings, and can remember a color. Free of Qt.
namespace mybrushes {

/// The Paint Brush, beside the brushes brushpresets names (kFlow, kNib and
/// kInk).
constexpr const char* kPaint = "paint";

struct Brush
{
    std::string name;
    /// Which tool: brushpresets::kFlow, kNib or kInk, or kPaint.
    std::string tool;
    /// The bitmap brush, with that tool's tip; and it erasing.
    bool bitmap = false;
    bool erase = false;
    /// The color it paints in: the fill, or the Paint Brush's stroke.
    /// Without one it takes the color in use.
    bool hasColor = false;
    std::array<uint8_t, 4> color = {0, 0, 0, 255};
    /// The settings, as a brush preset's text; empty for the Paint Brush.
    std::string text;
    /// The Paint Brush's: the art or pattern brush by its guid, and how it
    /// draws.
    std::string guid;
    double weight = 1.0;
    int pencilMode = 0;
    int smoothing = 50;
    double stabilizer = 0.0;

    bool operator==(const Brush& other) const;
};

/// The brush in hand, named \a name: \a tool with its settings in \a style.
/// The colored pencils remember their color from the start.
Brush current(const DrawingStyle& style, const std::string& tool, const std::string& name);

/// The width it paints at, in pixels.
double sizeOf(const Brush& brush);

/// The color a person had before choosing a brush that remembers one, for
/// going back to with a brush that does not.
class ColorHold
{
public:
    /// Puts \a brush's color on \a style, or the held one back. A color
    /// picked since is the person's own, and stays.
    void apply(const Brush& brush, DrawingStyle& style);

private:
    struct Held
    {
        bool on = false;
        bool shown = true;
        DrawingStyle::FillKind kind = DrawingStyle::FillKind::Solid;
        std::array<uint8_t, 4> color = {};
        std::array<uint8_t, 4> applied = {};
    };
    Held _fill;
    Held _stroke;
};

/// Sets \a style up to paint with \a brush, color aside.
void apply(const Brush& brush, DrawingStyle& style);

/// The list as text, to keep or to share, in the form preset lists take.
std::string toText(const std::vector<Brush>& brushes);
/// Reads toText()'s, or a list of brush presets, whose brushes come in as
/// the Brush's.
std::vector<Brush> fromText(const std::string& text);

/// What the list holds until it is changed.
std::vector<Brush> starters();

} // namespace mybrushes

} // namespace fla
