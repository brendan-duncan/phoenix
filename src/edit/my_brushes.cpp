#include "my_brushes.h"

#include "brush_presets.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace fla::mybrushes {

namespace {

constexpr const char* kPrefix = "my.";

BrushSettings& settingsOf(DrawingStyle& style, const std::string& tool)
{
    if (tool == brushpresets::kNib)
        return style.classicBrush;
    if (tool == brushpresets::kInk)
        return style.inkBrush;
    return style.fluidBrush;
}

bool knownTool(const std::string& tool)
{
    return tool == brushpresets::kFlow || tool == brushpresets::kNib || tool == brushpresets::kInk || tool == kPaint;
}

std::array<uint8_t, 4> colorOf(const uint8_t rgba[4])
{
    return {rgba[0], rgba[1], rgba[2], rgba[3]};
}

void put(std::string& out, const char* key, const std::string& value)
{
    out += std::string(kPrefix) + key + "=" + value + "\n";
}

void put(std::string& out, const char* key, double value)
{
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.6g", value);
    put(out, key, std::string(buffer));
}

/// Whether \a line's text sets the fill to a pencil's own color.
bool isPencilColor(const std::string& line)
{
    return line.compare(0, 18, "style.pencilColor=") == 0;
}

Brush fromPreset(const brushpresets::Preset& preset, const std::string& tool)
{
    Brush brush;
    brush.name = preset.name;
    brush.tool = tool;
    size_t start = 0;
    while (start < preset.text.size())
    {
        size_t end = preset.text.find('\n', start);
        if (end == std::string::npos)
            end = preset.text.size();
        const std::string line = preset.text.substr(start, end - start);
        start = end + 1;
        if (isPencilColor(line))
        {
            // The brush's own color takes its place, so it can be let go of.
            BrushSettings ignored;
            DrawingStyle style;
            brushpresets::apply(line, ignored, style);
            brush.hasColor = true;
            brush.color = colorOf(style.fillColor);
            continue;
        }
        if (line.compare(0, 3, kPrefix) != 0)
        {
            brush.text += line + "\n";
            continue;
        }
        const size_t equals = line.find('=');
        if (equals == std::string::npos)
            continue;
        const std::string key = line.substr(3, equals - 3);
        const std::string value = line.substr(equals + 1);
        const double number = std::atof(value.c_str());
        if (key == "tool" && knownTool(value)) brush.tool = value;
        else if (key == "bitmap") brush.bitmap = number != 0.0;
        else if (key == "erase") brush.erase = number != 0.0;
        else if (key == "color" && value.size() == 8)
        {
            const unsigned long rgba = std::strtoul(value.c_str(), nullptr, 16);
            brush.hasColor = true;
            for (int i = 0; i < 4; ++i)
                brush.color[static_cast<size_t>(i)] = static_cast<uint8_t>(rgba >> (24 - 8 * i));
        }
        else if (key == "guid") brush.guid = value;
        else if (key == "weight") brush.weight = std::clamp(number, 0.1, 1000.0);
        else if (key == "pencilMode") brush.pencilMode = std::clamp(static_cast<int>(number), 0, 2);
        else if (key == "smoothing") brush.smoothing = std::clamp(static_cast<int>(number), 0, 100);
        else if (key == "stabilizer") brush.stabilizer = std::clamp(number, 0.0, 60.0);
    }
    return brush;
}

} // namespace

bool Brush::operator==(const Brush& other) const
{
    return toText({*this}) == toText({other});
}

Brush current(const DrawingStyle& style, const std::string& tool, const std::string& name)
{
    Brush brush;
    brush.name = name;
    brush.tool = tool;
    if (tool == kPaint)
    {
        brush.color = colorOf(style.strokeColor);
        brush.guid = style.strokeLook.paintBrushGuid;
        brush.weight = style.strokeWeight;
        brush.pencilMode = static_cast<int>(style.pencilMode);
        brush.smoothing = style.pencilSmoothing;
        brush.stabilizer = style.pencilStabilizer;
        return brush;
    }
    brush.color = colorOf(style.fillColor);
    brush.hasColor = style.brushTexture == "Animation Blue" || style.brushTexture == "Animation Red";
    brush.bitmap = style.bitmapBrush;
    brush.erase = style.bitmapBrush && style.bitmapErase;
    brush.text = brushpresets::presetText(settingsOf(const_cast<DrawingStyle&>(style), tool), style);
    return brush;
}

double sizeOf(const Brush& brush)
{
    if (brush.tool == kPaint)
        return brush.weight;
    DrawingStyle style;
    BrushSettings settings;
    brushpresets::apply(brush.text, settings, style);
    return settings.size;
}

void ColorHold::apply(const Brush& brush, DrawingStyle& style)
{
    const bool paint = brush.tool == kPaint;
    Held& held = paint ? _stroke : _fill;
    bool& shown = paint ? style.hasStroke : style.hasFill;
    uint8_t* color = paint ? style.strokeColor : style.fillColor;
    // The kind belongs to the fill alone; a stroke is always one color.
    DrawingStyle::FillKind kind = paint ? DrawingStyle::FillKind::Solid : style.fillKind;
    const bool ours = held.on && shown && kind == DrawingStyle::FillKind::Solid && colorOf(color) == held.applied;
    if (brush.hasColor)
    {
        if (!ours)
        {
            held.shown = shown;
            held.kind = kind;
            held.color = colorOf(color);
        }
        held.on = true;
        held.applied = brush.color;
        shown = true;
        kind = DrawingStyle::FillKind::Solid;
        std::copy(brush.color.begin(), brush.color.end(), color);
    }
    else
    {
        if (ours)
        {
            shown = held.shown;
            kind = held.kind;
            std::copy(held.color.begin(), held.color.end(), color);
        }
        held.on = false;
    }
    if (!paint)
        style.fillKind = kind;
}

void apply(const Brush& brush, DrawingStyle& style)
{
    if (brush.tool == kPaint)
    {
        style.strokeWeight = brush.weight;
        style.pencilMode = static_cast<DrawingStyle::PencilMode>(brush.pencilMode);
        style.pencilSmoothing = brush.smoothing;
        style.pencilStabilizer = brush.stabilizer;
        return;
    }
    brushpresets::apply(brush.text, settingsOf(style, brush.tool), style);
    style.bitmapBrush = brush.bitmap;
    style.bitmapErase = brush.erase;
}

std::string toText(const std::vector<Brush>& brushes)
{
    std::vector<brushpresets::Preset> presets;
    for (const Brush& brush : brushes)
    {
        std::string text;
        put(text, "tool", brush.tool);
        if (brush.bitmap)
            put(text, "bitmap", 1);
        if (brush.erase)
            put(text, "erase", 1);
        if (brush.hasColor)
        {
            char color[16];
            std::snprintf(color, sizeof(color), "%02x%02x%02x%02x", brush.color[0], brush.color[1], brush.color[2],
                          brush.color[3]);
            put(text, "color", std::string(color));
        }
        if (brush.tool == kPaint)
        {
            put(text, "guid", brush.guid);
            put(text, "weight", brush.weight);
            put(text, "pencilMode", brush.pencilMode);
            put(text, "smoothing", brush.smoothing);
            put(text, "stabilizer", brush.stabilizer);
        }
        presets.push_back({brush.name, text + brush.text});
    }
    return brushpresets::toSetText(presets);
}

std::vector<Brush> fromText(const std::string& text)
{
    std::vector<Brush> brushes;
    for (const brushpresets::Preset& preset : brushpresets::fromSetText(text))
        brushes.push_back(fromPreset(preset, brushpresets::kFlow));
    return brushes;
}

std::vector<Brush> starters()
{
    std::vector<Brush> brushes;
    const auto take = [&brushes](const char* list, const char* tool, const char* name) {
        for (const brushpresets::Preset& preset : brushpresets::builtIns(list))
        {
            if (preset.name != name)
                continue;
            brushes.push_back(fromPreset(preset, tool));
            brushes.back().bitmap = list == std::string(brushpresets::kBitmap);
        }
    };
    take(brushpresets::kInk, brushpresets::kInk, "HB Pencil");
    take(brushpresets::kInk, brushpresets::kInk, "6B Pencil");
    take(brushpresets::kInk, brushpresets::kInk, "Animation Blue");
    take(brushpresets::kInk, brushpresets::kInk, "Animation Red");
    take(brushpresets::kInk, brushpresets::kInk, "Fine Liner");
    take(brushpresets::kFlow, brushpresets::kFlow, "Marker");
    take(brushpresets::kBitmap, brushpresets::kFlow, "Airbrush");
    return brushes;
}

} // namespace fla::mybrushes
