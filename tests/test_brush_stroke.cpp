#include "test_util.h"

#include "../src/edit/brush_presets.h"
#include "../src/edit/brush_material.h"
#include "../src/data/shape.h"
#include "../src/edit/brush_stroke.h"
#include "../src/edit/drawing_style.h"

#include <algorithm>
#include <cmath>
#include <vector>
#include <cstdint>

using fla::BrushDab;
using fla::BrushSample;
using fla::BrushSettings;

namespace {

/// A straight drag along y = 0 from x = 0 to \a length, a sample every
/// \a spacing, 16 ms apart, at full pressure.
std::vector<BrushSample> straightDrag(double length, double spacing)
{
    std::vector<BrushSample> samples;
    for (double x = 0.0; x <= length + 1.0e-9; x += spacing)
    {
        BrushSample sample;
        sample.x = x;
        sample.time = samples.size() * 16.0;
        samples.push_back(sample);
    }
    return samples;
}

BrushSettings plain()
{
    BrushSettings settings;
    settings.size = 10.0;
    settings.smoothing = 0;
    settings.minSize = 20.0;
    return settings;
}

double widest(const std::vector<BrushDab>& dabs, size_t from, size_t to)
{
    double most = 0.0;
    for (size_t i = from; i < to; ++i)
        most = std::max(most, dabs[i].width);
    return most;
}

double narrowest(const std::vector<BrushDab>& dabs, size_t from, size_t to)
{
    double least = 1.0e9;
    for (size_t i = from; i < to; ++i)
        least = std::min(least, dabs[i].width);
    return least;
}

double signedArea(const std::vector<fla::Point>& polygon)
{
    double area = 0.0;
    for (size_t i = 0; i < polygon.size(); ++i)
    {
        const fla::Point& a = polygon[i];
        const fla::Point& b = polygon[(i + 1) % polygon.size()];
        area += a.x * b.y - b.x * a.y;
    }
    return area / 2.0;
}

} // namespace

TEST(a_mouse_stroke_paints_at_full_size_end_to_end)
{
    // A mouse reports full pressure throughout, so pressure plays no part,
    // and the stroke starts and ends where the drag did.
    const std::vector<BrushDab> dabs = fla::BrushStroke::dabs(straightDrag(100.0, 5.0), plain(), 1.0, true);
    CHECK(dabs.size() > 10);
    CHECK(std::fabs(dabs.front().x) < 1.0e-6 && std::fabs(dabs.back().x - 100.0) < 1.0e-6);
    CHECK(std::fabs(narrowest(dabs, 0, dabs.size()) - 10.0) < 1.0e-9);
    CHECK(std::fabs(widest(dabs, 0, dabs.size()) - 10.0) < 1.0e-9);
    // Close enough together that the sweep between them follows the line.
    for (size_t i = 1; i < dabs.size(); ++i)
        CHECK(dabs[i].x - dabs[i - 1].x <= 4.0 + 1.0e-9);
}

TEST(flickering_pressure_does_not_make_a_lumpy_edge)
{
    // A pen's readings flicker from one to the next. Unfiltered, a reading
    // of 0.4 then 0.8 swings the width by 40% every few pixels; eased, the
    // width settles near the middle.
    std::vector<BrushSample> samples = straightDrag(200.0, 3.0);
    for (size_t i = 0; i < samples.size(); ++i)
        samples[i].pressure = i % 2 == 0 ? 0.4 : 0.8;
    const std::vector<BrushDab> dabs = fla::BrushStroke::dabs(samples, plain(), 1.0, true);
    const size_t quarter = dabs.size() / 4;
    const double most = widest(dabs, quarter, dabs.size() - quarter);
    const double least = narrowest(dabs, quarter, dabs.size() - quarter);
    CHECK(most - least < 0.5);
    // The middle pressure, 0.6, at a 20% minimum: 10 * (0.2 + 0.8 * 0.6).
    CHECK(std::fabs((most + least) / 2.0 - 6.8) < 0.3);
}

TEST(pressure_sets_the_width_between_the_minimum_and_the_size)
{
    std::vector<BrushSample> samples = straightDrag(100.0, 2.0);
    for (BrushSample& sample : samples)
        sample.pressure = 0.0;
    std::vector<BrushDab> dabs = fla::BrushStroke::dabs(samples, plain(), 1.0, true);
    CHECK(std::fabs(dabs[dabs.size() / 2].width - 2.0) < 1.0e-6);

    // With Use Pressure off it paints at full size whatever the pen says.
    BrushSettings off = plain();
    off.usePressure = false;
    dabs = fla::BrushStroke::dabs(samples, off, 1.0, true);
    CHECK(std::fabs(dabs[dabs.size() / 2].width - 10.0) < 1.0e-6);

    // A firm response needs a harder press for the same width.
    for (BrushSample& sample : samples)
        sample.pressure = 0.5;
    BrushSettings firm = plain();
    firm.pressureCurve = 1.7;
    BrushSettings soft = plain();
    soft.pressureCurve = 0.6;
    const double firmWidth = fla::BrushStroke::dabs(samples, firm, 1.0, true)[20].width;
    const double softWidth = fla::BrushStroke::dabs(samples, soft, 1.0, true)[20].width;
    const double linearWidth = fla::BrushStroke::dabs(samples, plain(), 1.0, true)[20].width;
    CHECK(firmWidth < linearWidth && linearWidth < softWidth);
}

TEST(smoothing_takes_the_wobble_out_of_the_line)
{
    // A line along y = 0 with a pixel of zigzag in it.
    std::vector<BrushSample> samples = straightDrag(200.0, 2.0);
    for (size_t i = 0; i < samples.size(); ++i)
        samples[i].y = i % 2 == 0 ? 1.0 : -1.0;
    const auto deviation = [&](int smoothing) {
        BrushSettings settings = plain();
        settings.smoothing = smoothing;
        const std::vector<BrushDab> dabs = fla::BrushStroke::dabs(samples, settings, 1.0, true);
        double most = 0.0;
        for (size_t i = dabs.size() / 4; i < dabs.size() * 3 / 4; ++i)
            most = std::max(most, std::fabs(dabs[i].y));
        return most;
    };
    CHECK(deviation(0) > 0.5);
    CHECK(deviation(50) < 0.15);
    // Smoothing works in screen pixels: zoomed in 4x, the same wobble on
    // screen is a quarter of the size in the document and is still taken out.
    std::vector<BrushSample> zoomed = samples;
    for (BrushSample& sample : zoomed)
    {
        sample.x /= 4.0;
        sample.y /= 4.0;
    }
    BrushSettings settings = plain();
    settings.size = 2.5;
    settings.smoothing = 50;
    const std::vector<BrushDab> dabs = fla::BrushStroke::dabs(zoomed, settings, 4.0, true);
    double most = 0.0;
    for (size_t i = dabs.size() / 4; i < dabs.size() * 3 / 4; ++i)
        most = std::max(most, std::fabs(dabs[i].y));
    CHECK(most < 0.15 / 4.0);
}

TEST(the_stabilizer_holds_the_line_until_the_pen_pulls_it)
{
    // A shaky hand circling within a few pixels, then moving off to the right.
    std::vector<BrushSample> samples;
    for (int i = 0; i < 40; ++i)
    {
        BrushSample sample;
        sample.x = 3.0 * std::cos(i * 1.3);
        sample.y = 3.0 * std::sin(i * 1.3);
        samples.push_back(sample);
    }
    for (int i = 1; i <= 30; ++i)
    {
        BrushSample sample;
        sample.x = 3.0 + i * 3.0;
        samples.push_back(sample);
    }
    BrushSettings settings = plain();
    settings.stabilizer = 10.0;
    std::vector<BrushDab> dabs = fla::BrushStroke::dabs(samples, settings, 1.0, false);
    // The circling never pulled the string taut: nothing went up or down
    // more than the first reading did.
    double highest = 0.0;
    for (const BrushDab& dab : dabs)
        highest = std::max(highest, std::fabs(dab.y));
    CHECK(highest <= 3.0 + 1.0e-6);
    // While drawing it trails the pen by the string; lifted, it catches up.
    CHECK(dabs.back().x < 93.0 - 9.0);
    dabs = fla::BrushStroke::dabs(samples, settings, 1.0, true);
    CHECK(std::fabs(dabs.back().x - 93.0) < 1.0e-6);
}

TEST(tapers_bring_the_ends_to_a_point)
{
    BrushSettings settings = plain();
    settings.taperStart = 20.0;
    settings.taperEnd = 20.0;
    const std::vector<BrushDab> dabs = fla::BrushStroke::dabs(straightDrag(200.0, 2.0), settings, 1.0, true);
    CHECK(dabs.front().width < 1.0);
    CHECK(dabs.back().width < 1.0);
    CHECK(std::fabs(dabs[dabs.size() / 2].width - 10.0) < 1.0e-6);
    // A quarter of the way into the start taper it is already well open.
    double quarter = 0.0;
    for (const BrushDab& dab : dabs)
    {
        if (dab.x >= 10.0)
        {
            quarter = dab.width;
            break;
        }
    }
    CHECK(quarter > 3.0 && quarter < 10.0);
}

TEST(velocity_thickens_or_thins_the_fast_part)
{
    // Slow for the first 100 pixels (2 px every 16 ms), fast for the next
    // 100 (40 px every 16 ms).
    std::vector<BrushSample> samples;
    double time = 0.0;
    for (double x = 0.0; x < 100.0; x += 2.0, time += 16.0)
    {
        BrushSample sample;
        sample.x = x;
        sample.time = time;
        samples.push_back(sample);
    }
    for (double x = 100.0; x <= 300.0; x += 40.0, time += 16.0)
    {
        BrushSample sample;
        sample.x = x;
        sample.time = time;
        samples.push_back(sample);
    }
    const auto widthAt = [](const std::vector<BrushDab>& dabs, double x) {
        for (const BrushDab& dab : dabs)
        {
            if (dab.x >= x)
                return dab.width;
        }
        return dabs.back().width;
    };
    BrushSettings settings = plain();
    settings.velocity = BrushSettings::Velocity::ThinToThick;
    std::vector<BrushDab> dabs = fla::BrushStroke::dabs(samples, settings, 1.0, true);
    CHECK(widthAt(dabs, 220.0) > widthAt(dabs, 40.0) * 1.5);
    settings.velocity = BrushSettings::Velocity::ThickToThin;
    dabs = fla::BrushStroke::dabs(samples, settings, 1.0, true);
    CHECK(widthAt(dabs, 220.0) * 1.5 < widthAt(dabs, 40.0));
}

TEST(tilt_turns_the_classic_tip_and_broadens_the_ink_line)
{
    std::vector<BrushSample> samples = straightDrag(100.0, 2.0);
    for (BrushSample& sample : samples)
    {
        sample.tiltX = 0.0;
        sample.tiltY = 40.0;
    }
    // Leaning straight down the tablet turns the tip a quarter turn.
    BrushSettings classic = BrushSettings::classicDefaults();
    classic.useTilt = true;
    std::vector<BrushDab> dabs = fla::BrushStroke::dabs(samples, classic, 1.0, true);
    CHECK(std::fabs(dabs[dabs.size() / 2].angle - 3.14159265358979323846 / 2.0) < 1.0e-6);
    // Without Use Tilt it stays as set.
    classic.useTilt = false;
    dabs = fla::BrushStroke::dabs(samples, classic, 1.0, true);
    CHECK(std::fabs(dabs[dabs.size() / 2].angle) < 1.0e-9);

    // The Ink Brush broadens instead: two thirds of the way over, twice as wide.
    BrushSettings ink = BrushSettings::inkDefaults();
    ink.stabilizer = 0.0;
    dabs = fla::BrushStroke::dabs(samples, ink, 1.0, true);
    CHECK(std::fabs(dabs[dabs.size() / 2].width - ink.size * 2.0) < 1.0e-6);
}

TEST(the_sweep_joins_each_pair_of_dabs_with_their_hull)
{
    // A tap is one dab, round.
    std::vector<BrushSample> tap(1);
    std::vector<BrushDab> dabs = fla::BrushStroke::dabs(tap, plain(), 1.0, true);
    CHECK(dabs.size() == 1);
    std::vector<std::vector<fla::Point>> polygons = fla::BrushStroke::sweep(dabs, 1.0);
    CHECK(polygons.size() == 1 && polygons.front().size() >= 8);

    dabs = fla::BrushStroke::dabs(straightDrag(50.0, 5.0), plain(), 1.0, true);
    polygons = fla::BrushStroke::sweep(dabs, 1.0);
    CHECK(polygons.size() == dabs.size() - 1);
    // Every hull winds the same way, so together they fill as one.
    for (const std::vector<fla::Point>& polygon : polygons)
        CHECK(signedArea(polygon) > 0.0);

    // The hull of a square's corners and its center is the square.
    const std::vector<fla::Point> hull = fla::BrushStroke::convexHull(
        {fla::Point(0, 0), fla::Point(2, 0), fla::Point(1, 1), fla::Point(2, 2), fla::Point(0, 2)});
    CHECK(hull.size() == 4);
    CHECK(std::fabs(signedArea(hull) - 4.0) < 1.0e-9);

    // A rectangular tip turned 45 degrees has its corners on the axes.
    BrushDab square;
    square.width = 2.0;
    square.height = 2.0;
    square.angle = 3.14159265358979323846 / 4.0;
    square.rectangular = true;
    const std::vector<fla::Point> corners = fla::BrushStroke::dabOutline(square, 1.0);
    CHECK(corners.size() == 4);
    for (const fla::Point& corner : corners)
        CHECK(std::fabs(std::hypot(corner.x, corner.y) - std::sqrt(2.0)) < 1.0e-9);
}

TEST(brush_dynamics_invert_pressure_and_taper_in_pixels)
{
    // A drag pressing harder as it goes: inverted, the line thins instead.
    std::vector<BrushSample> samples = straightDrag(200.0, 2.0);
    for (size_t i = 0; i < samples.size(); ++i)
        samples[i].pressure = 0.1 + 0.9 * i / (samples.size() - 1.0);
    BrushSettings settings = plain();
    std::vector<BrushDab> dabs = fla::BrushStroke::dabs(samples, settings, 1.0, true);
    CHECK(dabs.back().width > dabs.front().width * 2.0);
    settings.invertPressure = true;
    dabs = fla::BrushStroke::dabs(samples, settings, 1.0, true);
    CHECK(dabs.front().width > dabs.back().width * 2.0);

    // A 20 pixel taper reaches full width 20 pixels in, however long the
    // stroke.
    settings = plain();
    settings.taperUnits = BrushSettings::TaperUnits::Pixels;
    settings.taperStart = 20.0;
    dabs = fla::BrushStroke::dabs(straightDrag(300.0, 2.0), settings, 1.0, true);
    for (const BrushDab& dab : dabs)
    {
        if (dab.x > 25.0 && dab.x < 280.0)
            CHECK(std::fabs(dab.width - 10.0) < 0.2);
        if (dab.x < 3.0)
            CHECK(dab.width < 5.0);
    }

    // Fades take the paint's opacity in and out over their distances.
    settings = plain();
    settings.fadeStart = 50.0;
    settings.fadeEnd = 50.0;
    dabs = fla::BrushStroke::dabs(straightDrag(200.0, 2.0), settings, 1.0, true);
    CHECK(dabs.front().opacity < 0.05);
    CHECK(dabs.back().opacity < 0.05);
    for (const BrushDab& dab : dabs)
        if (dab.x > 60.0 && dab.x < 140.0)
            CHECK(dab.opacity > 0.99);
}

TEST(brush_tip_angle_follows_heading_and_twist)
{
    BrushSettings settings = plain();
    settings.angleFunction = BrushSettings::AngleFunction::Heading;
    // A drag straight down: the tip turns a quarter turn to follow it.
    std::vector<BrushSample> down;
    for (int y = 0; y <= 100; y += 2)
    {
        BrushSample sample;
        sample.y = y;
        sample.time = y * 8.0;
        down.push_back(sample);
    }
    std::vector<BrushDab> dabs = fla::BrushStroke::dabs(down, settings, 1.0, true);
    CHECK(std::fabs(dabs[dabs.size() / 2].angle - 3.14159265358979323846 / 2.0) < 0.05);

    settings.angleFunction = BrushSettings::AngleFunction::Twist;
    std::vector<BrushSample> across = straightDrag(100.0, 2.0);
    for (BrushSample& sample : across)
        sample.rotation = 30.0;
    dabs = fla::BrushStroke::dabs(across, settings, 1.0, true);
    CHECK(std::fabs(dabs[dabs.size() / 2].angle - 3.14159265358979323846 / 6.0) < 0.01);

    // Use Tilt with the angle effect is the azimuth function.
    BrushSettings nib = BrushSettings::classicDefaults();
    nib.useTilt = true;
    CHECK(nib.effectiveAngleFunction() == BrushSettings::AngleFunction::Azimuth);

    // Tilt stretch lengthens the tip with the lean.
    settings = plain();
    settings.tiltStretch = 100.0;
    for (BrushSample& sample : across)
        sample.tiltX = 60.0;
    dabs = fla::BrushStroke::dabs(across, settings, 1.0, true);
    CHECK(std::fabs(dabs[dabs.size() / 2].width - 20.0) < 0.5);
    CHECK(std::fabs(dabs[dabs.size() / 2].height - 10.0) < 0.5);
}

TEST(brush_tip_library_shapes_and_traced_tips)
{
    BrushSettings settings = plain();
    settings.tip = BrushSettings::Tip::Diamond;
    std::vector<fla::Point> diamond = fla::tipPolygon(settings);
    CHECK(diamond.size() == 4 && fla::isConvex(diamond));
    settings.tip = BrushSettings::Tip::Star;
    const std::vector<fla::Point> star = fla::tipPolygon(settings);
    CHECK(star.size() == 10 && !fla::isConvex(star));

    // A star is cut into eight triangles covering it, each swept on its own.
    const std::vector<std::vector<fla::Point>> triangles = fla::BrushStroke::triangulate(star);
    CHECK(triangles.size() == 8);
    double covered = 0.0;
    for (const std::vector<fla::Point>& triangle : triangles)
        covered += std::fabs(signedArea(triangle));
    CHECK(std::fabs(covered - std::fabs(signedArea(star))) < 1.0e-9);
    std::vector<BrushDab> dabs = fla::BrushStroke::dabs(straightDrag(40.0, 2.0), settings, 1.0, true);
    CHECK(dabs.front().shape && dabs.front().shape->size() == 10);
    const std::vector<std::vector<fla::Point>> swept = fla::BrushStroke::sweep(dabs, 1.0);
    CHECK(swept.size() == 8 * (dabs.size() - 1));
    for (const std::vector<fla::Point>& polygon : swept)
        CHECK(signedArea(polygon) > 0.0);

    // An L traced from an image: a concave outline one unit wide.
    const int size = 40;
    std::vector<uint8_t> alpha(size * size, 0);
    for (int y = 5; y < 35; ++y)
        for (int x = 5; x < 35; ++x)
            if (x < 15 || y >= 25)
                alpha[y * size + x] = 255;
    const std::vector<fla::Point> traced = fla::traceTip(alpha, size, size);
    CHECK(traced.size() >= 6 && traced.size() <= 10);
    CHECK(!fla::isConvex(traced));
    double left = 1.0, right = -1.0;
    for (const fla::Point& p : traced)
    {
        left = std::min(left, p.x);
        right = std::max(right, p.x);
    }
    CHECK(std::fabs(right - left - 1.0) < 1.0e-6);
    CHECK(fla::traceTip(std::vector<uint8_t>(16, 0), 4, 4).empty());
}

TEST(brush_settings_round_trip_as_text)
{
    BrushSettings settings = BrushSettings::inkDefaults();
    settings.size = 23.5;
    settings.tip = BrushSettings::Tip::Custom;
    settings.customTip = {fla::Point(0.5, 0.0), fla::Point(-0.5, 0.25), fla::Point(-0.5, -0.25)};
    settings.tipSource = "leaf";
    settings.angleFunction = BrushSettings::AngleFunction::Heading;
    settings.invertPressure = true;
    settings.taperUnits = BrushSettings::TaperUnits::Pixels;
    settings.taperStart = 40.0;
    settings.fadeEnd = 12.0;
    settings.velocity = BrushSettings::Velocity::ThickToThin;
    BrushSettings back;
    fla::fromText(fla::toText(settings), back);
    CHECK(back.size == 23.5);
    CHECK(back.tip == BrushSettings::Tip::Custom && back.customTip.size() == 3);
    CHECK(std::fabs(back.customTip[1].y - 0.25) < 1.0e-6);
    CHECK(back.tipSource == "leaf");
    CHECK(back.angleFunction == BrushSettings::AngleFunction::Heading);
    CHECK(back.invertPressure && back.taperUnits == BrushSettings::TaperUnits::Pixels);
    CHECK(back.taperStart == 40.0 && back.fadeEnd == 12.0);
    CHECK(back.velocity == BrushSettings::Velocity::ThickToThin);
    CHECK(back.stabilizer == settings.stabilizer && back.useTilt == settings.useTilt);
    // Unknown keys are skipped; missing ones keep what was there.
    BrushSettings kept = BrushSettings::classicDefaults();
    fla::fromText("someday=1\nsize=7\n", kept);
    CHECK(kept.size == 7.0 && kept.smoothing == BrushSettings::classicDefaults().smoothing);
}

TEST(brush_presets_carry_the_brush_and_its_painting_options)
{
    fla::DrawingStyle style;
    style.brushTexture = "Chalk";
    style.brushTextureRotation = 30.0;
    style.bitmapFlow = 25.0;
    style.bitmapBlend = fla::DrawingStyle::BitmapBlend::Multiply;
    style.brushAutoFill = true;
    BrushSettings brush = BrushSettings::fluidDefaults();
    brush.size = 33.0;
    const std::string text = fla::brushpresets::presetText(brush, style);

    fla::DrawingStyle other;
    BrushSettings into = BrushSettings::inkDefaults();
    fla::brushpresets::apply(text, into, other);
    CHECK(into.size == 33.0 && into.stabilizer == brush.stabilizer);
    CHECK(other.brushTexture == "Chalk" && other.brushTextureRotation == 30.0);
    CHECK(other.bitmapFlow == 25.0 && other.brushAutoFill);
    CHECK(other.bitmapBlend == fla::DrawingStyle::BitmapBlend::Multiply);

    // A list as one text and back, names and all.
    std::vector<fla::brushpresets::Preset> set = {{"Wet [ink]", text}, {"Plain", fla::toText(brush)}};
    const std::vector<fla::brushpresets::Preset> back =
        fla::brushpresets::fromSetText(fla::brushpresets::toSetText(set));
    CHECK(back.size() == 2);
    CHECK(back[0].name == "Wet [ink]" && back[0].text == text);
    CHECK(back[1].name == "Plain");

    // Every list starts with presets that apply; the airbrush builds up.
    for (const char* list : {fla::brushpresets::kFlow, fla::brushpresets::kNib, fla::brushpresets::kInk,
             fla::brushpresets::kBitmap})
        CHECK(!fla::brushpresets::builtIns(list).empty());
    for (const auto& preset : fla::brushpresets::builtIns(fla::brushpresets::kBitmap))
    {
        if (preset.name != "Airbrush")
            continue;
        fla::DrawingStyle air;
        BrushSettings tip;
        fla::brushpresets::apply(preset.text, tip, air);
        CHECK(air.bitmapFlow == 12.0 && air.bitmapFlowPressure && tip.size == 60.0);
    }
}

TEST(brush_bitmap_stamps_keep_pressure_at_fixed_width_and_spacing_at_every_zoom)
{
    auto tip = plain();
    tip.size = 4;
    tip.usePressure = false;
    for (double zoom : {.25, 1., 4.})
    {
        const auto dabs = fla::BrushStroke::dabs({{0, 0, .1}, {240, 0, .9}}, tip, zoom, true);
        const auto stamps = fla::material::stamps(dabs.data(), dabs.size(), .1);
        CHECK(stamps.size() == 601);
        CHECK(std::abs(stamps.front().pressure - .1) < .001);
        CHECK(std::abs(stamps.back().pressure - .9) < .001);
        for (size_t i = 0; i < stamps.size(); ++i)
        {
            CHECK(std::abs(stamps[i].x - .4 * i) < .001);
            CHECK(stamps[i].width == 4);
        }
    }
}

TEST(brush_material_pressure_grade_tilt_and_replay)
{
    using namespace fla;
    for (const auto* list : {brushpresets::kInk, brushpresets::kBitmap})
    {
        int count = 0;
        for (const auto& preset : brushpresets::builtIns(list))
        {
            if (!material::grade(preset.name) && preset.name != material::kBristles)
                continue;
            ++count;
            BrushSettings brush;
            DrawingStyle style;
            brushpresets::apply(preset.text, brush, style);
            CHECK(style.brushTexturePressure && style.brushTexture == preset.name);
            if (const auto* grade = material::grade(preset.name))
            {
                const auto upright = BrushStroke::dabs({{0, 0, .7}}, brush, 1, true);
                const auto side = BrushStroke::dabs({{0, 0, .7, 0, 60}}, brush, 1, true);
                CHECK((side[0].width > upright[0].width) == (grade->stretch > 0));
                CHECK(side[0].height == upright[0].height);
            }
        }
        CHECK(count == 11);
    }
    BrushSettings brush;
    brush.usePressure = false;
    auto dabs = BrushStroke::dabs({{0, 20, .1}, {200, 20, 1}}, brush, 1, true);
    Shape shape(nullptr);
    material::set(shape, {dabs, dabs.size(), true});
    const auto path = material::of(shape);
    CHECK(path.count == dabs.size() && path.pressure);
    texture::Spec spec;
    const auto density = [](const material::Mask& mask, double from, double to) {
        double sum = 0;
        for (size_t i = 0; i < mask.alpha.size(); ++i)
        {
            const double x = mask.x + (i % mask.width + .5) * mask.step;
            if (x >= from && x < to)
                sum += mask.alpha[i];
        }
        return sum;
    };
    double previous = 0;
    for (const auto& grade : material::grades())
    {
        if (!grade.stretch || std::string(grade.name).find("Animation") == 0)
            continue;
        spec.name = grade.name;
        const auto tile = texture::builtInTile(spec.name);
        const auto mask = material::render(path, spec, tile);
        CHECK(!mask.alpha.empty());
        CHECK(mask.alpha == material::render(material::of(shape), spec, tile).alpha);
        CHECK(density(mask, 160, 200) > 1.5 * density(mask, 0, 40));
        CHECK(density(mask, 0, 200) > previous);
        previous = density(mask, 0, 200);
    }
    spec.name = material::kBristles;
    for (auto& dab : dabs)
        dab.pressure = .8;
    const auto dry = material::render({dabs, dabs.size(), true}, spec, texture::builtInTile(spec.name));
    CHECK(density(dry, 0, 40) > density(dry, 160, 200));
    shape.extraAttributes.back().second = "1 2 1 0 0 0 30 30 0 500";
    CHECK(material::of(shape).dabs.empty());
    material::set(shape, {});
    CHECK(shape.extraAttributes.empty());
}

TEST(brush_material_does_not_bridge_symmetry_copies)
{
    using namespace fla;
    BrushDab dab;
    dab.x = -25;
    dab.width = dab.height = 9;
    BrushDab other = dab;
    other.x = 25;
    material::Profile path{{dab, other}, 1, true};
    texture::Spec spec;
    spec.name = "6B Pencil";
    const auto mask = material::render(path, spec, texture::builtInTile(spec.name));
    CHECK(!mask.alpha.empty());
    int left = 0, middle = 0, right = 0;
    for (size_t i = 0; i < mask.alpha.size(); ++i)
    {
        const double x = mask.x + (i % mask.width + .5) * mask.step;
        (x < -10 ? left : x > 10 ? right : middle) += mask.alpha[i];
    }
    CHECK(left > 0 && right > 0 && middle == 0);
    spec.name = "Chalk";
    const texture::Tile paper{1, {0}};
    path.dabs[0].pressure = .1;
    const auto pressure = material::render(path, spec, paper);
    const int y = pressure.height / 2;
    CHECK(pressure.alpha[y * pressure.width + 8] == 0);
    CHECK(pressure.alpha[(y+1) * pressure.width - 8] > 180);
}

TEST(brush_material_empty_rows_retain_grain_and_strength)
{
    using namespace fla;
    BrushDab dab;
    dab.width = dab.height = 4;
    dab.y = -40;
    auto other = dab;
    other.y = 40;
    material::Profile path{{dab, other}, 1, true};
    texture::Spec spec;
    spec.name = "HB Pencil";
    spec.strength = .75;
    const texture::Tile paper{3, {10, 20, 30, 40, 50, 60, 70, 80, 90}};
    const auto mask = material::render(path, spec, paper);
    CHECK(!mask.alpha.empty());
    const int middle = mask.height / 2 * mask.width;
    CHECK(mask.alpha[middle] == 64);
    path.fill = true;
    const auto filled = material::render(path, spec, paper);
    // At (-3.75, .25), the paper wraps to column 2 of row 0.
    CHECK(filled.alpha[middle] == 86);
    CHECK(filled.alpha[middle + 2] == 71);
}

TEST(brush_material_profile_validates_fixed_point_readings)
{
    using namespace fla;
    Shape shape(nullptr);
    shape.extraAttributes.emplace_back("phoenixBrushPath", "1 1 1 0\n -250 +100 30 40 0 500\t");
    const auto path = material::of(shape);
    CHECK(path.dabs.size() == 1);
    CHECK(path.dabs.front().x == -2.5 && path.dabs.front().y == 1);
    for (const char* bad : {"1 1 2 0 0 0 30 40 0 500", "1 1 0 0 0 0 30 40 0 500x",
                            "1 1 0 0 0 0 30 40 0", "1 1 0 0 99999999999 0 30 40 0 500"})
    {
        shape.extraAttributes.back().second = bad;
        CHECK(material::of(shape).dabs.empty());
    }
}

TEST(brush_drops_readings_that_are_not_numbers)
{
    // A tablet glitch reports a reading that is not a number, or is off the
    // end of the numbers: it is dropped, and the stroke still ends where the
    // pen lifted.
    std::vector<BrushSample> samples = straightDrag(20.0, 1.0);
    samples[5].x = std::nan("");
    samples[8].y = HUGE_VAL;
    samples[11].pressure = std::nan("");
    samples[12].time = std::nan("");
    BrushSettings settings;
    const std::vector<BrushDab> dabs = fla::BrushStroke::dabs(samples, settings, 1.0, true);
    CHECK(!dabs.empty());
    bool finite = true;
    for (const BrushDab& dab : dabs)
    {
        finite = finite && std::isfinite(dab.x) && std::isfinite(dab.y) &&
            std::isfinite(dab.width) && std::isfinite(dab.height);
    }
    CHECK(finite);
    if (!dabs.empty())
        CHECK(std::fabs(dabs.back().x - 20.0) < 1.0e-6);

    // Readings so far apart the distance between them is infinite once
    // finished instead of walking that distance a step at a time forever.
    std::vector<BrushSample> apart(2);
    apart[0].x = -1.7e308;
    apart[1].x = 1.7e308;
    apart[1].time = 16.0;
    fla::BrushStroke::dabs(apart, settings, 1.0, true);

    // Every reading dropped leaves nothing to draw.
    std::vector<BrushSample> broken(3);
    for (BrushSample& sample : broken)
        sample.x = std::nan("");
    CHECK(fla::BrushStroke::dabs(broken, settings, 1.0, true).empty());

    // A hull of points that are not all numbers is the hull of those that are.
    const std::vector<fla::Point> hull = fla::BrushStroke::convexHull({fla::Point(0.0, 0.0),
        fla::Point(std::nan(""), 1.0), fla::Point(10.0, 0.0), fla::Point(10.0, 10.0), fla::Point(0.0, 10.0)});
    CHECK(hull.size() == 4);
}

TEST(incremental_brush_filters_match_full_strokes)
{
    using namespace fla::BrushStroke;
    FilterCache cache;
    BrushSettings brush = BrushSettings::inkDefaults();
    brush.velocity = BrushSettings::Velocity::ThinToThick;
    brush.angleFunction = BrushSettings::AngleFunction::Heading;
    brush.smoothing = 100;
    brush.taperEnd = 18.0;
    brush.fadeEnd = 22.0;
    auto input = straightDrag(450, 2);
    for (size_t i = 0; i < input.size(); ++i)
    {
        auto& s = input[i];
        s.y = std::sin(i * 0.17) * 7.0;
        s.tiltX = 45 * std::cos(i * 0.3);
        s.pressure = 0.6 + 0.3 * std::sin(i * 0.31);
        s.time += 3.0 * std::sin(i * 0.81);
    }
    const auto compare = [&](size_t count, double zoom) {
        std::vector<BrushSample> points(input.begin(), input.begin() + count);
        const auto full = dabs(points, brush, zoom, false);
        const auto preview = dabs(points, brush, zoom, false, &cache);
        CHECK(full.size() == preview.size());
        bool same = true;
        for (size_t i = 0; i < std::min(full.size(), preview.size()); ++i)
        {
            const auto& a = full[i];
            const auto& b = preview[i];
            same = same && a.x == b.x && a.y == b.y && a.angle == b.angle &&
                a.pressure == b.pressure && a.width == b.width && a.height == b.height && a.opacity == b.opacity;
        }
        CHECK(same);
    };
    for (size_t n = 5; n < input.size(); n += 11)
        compare(n, 1.5);
    input[175].pressure = 0.05;
    compare(220, 1.5);
    input[160].time += 5.0;
    compare(210, 1.5);
    brush.smoothing = 0;
    compare(210, 1.5);
    brush.velocitySensitivity = 99.0;
    compare(210, 1.5);
    compare(218, 2.0);
    compare(50, 2.0);
    compare(220, 2.0);
}

TEST(shift_constrains_tablet_positions_without_altering_readings)
{
    const BrushSample first{10, 10};
    BrushSample sample{11, 9.5, 0.35, 0.12, -0.4, 16, 15};
    int axis = 0;
    CHECK(!fla::BrushStroke::constrainSample(sample, first, 2.0, axis));
    CHECK(axis == 0);
    CHECK(fla::BrushStroke::constrainSample(sample, first, 3.0, axis));
    CHECK(sample.x == 11 && sample.y == 10);
    CHECK(sample.pressure == 0.35 && sample.tiltX == 0.12 && sample.tiltY == -0.4);
    CHECK(sample.time == 16 && sample.rotation == 15);
    sample.y = 40;
    CHECK(fla::BrushStroke::constrainSample(sample, first, 1.0, axis));
    CHECK(sample.y == 10);
    axis = 0;
    sample.y = 2;
    CHECK(fla::BrushStroke::constrainSample(sample, first, 1.0, axis));
    CHECK(sample.x == 10 && sample.y == 2);
}

TEST(reduced_dabs_sweep_the_same_area_with_fewer_hulls)
{
    // A straight line that thins evenly needs only its ends, up to the
    // longest run looked at; a bend and a sudden bulge stay.
    std::vector<fla::BrushDab> line(30);
    for (size_t i = 0; i < line.size(); ++i)
    {
        line[i].x = 3.0 * static_cast<double>(i);
        line[i].width = line[i].height = 40.0 - static_cast<double>(i);
    }
    CHECK(fla::BrushStroke::reduceDabs(line, 0.1).size() == 2);
    line[12].width = line[12].height = 60.0;
    const auto bulged = fla::BrushStroke::reduceDabs(line, 0.1);
    CHECK(std::any_of(bulged.begin(), bulged.end(), [](const fla::BrushDab& d) { return d.width == 60.0; }));

    // Every dab left out lies within the tolerance of the sweep that stays.
    std::vector<fla::BrushSample> samples;
    for (int i = 0; i < 300; ++i)
        samples.push_back({i * 2.0, 60.0 * std::sin(i * 0.05), 0.6 + 0.4 * std::sin(i * 0.09), 0.0, 0.0, i * 5.0});
    auto brush = fla::BrushSettings::fluidDefaults();
    brush.size = 57.0;
    brush.taperStart = 20.0;
    brush.taperEnd = 30.0;
    const auto dabs = fla::BrushStroke::dabs(samples, brush, 1.0, true);
    const auto lean = fla::BrushStroke::reduceDabs(dabs, 0.1);
    CHECK(lean.size() * 4 < dabs.size() * 3);
    CHECK(lean.front().x == dabs.front().x && lean.back().x == dabs.back().x);
    for (const auto& d : dabs)
    {
        double nearest = 1.0e9;
        for (size_t i = 1; i < lean.size(); ++i)
        {
            const auto& a = lean[i - 1];
            const auto& b = lean[i];
            const double dx = b.x - a.x, dy = b.y - a.y;
            const double t = std::max(0.0, std::min(1.0, ((d.x - a.x) * dx + (d.y - a.y) * dy) / (dx * dx + dy * dy)));
            nearest = std::min(nearest, std::hypot(d.x - a.x - dx * t, d.y - a.y - dy * t) +
                std::fabs(d.width - a.width - (b.width - a.width) * t) * 0.5);
        }
        CHECK(nearest <= 0.1 + 1.0e-9);
    }

    // A flat tip that turns keeps the dabs that turn it.
    for (size_t i = 0; i < line.size(); ++i)
    {
        line[i].width = 40.0;
        line[i].height = 4.0;
        line[i].angle = 0.1 * static_cast<double>(i);
    }
    CHECK(fla::BrushStroke::reduceDabs(line, 0.1).size() > 10);
}

TEST(dense_brush_outlines_keep_their_corners_and_closure)
{
    std::vector<fla::Point> ring;
    for (int x = 0; x < 100; ++x)
        ring.emplace_back(x, x % 2 * 0.01);
    ring.emplace_back(100, 0);
    ring.emplace_back(100, 20);
    ring.emplace_back(0, 20);
    ring.emplace_back(0, 0);
    const auto lean = fla::BrushStroke::reduceOutline(ring, 0.1);
    CHECK(lean.size() == 5);
    CHECK(lean.front().x == lean.back().x && lean.front().y == lean.back().y);
    CHECK(lean[1].x == 100 && lean[1].y == 0);
    CHECK(lean[2].x == 100 && lean[2].y == 20);
    ring[55].y = -4.0;
    const auto pointed = fla::BrushStroke::reduceOutline(ring, 0.1);
    CHECK(std::any_of(pointed.begin(), pointed.end(), [](const fla::Point& p) { return p.y == -4.0; }));
}
