// Data tables, charts, number styles, layout grids and guides, and pinning
// round words.

#include "test_util.h"

#include "../src/data/document.h"
#include "../src/data/fla_document.h"
#include "../src/data/frame.h"
#include "../src/data/layer.h"
#include "../src/data/static_text.h"
#include "../src/data/symbol.h"
#include "../src/data/symbol_instance.h"
#include "../src/data/timeline.h"
#include "../src/edit/charts.h"
#include "../src/edit/data_tables.h"
#include "../src/edit/layout_grid.h"
#include "../src/edit/number_format.h"
#include "../src/edit/property_links.h"
#include "../src/edit/shape_operators.h"
#include "../src/edit/templates.h"
#include "../src/edit/text_animators.h"
#include "../src/jsfl/behavior_engine.h"
#include "../src/jsfl/behavior_frames.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

namespace {

bool near(double a, double b, double tolerance = 1e-6)
{
    return std::fabs(a - b) <= tolerance;
}

const fla::charts::TextWidth kWidth = [](const std::string& text) { return 7.0 * static_cast<double>(text.size()); };

struct Bounds
{
    double left = 1e9, top = 1e9, right = -1e9, bottom = -1e9;
};

Bounds boundsOf(const fla::charts::Area& area)
{
    Bounds b;
    for (const auto& ring : area.rings)
        for (const fla::Point& p : ring)
        {
            b.left = std::min(b.left, p.x);
            b.right = std::max(b.right, p.x);
            b.top = std::min(b.top, p.y);
            b.bottom = std::max(b.bottom, p.y);
        }
    return b;
}

fla::charts::Settings plain(const char* kind, std::vector<std::vector<double>> series)
{
    fla::charts::Settings s;
    s.kind = kind;
    s.series = std::move(series);
    s.colors = {0xFF0000, 0x00FF00, 0x0000FF};
    s.labels = "None";
    s.grid = 0;
    return s;
}

bool hasLabel(const fla::charts::Drawing& d, const std::string& text)
{
    return std::any_of(d.labels.begin(), d.labels.end(), [&](const auto& each) { return each.text == text; });
}

} // namespace

TEST(numbers_are_written_in_styles)
{
    using fla::numbers::format;
    CHECK(format(1234.5, "Plain", 1) == "1234.5");
    CHECK(format(1234567.891, "Thousands", 2) == "1,234,567.89");
    CHECK(format(-999, "Thousands", 0) == "-999" && format(-1000, "Thousands", 0) == "-1,000");
    CHECK(format(1250, "Short", 1) == "1.3K" || format(1250, "Short", 1) == "1.2K");
    CHECK(format(999960, "Short", 1) == "1.0M" && format(12, "Short", 0) == "12");
    CHECK(format(65, "Time", 0) == "1:05" && format(3725, "Time", 0) == "1:02:05");
    CHECK(format(59.96, "Time", 1) == "1:00.0" && format(5.25, "Time", 2) == "0:05.25");
    CHECK(format(-0.2, "Plain", 0) == "0");
    CHECK(format(5, "Plain", 0, true) == "05" && format(5.5, "Plain", 1, true) == "05.5" && format(15, "Plain", 0, true) == "15");
    CHECK(format(std::numeric_limits<double>::quiet_NaN(), "Plain", 0).empty());

    double v = 0;
    CHECK(fla::numbers::parse("$1,234.50", v) && near(v, 1234.5));
    CHECK(fla::numbers::parse(" (20) ", v) && near(v, -20));
    CHECK(fla::numbers::parse("45 %", v) && near(v, 45));
    CHECK(fla::numbers::parse("\xE2\x82\xAC" "12", v) && near(v, 12));
    CHECK(fla::numbers::parse("-1.5e3", v) && near(v, -1500));
    CHECK(!fla::numbers::parse("", v) && !fla::numbers::parse("Q1", v) && !fla::numbers::parse("12 of 14", v) &&
        !fla::numbers::parse("1.2.3", v) && !fla::numbers::parse("-", v));
}

TEST(number_counter_takes_a_style)
{
    auto counter = fla::textanim::defaults("counter", 1);
    counter.params["value"] = "1234567";
    counter.params["style"] = "Thousands";
    counter.params["prefix"] = "$";
    std::string text;
    CHECK(fla::textanim::sourceTextOf({counter}, 0, text) && text == "$1,234,567");
    // One made before there were styles.
    counter.params.erase("style");
    CHECK(fla::textanim::sourceTextOf({counter}, 0, text) && text == "$1234567");
}

TEST(keyed_words_keep_their_marks)
{
    auto source = fla::textanim::defaults("sourcetext", 1);
    source.setKey("text", 0, "Wait; stop ~ 50%");
    source.setKey("text", 5, "%3B; is \"%25\"");
    source.setKey("text", 10, "");
    const auto words = [&source](int frame) {
        std::string out = "none";
        return fla::textanim::sourceTextOf({source}, frame, out) ? out : std::string("typed");
    };
    CHECK(words(0) == "Wait; stop ~ 50%" && words(7) == "%3B; is \"%25\"" && words(12).empty());
    const auto back = fla::behaviors::decode(fla::behaviors::encode({source}));
    CHECK(back.size() == 1 && back[0] == source);
    // As files had them before: a percent sign alone is itself.
    source.params["text"] = "@0=100%;5=20%30";
    CHECK(words(0) == "100%" && words(5) == "20%30");
    // Words may start with "@"; with nothing filled in, those typed show.
    source.params["text"] = "@phoenix";
    CHECK(words(0) == "@phoenix" && !source.keyed("text"));
    source.params["text"] = "";
    CHECK(words(0) == "typed");
    // Two series keyed stay two.
    auto chart = fla::shapeops::defaults(fla::charts::kOperator, 1);
    chart.setKey("values", 0, "1, 2; 3, 4");
    chart.setKey("values", 5, "2, 3; 4, 5");
    CHECK(fla::charts::settingsOf(chart, 5).series.size() == 2);
}

TEST(data_tables_read_csv_and_are_kept_on_the_document)
{
    namespace tables = fla::tables;
    const auto rows = tables::parse("\xEF\xBB\xBFMonth;Sales;Note\r\nJan;1,5;\"two\nlines; \"\"said\"\"\"\r\n\r\nFeb;;x\r\n");
    CHECK(rows.size() == 3 && rows[0].size() == 3 && rows[0][0] == "Month");
    CHECK(rows.size() == 3 && rows[1][1] == "1,5" && rows[1][2] == "two\nlines; \"said\"" && rows[2][1].empty());
    CHECK(tables::parse(tables::write(rows)) == rows);
    CHECK(tables::parse("").empty());

    fla::Document document(nullptr);
    document.extraAttributes = {{"other", "kept"}};
    tables::Table table;
    table.name = "Sales & \"more\"";
    table.file = "data/sales.csv";
    table.live = false;
    table.rows = rows;
    document.extraAttributes = tables::withTables(document, {table});
    const auto& read = tables::of(document);
    CHECK(read.size() == 1 && read[0].name == table.name && read[0].file == table.file && !read[0].live && read[0].rows == rows);
    document.extraAttributes = tables::withTables(document, {});
    CHECK(document.extraAttributes.size() == 1 && tables::of(document).empty());
}

TEST(settings_take_values_from_data_tables)
{
    namespace tables = fla::tables;
    fla::Document document(nullptr);
    auto* scene = new fla::Timeline(&document);
    document.timelines.push_back(scene);
    auto* layer = new fla::Layer(scene);
    scene->layers.push_back(layer);
    auto* frame = new fla::Frame(layer);
    frame->duration = 10;
    layer->frames.push_back(frame);
    auto* text = new fla::StaticText(frame);
    frame->elements.push_back(text);

    tables::Table table;
    table.name = "Sales";
    table.rows = {{"Month", "North", "South"}, {"Jan", "$1,200", "7"}, {"Feb", "", "8"}, {"Mar", "30", "9"}};
    document.extraAttributes = tables::withTables(document, {table});

    tables::Binding binding;
    binding.table = "Sales";
    binding.columns = {"North", "South"};
    tables::Binding back;
    CHECK(back.decode(binding.encode()) && back.columns == binding.columns && back.table == "Sales" && back.row == 0);
    std::string value, error;
    CHECK(tables::value(tables::of(document), binding, value, error) && value == "1200, nan, 30; 7, 8, 9");
    binding.columns = {"Month"};
    CHECK(tables::value(tables::of(document), binding, value, error) && value == "Jan\nFeb\nMar");
    binding.columns = {"North", "South"};
    binding.row = -1;
    CHECK(tables::value(tables::of(document), binding, value, error) && value == "North\nSouth");
    binding.columns = {"North"};
    binding.row = 1;
    CHECK(tables::value(tables::of(document), binding, value, error) && value == "$1,200");
    binding.number = true;
    CHECK(tables::value(tables::of(document), binding, value, error) && value == "1200");
    binding.row = 2;
    CHECK(!tables::value(tables::of(document), binding, value, error) && !error.empty());
    binding.row = 9;
    CHECK(!tables::value(tables::of(document), binding, value, error));
    binding.columns = {"East"};
    CHECK(!tables::value(tables::of(document), binding, value, error) && error.find("East") != std::string::npos);

    // On a stack: a counter's value from a cell, read as the frame is drawn.
    auto counter = fla::textanim::defaults("counter", 1);
    counter.params["value"] = "5";
    binding.columns = {"South"};
    binding.row = 3;
    counter.params[tables::bindingKey("value")] = binding.encode();
    std::string shown;
    CHECK(fla::textanim::sourceTextOf(fla::links::resolve(*text, {counter}, 0), 0, shown) && shown == "9");
    table.rows[3][2] = "11";
    document.extraAttributes = tables::withTables(document, {table});
    CHECK(fla::textanim::sourceTextOf(fla::links::resolve(*text, {counter}, 0), 0, shown) && shown == "11");
    // Its table gone, what the setting holds shows, and the reason is given.
    document.extraAttributes.clear();
    std::string problem;
    CHECK(fla::textanim::sourceTextOf(fla::links::resolve(*text, {counter}, 0, &problem), 0, shown) && shown == "5");
    CHECK(!problem.empty());
}

TEST(charts_draw_columns_and_stacks)
{
    using namespace fla::charts;
    auto d = draw(plain("Columns", {{1, 2, 4}}), 0, 0, 300, 100, kWidth);
    CHECK(d.areas.size() == 3);
    if (d.areas.size() == 3)
    {
        const double first = boundsOf(d.areas[0]).bottom - boundsOf(d.areas[0]).top;
        const double last = boundsOf(d.areas[2]).bottom - boundsOf(d.areas[2]).top;
        CHECK(near(last, first * 4, 0.01) && boundsOf(d.areas[2]).right <= 300.01);
    }
    // Stacked: the second series stands on the first.
    d = draw(plain("Stacked Columns", {{1, 2}, {3, 2}}), 0, 0, 200, 100, kWidth);
    CHECK(d.areas.size() == 4);
    for (const Area& lower : d.areas)
        for (const Area& upper : d.areas)
            if (lower.color == 0xFF0000 && upper.color == 0x00FF00 && near(boundsOf(lower).left, boundsOf(upper).left, 0.01))
                CHECK(near(boundsOf(upper).bottom, boundsOf(lower).top, 0.01));
    // A gap draws no column, and nothing goes outside the box while growing.
    const double gap = std::numeric_limits<double>::quiet_NaN();
    CHECK(draw(plain("Columns", {{1, gap, 4}}), 0, 0, 300, 100, kWidth).areas.size() == 2);
    auto growing = plain("Rows", {{1, 2, 4}});
    growing.reveal = 0;
    for (const Area& area : draw(growing, 0, 0, 300, 100, kWidth).areas)
        CHECK(boundsOf(area).right - boundsOf(area).left < 0.01);
    growing.reveal = 0.5;
    for (const Area& area : draw(growing, 0, 0, 300, 100, kWidth).areas)
        CHECK(boundsOf(area).right < 300.01);
}

TEST(charts_draw_lines_and_pies_with_labels)
{
    using namespace fla::charts;
    const double gap = std::numeric_limits<double>::quiet_NaN();
    auto line = plain("Line", {{1, 2, gap, 4, 5}});
    line.dots = false;
    CHECK(draw(line, 0, 0, 300, 100, kWidth).lines.size() == 2);
    auto pie = plain("Pie", {{1, 1, 2}});
    pie.labels = "Percent";
    auto d = draw(pie, 0, 0, 200, 200, kWidth);
    CHECK(d.areas.size() == 3 && hasLabel(d, "50%") && hasLabel(d, "25%"));
    pie.kind = "Donut";
    d = draw(pie, 0, 0, 200, 200, kWidth);
    CHECK(d.areas.size() == 3);
    auto columns = plain("Columns", {{1500, 2500}});
    columns.labels = "Values";
    columns.style = "Thousands";
    columns.prefix = "$";
    columns.categories = {"Jan", "Feb"};
    columns.names = {"North"};
    d = draw(columns, 0, 0, 400, 200, kWidth);
    CHECK(hasLabel(d, "$1,500") && hasLabel(d, "$2,500") && hasLabel(d, "Jan"));
    // Nothing to draw, or nowhere to draw it, is nothing.
    for (const char* kind : {"Columns", "Stacked Columns", "Rows", "Stacked Rows", "Line", "Area", "Stacked Area", "Pie", "Donut"})
    {
        CHECK(draw(plain(kind, {}), 0, 0, 100, 100, kWidth).areas.empty());
        draw(plain(kind, {{0, 0}}), 0, 0, 100, 100, kWidth);
        draw(plain(kind, {{-1, 3}, {2}}), 0, 0, 0, 0, kWidth);
        for (const Area& area : draw(plain(kind, {{1, 3, 2}, {2, 1, 4}}), 10, 20, 300, 100, kWidth).areas)
            for (const auto& ring : area.rings)
                for (const fla::Point& p : ring)
                    CHECK(std::isfinite(p.x) && std::isfinite(p.y) && p.x > 9.9 && p.x < 310.1 && p.y > 19.9 && p.y < 120.1);
    }
}

TEST(charts_take_their_settings_from_the_operator)
{
    using namespace fla::charts;
    auto chart = fla::shapeops::defaults(kOperator, 1);
    CHECK(chart.type == kOperator && chartOf({chart}) != nullptr);
    chart.params["values"] = "10, 20";
    chart.params["values2"] = "20, 40";
    chart.setKey("morph", 0, "0");
    chart.setKey("morph", 10, "100");
    const Settings start = settingsOf(chart, 0);
    const Settings end = settingsOf(chart, 10);
    CHECK(start.series.size() == 1 && start.series[0].size() == 2 && near(start.series[0][1], 20));
    CHECK(end.series.size() == 1 && end.series[0].size() == 2 && near(end.series[0][1], 40));
    chart.enabled = false;
    CHECK(chartOf({chart}) == nullptr);
    const auto series = parseSeries("1 2, 3; 4,nan,6");
    CHECK(series.size() == 2 && series[0].size() == 3 && series[1].size() == 3 && std::isnan(series[1][1]));
    CHECK(parseNames("Jan, Feb").size() == 2 && parseNames("Jan, 2026\nFeb, 2026").size() == 2);
}

TEST(layout_sets_boxes_in_a_grid_and_makes_guides)
{
    using namespace fla::layout;
    // Drawn out of order: two rows of two.
    const std::vector<Box> boxes = {{100, 100, 20, 20}, {0, 0, 40, 10}, {0, 105, 10, 10}, {90, 2, 20, 20}};
    CHECK((readingOrder(boxes) == std::vector<size_t>{1, 3, 2, 0}) && firstRowCount(boxes) == 2);
    Grid grid;
    grid.columns = 2;
    grid.gapX = 10;
    grid.gapY = 5;
    grid.alignX = 0;
    grid.alignY = 0;
    fla::Point size;
    const auto moves = gridMoves(boxes, grid, &size);
    CHECK(near(boxes[1].left + moves[1].x, 0) && near(boxes[3].left + moves[3].x, 50) && near(boxes[0].left + moves[0].x, 50));
    CHECK(near(boxes[0].top + moves[0].y, 25) && near(boxes[2].top + moves[2].y, 25));
    CHECK(near(size.x, 70) && near(size.y, 45));
    grid.even = true;
    gridMoves(boxes, grid, &size);
    CHECK(near(size.x, 90) && near(size.y, 45));
    CHECK(gridMoves({}, grid).empty() && firstRowCount({}) == 0);

    CHECK((layoutGuides(500, 50, 50, 2, 20) == std::vector<double>{50, 240, 260, 450}));
    CHECK((layoutGuides(500, 50, 50, 2, 0) == std::vector<double>{50, 250, 450}));
    CHECK((layoutGuides(500, 50, 50, 1, 20) == std::vector<double>{50, 450}));
    CHECK(layoutGuides(500, 0, 0, 1, 0).empty() && layoutGuides(80, 50, 50, 2, 0).empty() && layoutGuides(100, 0, 0, 12, 20).empty());
}

TEST(pins_fit_round_words)
{
    namespace tpl = fla::templates;
    fla::SymbolInstance instance(nullptr);
    tpl::Pin pin;
    pin.text = "Captions";
    pin.mode = "fit";
    pin.layer = true;
    pin.padX = 12.5;
    pin.padY = -3;
    pin.ease = 6;
    pin.letters = true;
    instance.extraAttributes = tpl::withPin(instance, pin);
    const tpl::Pin read = tpl::pinOf(instance);
    CHECK(read.fit() && read.layer && read.text == "Captions" && near(read.padX, 12.5) && near(read.padY, -3) && read.ease == 6 &&
        read.letters);
    // The drawing's box lands round the words with the room asked for.
    pin.padX = 10;
    pin.padY = 5;
    const fla::Transform t = tpl::fitted(pin, -50, -20, 100, 40, 200, 100, 380, 130);
    CHECK(near(t.m11 * -50 + t.tx, 190) && near(t.m11 * 50 + t.tx, 390));
    CHECK(near(t.m22 * -20 + t.ty, 95) && near(t.m22 * 20 + t.ty, 135));

    // The text a pin names: a field by name, or any text on a layer.
    fla::Timeline timeline(nullptr);
    auto* layer = new fla::Layer(&timeline);
    layer->name = "Captions";
    timeline.layers.push_back(layer);
    auto* frame = new fla::Frame(layer);
    frame->index = 5;
    frame->duration = 5;
    layer->frames.push_back(frame);
    auto* text = new fla::StaticText(frame);
    frame->elements.push_back(text);
    CHECK(tpl::pinnedText(timeline, pin, 7) == text && !tpl::pinnedText(timeline, pin, 4) && !tpl::pinnedText(timeline, pin, 10));
    pin.layer = false;
    pin.text = "title";
    CHECK(!tpl::pinnedText(timeline, pin, 7));
    text->instanceName = "title";
    CHECK(tpl::pinnedText(timeline, pin, 7) == text);
}

TEST(flow_layout_measures_drawings)
{
    using namespace fla::behaviors;
    Engine engine;
    engine.addBuiltIns();
    auto flow = engine.defaults("flowlayout", 1);
    flow.params["widths"] = "";
    flow.params["width"] = "100";
    flow.params["gap"] = "10";
    flow.params["step"] = "50";
    flow.params["align"] = "Left";
    Moment moment;
    moment.frameRate = 24;
    moment.end = 10;
    moment.drawings = 4;
    // The second frame is empty; the others are 40, 50 and 60 wide.
    moment.reach = [](int drawing, double& left, double& right) {
        left = -10;
        right = 20 + 10 * drawing + (drawing ? 0 : 10);
        return drawing != 1;
    };
    const Copies copies = engine.evaluate({flow}, moment);
    CHECK(copies.size() == 3);
    if (copies.size() == 3)
    {
        CHECK(copies[0].hold == 0 && near(copies[0].x, 10) && near(copies[0].y, 0));
        CHECK(copies[1].hold == 2 && near(copies[1].x, 60) && near(copies[1].y, 0));
        CHECK(copies[2].hold == 3 && near(copies[2].x, 10) && near(copies[2].y, 50));
    }
    moment.reach = nullptr;
    CHECK(engine.evaluate({flow}, moment).empty());

    auto bars = engine.defaults("barchart", 1);
    bars.params["values"] = "1, nan, 4";
    CHECK(engine.evaluate({bars}, moment).size() == 3);
}
