#include "test_util.h"

#include "../src/edit/brush_presets.h"
#include "../src/edit/my_brushes.h"

#include <algorithm>

using fla::DrawingStyle;
using fla::mybrushes::Brush;
namespace my = fla::mybrushes;
namespace presets = fla::brushpresets;

namespace {

bool fillIs(const DrawingStyle& style, int r, int g, int b)
{
    return style.fillColor[0] == r && style.fillColor[1] == g && style.fillColor[2] == b;
}

Brush named(const std::string& name)
{
    for (const Brush& brush : my::starters())
        if (brush.name == name)
            return brush;
    return {};
}

} // namespace

TEST(my_brushes_keep_every_setting_as_text)
{
    DrawingStyle style;
    style.inkBrush.size = 7.5;
    style.inkBrush.taperEnd = 30.0;
    style.brushTexture = "Chalk";
    style.bitmapBrush = true;
    style.bitmapErase = true;
    style.bitmapFlow = 40.0;
    Brush ink = my::current(style, presets::kInk, "Smudge [soft]");
    ink.hasColor = true;
    ink.color = {1, 128, 255, 200};

    style.strokeLook.paintBrushGuid = "abc-1";
    style.strokeWeight = 12.0;
    style.pencilSmoothing = 80;
    style.pencilStabilizer = 9.0;
    style.pencilMode = DrawingStyle::PencilMode::Ink;
    const Brush paint = my::current(style, my::kPaint, "Vine");

    const std::vector<Brush> back = my::fromText(my::toText({ink, paint}));
    CHECK(back.size() == 2);
    CHECK(back[0] == ink);
    CHECK(back[1] == paint);
    CHECK(back[0].name == "Smudge [soft]");
    CHECK(back[1].guid == "abc-1");

    DrawingStyle fresh;
    my::apply(back[0], fresh);
    CHECK(fresh.inkBrush.size == 7.5);
    CHECK(fresh.inkBrush.taperEnd == 30.0);
    CHECK(fresh.brushTexture == "Chalk");
    CHECK(fresh.bitmapBrush && fresh.bitmapErase && fresh.bitmapFlow == 40.0);
    // The other brushes are left as they were.
    CHECK(fresh.fluidBrush.size == DrawingStyle().fluidBrush.size);
    my::apply(back[1], fresh);
    CHECK(fresh.strokeWeight == 12.0);
    CHECK(fresh.pencilSmoothing == 80);
    CHECK(fresh.pencilMode == DrawingStyle::PencilMode::Ink);
    CHECK(my::sizeOf(back[0]) == 7.5);
    CHECK(my::sizeOf(back[1]) == 12.0);
}

TEST(my_brushes_vector_brush_turns_the_bitmap_brush_off)
{
    DrawingStyle style;
    my::apply(named("Airbrush"), style);
    CHECK(style.bitmapBrush);
    my::apply(named("Marker"), style);
    CHECK(!style.bitmapBrush);
    CHECK(style.fluidBrush.size == 24.0);
}

TEST(my_brushes_give_back_the_color_a_colored_brush_replaced)
{
    DrawingStyle style;
    style.fillKind = DrawingStyle::FillKind::Linear;
    style.fillColor[0] = 10;
    style.fillColor[1] = 20;
    style.fillColor[2] = 30;
    my::ColorHold hold;

    // Through two colored brushes, the color before both is the one held.
    hold.apply(named("Animation Blue"), style);
    CHECK(fillIs(style, 45, 141, 199));
    CHECK(style.fillKind == DrawingStyle::FillKind::Solid);
    hold.apply(named("Animation Red"), style);
    CHECK(fillIs(style, 202, 58, 59));
    hold.apply(named("Marker"), style);
    CHECK(fillIs(style, 10, 20, 30));
    CHECK(style.fillKind == DrawingStyle::FillKind::Linear);

    // Only once: a plain brush after a plain one changes nothing.
    style.fillColor[0] = 99;
    hold.apply(named("Marker"), style);
    CHECK(fillIs(style, 99, 20, 30));
}

TEST(my_brushes_leave_a_color_picked_since)
{
    DrawingStyle style;
    my::ColorHold hold;
    hold.apply(named("Animation Red"), style);
    style.fillColor[0] = 7;
    hold.apply(named("Marker"), style);
    CHECK(fillIs(style, 7, 58, 59));

    // And that is the color held through the next colored brush.
    hold.apply(named("Animation Blue"), style);
    hold.apply(named("Marker"), style);
    CHECK(fillIs(style, 7, 58, 59));
}

TEST(my_brushes_paint_brush_color_is_the_stroke)
{
    DrawingStyle style;
    Brush vine;
    vine.tool = my::kPaint;
    vine.hasColor = true;
    vine.color = {0, 100, 0, 255};
    my::ColorHold hold;
    hold.apply(vine, style);
    CHECK(style.strokeColor[1] == 100);
    CHECK(fillIs(style, 0, 153, 255));
    vine.hasColor = false;
    hold.apply(vine, style);
    CHECK(style.strokeColor[1] == 0);
}

TEST(my_brushes_starters_and_preset_lists)
{
    const std::vector<Brush> starters = my::starters();
    CHECK(starters.size() == 7);
    CHECK(named("Animation Blue").hasColor);
    CHECK(!named("6B Pencil").hasColor);
    CHECK(named("6B Pencil").tool == presets::kInk);
    // The color is the brush's to forget, not baked into its settings.
    Brush red = named("Animation Red");
    red.hasColor = false;
    DrawingStyle style;
    my::ColorHold().apply(red, style);
    my::apply(red, style);
    CHECK(fillIs(style, 0, 153, 255));

    // The colored pencils remember their color when kept from the brush in hand.
    my::apply(named("Animation Red"), style);
    CHECK(my::current(style, presets::kInk, "x").hasColor);
    my::apply(named("6B Pencil"), style);
    CHECK(!my::current(style, presets::kInk, "x").hasColor);

    // An exported preset list comes in as brushes.
    const std::vector<Brush> incoming = my::fromText(presets::toSetText(presets::builtIns(presets::kInk)));
    CHECK(incoming.size() == presets::builtIns(presets::kInk).size());
    CHECK(incoming.front().tool == presets::kFlow);
    // A damaged file gives what can be read.
    CHECK(my::fromText("nonsense\n=\n").empty());
    CHECK(my::fromText("[x]\nmy.tool=hammer\nmy.color=zz\n").front().tool == presets::kFlow);
}
