#pragma once

#include "behaviors.h"

#include "../data/point.h"

#include <functional>
#include <string>
#include <vector>

namespace fla {

/// Charts: the Chart shape operator draws numbers as columns, rows, lines,
/// areas or a pie inside the box a shape fills, with value labels, names,
/// grid lines and a legend. This works out where everything goes; the view
/// draws it. Every setting can be keyed or linked, and Values bound to a
/// data table. Free of Qt.
namespace charts {

/// The operator's id among the shape operators.
extern const char* const kOperator;

struct Settings
{
    std::string kind = "Columns";
    /// Each series, its values in order; one that is not a number (nan) is a
    /// gap.
    std::vector<std::vector<double>> series;
    /// Under each value, and beside each color.
    std::vector<std::string> categories;
    std::vector<std::string> names;
    /// 0xRRGGBB, one a series (a slice for a pie), round again past the last.
    std::vector<unsigned> colors;
    unsigned textColor = 0x404040;
    /// The top of the scale; 0 works it out.
    double max = 0.0;
    /// How much of the chart has been drawn, 0 to 1, and how far the values
    /// come in one after another rather than together, 0 to 1.
    double reveal = 1.0;
    double stagger = 0.5;
    /// The room between groups, 0 to 0.95 of one.
    double gap = 0.3;
    double corner = 0.0;
    double lineWidth = 3.0;
    bool dots = true;
    /// "Values", "Percent" or "None".
    std::string labels = "Values";
    std::string style = "Plain";
    int places = 0;
    std::string prefix;
    std::string suffix;
    std::string font;
    double textSize = 14.0;
    int grid = 4;
};

/// The operator's settings, for the Behaviors panel.
behaviors::Definition definition();
/// What \a applied sets on \a frame.
Settings settingsOf(const behaviors::Applied& applied, int frame);
/// The first Chart on \a list that is on; null when there is none.
const behaviors::Applied* chartOf(const std::vector<behaviors::Applied>& list);

/// Series written as text: values between commas or spaces, series between
/// semicolons or on lines of their own. A value that is not a number is a
/// gap.
std::vector<std::vector<double>> parseSeries(const std::string& text);
/// Names written as text: on lines of their own, or else between commas.
std::vector<std::string> parseNames(const std::string& text);

/// An area of one color: closed rings, a hole inside the ring round it.
struct Area
{
    std::vector<std::vector<Point>> rings;
    unsigned color = 0;
    double alpha = 1.0;
};

/// A line \a width wide, with round joins and ends.
struct Line
{
    std::vector<Point> points;
    unsigned color = 0;
    double width = 1.0;
    double alpha = 1.0;
};

struct Label
{
    std::string text;
    /// The middle of its height; across, its left end (-1), middle (0) or
    /// right end (1).
    Point at;
    int align = 0;
    unsigned color = 0;
    double alpha = 1.0;
};

/// What to draw: areas, then lines, then labels, each bottom first.
struct Drawing
{
    std::vector<Area> areas;
    std::vector<Line> lines;
    std::vector<Label> labels;
};

/// How wide a label is, at the settings' font and size.
using TextWidth = std::function<double(const std::string& text)>;

/// \a settings drawn in the box from \a left, \a top. Labels that would run
/// into one another are left out.
Drawing draw(const Settings& settings, double left, double top, double width, double height, const TextWidth& textWidth);

} // namespace charts

} // namespace fla
