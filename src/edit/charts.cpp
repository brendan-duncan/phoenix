#include "charts.h"

#include "number_format.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace fla::charts {

const char* const kOperator = "chart";

namespace {

using behaviors::Applied;
using behaviors::ParamSpec;

constexpr double kPi = 3.14159265358979323846;
constexpr size_t kMostValues = 1000;
constexpr size_t kMostSeries = 50;
const char* const kColors = "#2A78D6, #1BAF7A, #EDA100, #E34948, #4A3AA7, #E87BA4, #EB6834, #008300";

ParamSpec spec(const char* name, const char* label, const char* type, const std::string& text)
{
    ParamSpec made;
    made.name = name;
    made.label = label;
    made.type = type;
    made.text = text;
    return made;
}

ParamSpec number(const char* name, const char* label, double value, double min, double max, double step)
{
    char text[32];
    std::snprintf(text, sizeof(text), "%.10g", value);
    ParamSpec made = spec(name, label, "number", text);
    made.value = value;
    made.min = min;
    made.max = max;
    made.step = step;
    return made;
}

ParamSpec choice(const char* name, const char* label, std::vector<std::string> choices)
{
    ParamSpec made = spec(name, label, "choice", choices.front());
    made.choices = std::move(choices);
    return made;
}

bool colorOf(const std::string& text, unsigned& color)
{
    const size_t hash = text.find('#');
    if (hash == std::string::npos || text.size() < hash + 7)
        return false;
    const std::string digits = text.substr(hash + 1, 6);
    char* end = nullptr;
    const unsigned long read = std::strtoul(digits.c_str(), &end, 16);
    if (end != digits.c_str() + 6)
        return false;
    color = static_cast<unsigned>(read);
    return true;
}

std::string trimmed(const std::string& text)
{
    const size_t from = text.find_first_not_of(" \t\r\n");
    return from == std::string::npos ? std::string() : text.substr(from, text.find_last_not_of(" \t\r\n") - from + 1);
}

std::vector<std::string> split(const std::string& text, const char* marks)
{
    std::vector<std::string> parts;
    size_t from = 0;
    for (;;)
    {
        const size_t at = text.find_first_of(marks, from);
        parts.push_back(trimmed(text.substr(from, at == std::string::npos ? at : at - from)));
        if (at == std::string::npos)
            return parts;
        from = at + 1;
    }
}

/// Text over \a color: dark on a light one, white on a dark one.
unsigned over(unsigned color)
{
    const double light = 0.299 * (color >> 16 & 0xFF) + 0.587 * (color >> 8 & 0xFF) + 0.114 * (color & 0xFF);
    return light > 150.0 ? 0x202020 : 0xFFFFFF;
}

/// The step from one grid line to the next: 1, 2, 2.5 or 5 of a power of
/// ten, the first that reaches \a size in \a lines steps.
double niceStep(double size, int lines)
{
    const double raw = size / std::max(1, lines);
    if (!(raw > 0.0) || !std::isfinite(raw))
        return 1.0;
    const double power = std::pow(10.0, std::floor(std::log10(raw)));
    for (double step : {1.0, 2.0, 2.5, 5.0})
        if (step * power >= raw * (1.0 - 1e-9))
            return step * power;
    return 10.0 * power;
}

struct Box
{
    double left = 0.0, top = 0.0, right = 0.0, bottom = 0.0;
    bool meets(const Box& o) const { return left < o.right && o.left < right && top < o.bottom && o.top < bottom; }
};

/// A bar from \a a to \a b, its corners at the far end (b's) rounded.
/// \a upright bars run down the page, the others across it.
std::vector<Point> bar(double a, double b, double side, double thickness, double corner, bool upright)
{
    const double way = b < a ? -1.0 : 1.0;
    const double r = std::min({corner, thickness / 2.0, std::abs(b - a)});
    std::vector<Point> points;
    const auto add = [&](double along, double across) {
        points.push_back(upright ? Point(across, along) : Point(along, across));
    };
    add(a, side);
    if (r <= 0.0)
    {
        add(b, side);
        add(b, side + thickness);
    }
    else
    {
        constexpr int kSteps = 8;
        for (int i = 0; i <= kSteps; ++i)
        {
            const double t = i * kPi / 2.0 / kSteps;
            add(b - way * r * (1.0 - std::sin(t)), side + r * (1.0 - std::cos(t)));
        }
        for (int i = 0; i <= kSteps; ++i)
        {
            const double t = i * kPi / 2.0 / kSteps;
            add(b - way * r * (1.0 - std::cos(t)), side + thickness - r * (1.0 - std::sin(t)));
        }
    }
    add(a, side + thickness);
    return points;
}

class Drawer
{
public:
    Drawer(const Settings& settings, Box box, const TextWidth& textWidth)
        : _s(settings)
        , _box(box)
        , _whole(box)
        , _textWidth(textWidth)
        , _reveal(std::clamp(settings.reveal, 0.0, 1.0))
    {
        for (const auto& series : _s.series)
            _count = std::max(_count, series.size());
    }

    Drawing run()
    {
        if (_count == 0 || _box.right <= _box.left || _box.bottom <= _box.top)
            return {};
        if (_s.kind == "Pie" || _s.kind == "Donut")
            pie();
        else
            graph();
        return std::move(_out);
    }

private:
    const Settings& _s;
    Box _box;
    const Box _whole;
    const TextWidth& _textWidth;
    const double _reveal;
    size_t _count = 0;
    Drawing _out;
    std::vector<Box> _taken;

    double at(size_t series, size_t index) const
    {
        const auto& values = _s.series[series];
        return index < values.size() ? values[index] : std::numeric_limits<double>::quiet_NaN();
    }

    unsigned color(size_t index) const { return _s.colors.empty() ? 0x2A78D6 : _s.colors[index % _s.colors.size()]; }

    /// How far value \a index of \a count has come in, eased to a stop.
    double progress(size_t index, size_t count) const
    {
        const double stagger = std::clamp(_s.stagger, 0.0, 1.0);
        // Each takes this much of the whole; the last ends at the end.
        const double takes = 1.0 - stagger * (1.0 - 1.0 / static_cast<double>(std::max<size_t>(1, count)));
        const double starts = count > 1 ? (1.0 - takes) * static_cast<double>(index) / static_cast<double>(count - 1) : 0.0;
        const double t = std::clamp((_reveal - starts) / takes, 0.0, 1.0);
        return 1.0 - (1.0 - t) * (1.0 - t) * (1.0 - t);
    }

    std::string written(double value) const
    {
        // The sign before the prefix: -$5, not $-5.
        const std::string text = numbers::format(value, _s.style, _s.places);
        return text.empty() ? text
            : text[0] == '-' ? "-" + _s.prefix + text.substr(1) + _s.suffix
                             : _s.prefix + text + _s.suffix;
    }

    /// A grid line's number, with the places its step needs.
    std::string tick(double value, double step) const
    {
        int places = _s.places;
        if (_s.style != "Short" && _s.style != "Time")
            while (places < 6 && std::abs(step * std::pow(10.0, places) - std::round(step * std::pow(10.0, places))) > 1e-6)
                ++places;
        else if (_s.style == "Short" && places == 0)
        {
            double unit = std::max(std::abs(value), step);
            double part = step;
            for (; unit >= 1000.0; unit /= 1000.0)
                part /= 1000.0;
            places = std::abs(part - std::round(part)) > 1e-6 ? 1 : 0;
        }
        const std::string text = numbers::format(value, _s.style, places);
        return !text.empty() && text[0] == '-' ? "-" + _s.prefix + text.substr(1) + _s.suffix : _s.prefix + text + _s.suffix;
    }

    double widthOf(const std::string& text) const
    {
        return _textWidth ? _textWidth(text) : 0.55 * _s.textSize * static_cast<double>(text.size());
    }

    Box boxOf(const std::string& text, Point where, int align) const
    {
        const double width = widthOf(text);
        const double left = where.x - width * (align + 1) / 2.0;
        return {left, where.y - _s.textSize * 0.55, left + width, where.y + _s.textSize * 0.55};
    }

    /// Adds a label unless it would cover another or leave the box.
    bool label(const std::string& text, Point where, int align, unsigned color, double alpha = 1.0)
    {
        if (text.empty() || alpha <= 0.0 || _s.textSize <= 0.0)
            return false;
        const Box box = boxOf(text, where, align);
        const double slack = 1.0;
        if (box.left < _whole.left - slack || box.right > _whole.right + slack || box.top < _whole.top - slack ||
            box.bottom > _whole.bottom + slack ||
            std::any_of(_taken.begin(), _taken.end(), [&box](const Box& each) { return each.meets(box); }))
            return false;
        _taken.push_back(box);
        _out.labels.push_back({text, where, align, color, alpha});
        return true;
    }

    /// The names and their colors in rows along the top, which the chart
    /// then starts below.
    void legend(const std::vector<std::string>& names)
    {
        const double size = _s.textSize;
        const double swatch = size * 0.7;
        const double row = size * 1.6;
        if (size <= 0.0 || std::all_of(names.begin(), names.end(), [](const std::string& n) { return n.empty(); }))
            return;
        double x = _box.left;
        double y = _box.top;
        for (size_t i = 0; i < names.size(); ++i)
        {
            if (names[i].empty())
                continue;
            const double width = swatch + size * 0.4 + widthOf(names[i]);
            if (x > _box.left && x + width > _box.right)
            {
                x = _box.left;
                y += row;
            }
            // No more rows than leave the chart most of the box.
            if (y + row > _whole.top + (_whole.bottom - _whole.top) * 0.4)
                break;
            const double middle = y + size * 0.55;
            if (!label(names[i], Point(x + swatch + size * 0.4, middle), -1, _s.textColor))
                continue;
            _out.areas.push_back({{{Point(x, middle - swatch / 2.0), Point(x + swatch, middle - swatch / 2.0),
                                      Point(x + swatch, middle + swatch / 2.0), Point(x, middle + swatch / 2.0)}},
                color(i), 1.0});
            x += width + size * 1.2;
        }
        if (!_taken.empty())
            _box.top = y + row;
    }

    void graph()
    {
        const bool rows = _s.kind == "Rows" || _s.kind == "Stacked Rows";
        const bool stacked = _s.kind.compare(0, 7, "Stacked") == 0;
        const bool lines = _s.kind == "Line" || _s.kind == "Area" || _s.kind == "Stacked Area";
        const size_t seriesCount = _s.series.size();
        const double size = std::max(0.0, _s.textSize);
        const bool labels = _s.labels != "None";
        if (seriesCount > 1 || !_s.names.empty())
        {
            std::vector<std::string> names = _s.names;
            names.resize(std::min(seriesCount, names.size()));
            legend(names);
        }

        // How far the values reach either side of nothing.
        double low = 0.0;
        double high = 0.0;
        for (size_t i = 0; i < _count; ++i)
        {
            double up = 0.0;
            double down = 0.0;
            for (size_t s = 0; s < seriesCount; ++s)
            {
                const double value = at(s, i);
                if (!std::isfinite(value))
                    continue;
                if (stacked)
                    (value < 0.0 ? down : up) += value;
                else
                {
                    up = std::max(up, value);
                    down = std::min(down, value);
                }
            }
            high = std::max(high, up);
            low = std::min(low, down);
        }
        if (_s.max > 0.0)
        {
            high = _s.max;
            low = std::max(low, -_s.max);
        }
        if (high <= low)
            high = low + 1.0;
        const int grid = std::clamp(_s.grid, 0, 20);
        const double step = niceStep(high - low, grid);
        if (grid > 0 && _s.max <= 0.0)
        {
            high = std::ceil(high / step - 1e-9) * step;
            low = std::floor(low / step + 1e-9) * step;
        }

        // Room for the names, the scale's numbers and the values past the
        // ends of the bars.
        double widestTick = 0.0;
        std::vector<double> ticks;
        if (grid > 0)
            for (double value = std::ceil(low / step - 1e-9) * step; value <= high + step * 1e-6 && ticks.size() < 64; value += step)
            {
                ticks.push_back(std::abs(value) < step * 1e-6 ? 0.0 : value);
                widestTick = std::max(widestTick, widthOf(tick(ticks.back(), step)));
            }
        double widestCategory = 0.0;
        for (size_t i = 0; i < std::min(_count, _s.categories.size()); ++i)
            widestCategory = std::max(widestCategory, widthOf(_s.categories[i]));
        const bool named = widestCategory > 0.0 && size > 0.0;
        double widestValue = 0.0;
        if (labels && !stacked)
            for (size_t s = 0; s < seriesCount; ++s)
                for (size_t i = 0; i < _count; ++i)
                    if (std::isfinite(at(s, i)))
                        widestValue = std::max(widestValue, widthOf(shown(s, i, 1.0)));
        Box plot = _box;
        const double pad = size * 0.5;
        const double third = (_whole.right - _whole.left) / 3.0;
        if (rows)
        {
            if (named)
                plot.left += std::min(third, widestCategory + pad);
            plot.bottom -= ticks.empty() || size <= 0.0 ? 0.0 : size * 1.5;
            if (widestValue > 0.0)
            {
                plot.right -= std::min(third, widestValue + pad);
                if (low < 0.0)
                    plot.left += std::min(third, widestValue + pad);
            }
            else if (!ticks.empty())
                plot.right -= std::min(third, widestTick / 2.0);
        }
        else
        {
            if (!ticks.empty() && size > 0.0)
                plot.left += std::min(third, widestTick + pad);
            if (named)
                plot.bottom -= size * 1.5;
            if (widestValue > 0.0)
            {
                plot.top += size * 1.4;
                if (low < 0.0)
                    plot.bottom -= size * 1.4;
            }
            else if (!ticks.empty())
                plot.top += size * 0.55;
        }
        const double breadth = rows ? plot.bottom - plot.top : plot.right - plot.left;
        if (plot.right <= plot.left || plot.bottom <= plot.top)
            return;
        const auto along = [&](double value) {
            const double t = (std::clamp(value, low, high) - low) / (high - low);
            return rows ? plot.left + t * (plot.right - plot.left) : plot.bottom - t * (plot.bottom - plot.top);
        };

        for (double value : ticks)
        {
            const double where = along(value);
            // An area a pixel wide, so the bars and lines go over it.
            const Box line = rows ? Box{where - 0.5, plot.top, where + 0.5, plot.bottom}
                                  : Box{plot.left, where - 0.5, plot.right, where + 0.5};
            _out.areas.push_back({{{Point(line.left, line.top), Point(line.right, line.top), Point(line.right, line.bottom),
                                      Point(line.left, line.bottom)}},
                _s.textColor, value == 0.0 ? 0.6 : 0.18});
            if (rows)
                label(tick(value, step), Point(where, _whole.bottom - size * 0.55), 0, _s.textColor, 0.75);
            else
                label(tick(value, step), Point(plot.left - pad, where), 1, _s.textColor, 0.75);
        }

        const double slot = breadth / static_cast<double>(_count);
        const double start = rows ? plot.top : plot.left;
        // A line's points stand in the middle of the slots the names are in.
        const auto middle = [&](size_t i) { return start + slot * (static_cast<double>(i) + 0.5); };
        for (size_t i = 0; i < std::min(_count, _s.categories.size()); ++i)
        {
            if (rows)
                label(_s.categories[i], Point(_box.left + std::min(third, widestCategory), middle(i)), 1, _s.textColor);
            else
                label(_s.categories[i], Point(middle(i), _whole.bottom - size * 0.55), 0, _s.textColor);
        }

        if (lines)
            curves(stacked, along, middle, plot.left, plot.right);
        else
            bars(rows, stacked, along, start, slot);
    }

    /// The label of a value that is \a t of the way in: it counts up.
    std::string shown(size_t series, size_t index, double t) const
    {
        const double value = at(series, index);
        if (_s.labels != "Percent")
            return written(value * t);
        // Its share of the values at its place, or of its series when alone.
        double total = 0.0;
        if (_s.series.size() > 1)
        {
            for (size_t s = 0; s < _s.series.size(); ++s)
                if (std::isfinite(at(s, index)))
                    total += std::abs(at(s, index));
        }
        else
            for (double each : _s.series[series])
                if (std::isfinite(each))
                    total += std::abs(each);
        return total > 0.0 ? numbers::format(100.0 * value * t / total, "Plain", _s.places) + "%" : std::string();
    }

    template <typename Along>
    void bars(bool rows, bool stacked, const Along& along, double start, double slot)
    {
        const size_t seriesCount = _s.series.size();
        const double group = slot * (1.0 - std::clamp(_s.gap, 0.0, 0.95));
        const double thickness = stacked ? group : group / static_cast<double>(seriesCount);
        const double size = _s.textSize;
        struct Wanted
        {
            std::string text;
            Point at;
            int align;
            unsigned color;
        };
        std::vector<Wanted> wanted;
        for (size_t i = 0; i < _count; ++i)
        {
            const double t = progress(i, _count);
            if (t <= 0.0)
                continue;
            double up = 0.0;
            double down = 0.0;
            // The outermost of a stack is the one with rounded corners.
            size_t outer[2] = {seriesCount, seriesCount};
            for (size_t s = 0; s < seriesCount; ++s)
                if (std::isfinite(at(s, i)) && at(s, i) != 0.0)
                    outer[at(s, i) < 0.0] = s;
            for (size_t s = 0; s < seriesCount; ++s)
            {
                const double value = at(s, i);
                if (!std::isfinite(value))
                    continue;
                double& base = value < 0.0 ? down : up;
                const double from = along(stacked ? base : 0.0);
                if (stacked)
                    base += value * t;
                const double to = along(stacked ? base : value * t);
                const double side = start + slot * static_cast<double>(i) + (slot - group) / 2.0 +
                    (stacked ? 0.0 : thickness * static_cast<double>(s));
                if (std::abs(to - from) > 1e-6)
                    _out.areas.push_back({{bar(from, to, side, thickness,
                                              !stacked || outer[value < 0.0] == s ? _s.corner : 0.0, !rows)},
                        color(s), 1.0});
                if (_s.labels == "None")
                    continue;
                const double across = side + thickness / 2.0;
                const std::string text = shown(s, i, t);
                if (stacked)
                {
                    // Inside its part, when it fits.
                    const double room = rows ? widthOf(text) + size * 0.4 : size * 1.15;
                    const double middle = (from + to) / 2.0;
                    if (std::abs(to - from) >= room && (rows ? thickness >= size * 1.1 : thickness >= widthOf(text)))
                        wanted.push_back({text, rows ? Point(middle, across) : Point(across, middle), 0, over(color(s))});
                }
                else if (rows)
                    wanted.push_back({text, Point(to + (value < 0.0 ? -0.35 : 0.35) * size, across), value < 0.0 ? 1 : -1,
                        _s.textColor});
                else
                    wanted.push_back({text, Point(across, to + (value < 0.0 ? 0.75 : -0.75) * size), 0, _s.textColor});
            }
        }
        for (const Wanted& each : wanted)
            label(each.text, each.at, each.align, each.color);
    }

    template <typename Along, typename Middle>
    void curves(bool stacked, const Along& along, const Middle& middle, double left, double right)
    {
        const bool filled = _s.kind != "Line";
        const size_t seriesCount = _s.series.size();
        // Drawn on from the left: a stretch at a time, so a line and its
        // area end at the same place.
        const double first = middle(0);
        const double last = middle(_count - 1);
        const double end = _count > 1 ? first + (last - first) * _reveal : first;
        std::vector<double> below(_count, 0.0);
        struct Run
        {
            std::vector<Point> top;
            std::vector<Point> bottom;
        };
        struct Mark
        {
            Point at;
            size_t series;
            size_t index;
        };
        std::vector<Mark> marks;
        std::vector<Line> drawn;
        for (size_t s = 0; s < seriesCount; ++s)
        {
            std::vector<Run> runs(1);
            for (size_t i = 0; i < _count; ++i)
            {
                double value = at(s, i);
                // A stack goes on past a gap: one that is not there adds
                // nothing.
                if (stacked && !std::isfinite(value))
                    value = 0.0;
                if (!std::isfinite(value))
                {
                    if (!runs.back().top.empty())
                        runs.emplace_back();
                    continue;
                }
                const double base = stacked ? below[i] : 0.0;
                if (stacked)
                    below[i] += value;
                const Point top(middle(i), along(base + value));
                runs.back().top.push_back(top);
                runs.back().bottom.push_back(Point(middle(i), along(base)));
                if (_reveal > 0.0 && top.x <= end + 1e-6 && std::isfinite(at(s, i)))
                    marks.push_back({top, s, i});
            }
            for (Run& run : runs)
            {
                cut(run.top, end);
                cut(run.bottom, end);
                if (_reveal <= 0.0 || run.top.empty())
                    continue;
                if (filled && run.top.size() > 1)
                {
                    std::vector<Point> ring = run.top;
                    ring.insert(ring.end(), run.bottom.rbegin(), run.bottom.rend());
                    _out.areas.push_back({{ring}, color(s), stacked ? 0.85 : 0.35});
                }
                if (run.top.size() > 1 && _s.lineWidth > 0.0)
                    drawn.push_back({run.top, color(s), _s.lineWidth, 1.0});
            }
        }
        _out.lines.insert(_out.lines.end(), drawn.begin(), drawn.end());
        const double radius = std::max(2.0, _s.lineWidth * 1.5);
        for (const Mark& mark : marks)
        {
            // A point alone shows as a dot whether or not dots are on.
            const bool alone = !std::isfinite(mark.index > 0 ? at(mark.series, mark.index - 1) : std::nan("")) &&
                !std::isfinite(at(mark.series, mark.index + 1));
            if (_s.dots || (alone && !stacked))
                // A line from a point to itself, with round ends, is a dot.
                _out.lines.push_back({{mark.at, mark.at}, color(mark.series), radius * 2.0, 1.0});
        }
        if (_s.labels == "None")
            return;
        for (const Mark& mark : marks)
        {
            const std::string text = shown(mark.series, mark.index, 1.0);
            const double half = widthOf(text) / 2.0;
            // Over the point, moved in from the sides of the chart.
            const double x = left + half <= right - half ? std::clamp(mark.at.x, left + half, right - half) : mark.at.x;
            const double away = radius + _s.textSize * 0.65;
            if (!label(text, Point(x, mark.at.y - away), 0, _s.textColor))
                label(text, Point(x, mark.at.y + away), 0, _s.textColor);
        }
    }

    /// \a points up to \a end across.
    static void cut(std::vector<Point>& points, double end)
    {
        size_t keep = 0;
        while (keep < points.size() && points[keep].x <= end + 1e-9)
            ++keep;
        if (keep > 0 && keep < points.size())
        {
            const Point a = points[keep - 1];
            const Point b = points[keep];
            const double t = (end - a.x) / (b.x - a.x);
            points[keep] = Point(end, a.y + (b.y - a.y) * t);
            if (t > 1e-9)
                ++keep;
        }
        points.resize(keep);
    }

    void pie()
    {
        // One series: a slice each. Nothing below nothing can be a slice.
        std::vector<double> values;
        double total = 0.0;
        for (size_t i = 0; i < _s.series.front().size(); ++i)
        {
            const double value = at(0, i);
            values.push_back(std::isfinite(value) ? std::max(0.0, value) : 0.0);
            total += values.back();
        }
        std::vector<std::string> names = _s.categories.empty() ? _s.names : _s.categories;
        names.resize(std::min(names.size(), values.size()));
        legend(names);
        if (total <= 0.0)
            return;
        const double cx = (_box.left + _box.right) / 2.0;
        const double cy = (_box.top + _box.bottom) / 2.0;
        const double radius = std::min(_box.right - _box.left, _box.bottom - _box.top) / 2.0;
        const double hole = _s.kind == "Donut" ? radius * 0.58 : 0.0;
        const double shownTurn = 1.0 - std::pow(1.0 - _reveal, 3.0);
        const auto on = [&](double turn, double r) {
            const double angle = (turn - 0.25) * 2.0 * kPi;
            return Point(cx + r * std::cos(angle), cy + r * std::sin(angle));
        };
        double from = 0.0;
        for (size_t i = 0; i < values.size(); ++i)
        {
            const double share = values[i] / total;
            const double to = std::min(from + share, shownTurn);
            if (to - from > 1e-9)
            {
                const int steps = std::max(2, static_cast<int>(std::ceil((to - from) * 128.0)));
                Area slice;
                slice.color = color(i);
                std::vector<Point> outside;
                std::vector<Point> inside;
                for (int k = 0; k <= steps; ++k)
                {
                    const double turn = from + (to - from) * k / steps;
                    outside.push_back(on(turn, radius));
                    if (hole > 0.0)
                        inside.push_back(on(turn, hole));
                }
                if (hole > 0.0)
                    outside.insert(outside.end(), inside.rbegin(), inside.rend());
                else if (to - from < 1.0 - 1e-9)
                    outside.push_back(Point(cx, cy));
                slice.rings.push_back(std::move(outside));
                _out.areas.push_back(std::move(slice));
                if (_s.labels != "None" && to >= from + share - 1e-9)
                {
                    // In the slice, where it is wide enough to hold it.
                    const std::string text = _s.labels == "Percent"
                        ? numbers::format(100.0 * share, "Plain", _s.places) + "%" : written(values[i]);
                    const double r = hole > 0.0 ? (radius + hole) / 2.0 : radius * 0.65;
                    const double across = 2.0 * r * std::sin(std::min(0.5, share) * kPi);
                    if (across >= std::min(widthOf(text), radius * 0.5) && (hole <= 0.0 || radius - hole >= _s.textSize))
                        label(text, on(from + share / 2.0, r), 0, over(color(i)));
                }
            }
            from += share;
            if (from >= shownTurn)
                break;
        }
    }
};

} // namespace

behaviors::Definition definition()
{
    behaviors::Definition made;
    made.id = kOperator;
    made.name = "Chart";
    made.description = "Draws numbers as a chart in the shape's place, filling its box: columns, stacks, lines, areas or a "
                       "pie, with labels. Separate series with semicolons, or use Data to take columns of a table. Key "
                       "Reveal to draw it on.";
    made.builtIn = true;
    ParamSpec colors = spec("colors", "Series colors", "text", kColors);
    ParamSpec dots = spec("dots", "Dots on lines", "checkbox", "true");
    dots.value = 1.0;
    made.params = {
        choice("kind", "Chart", {"Columns", "Stacked Columns", "Rows", "Stacked Rows", "Line", "Area", "Stacked Area", "Pie", "Donut"}),
        spec("values", "Values", "text", "12, 30, 22, 40, 18"),
        spec("categories", "Names of values", "text", ""),
        spec("names", "Names of series", "text", ""),
        colors,
        number("reveal", "Reveal (percent)", 100, 0, 100, 0.5),
        number("stagger", "One after another (percent)", 50, 0, 100, 1),
        spec("values2", "Change to values", "text", ""),
        number("morph", "Change (percent)", 0, 0, 100, 0.5),
        number("max", "Maximum (0 auto)", 0, 0, 1000000000, 0.01),
        number("gap", "Gap between bars (percent)", 30, 0, 95, 1),
        number("corner", "Corner radius (pixels)", 0, 0, 500, 0.5),
        number("line", "Line width (pixels)", 3, 0, 200, 0.5),
        dots,
        number("grid", "Grid lines (0 off)", 4, 0, 20, 1),
        choice("labels", "Labels", {"Values", "Percent", "None"}),
        choice("style", "Number style", numbers::styles()),
        number("places", "Decimal places", 0, 0, 6, 1),
        spec("prefix", "Prefix", "text", ""),
        spec("suffix", "Suffix", "text", ""),
        spec("font", "Font", "text", "Arial"),
        number("size", "Text size (pixels)", 14, 0, 500, 0.5),
        spec("textColor", "Text color (#RRGGBB)", "text", "#404040"),
    };
    return made;
}

Settings settingsOf(const Applied& applied, int frame)
{
    static const behaviors::Definition defaults = definition();
    const auto text = [&](const char* name) {
        std::string fallback;
        for (const ParamSpec& each : defaults.params)
            if (each.name == name)
                fallback = each.text;
        return applied.valueAt(name, frame, fallback);
    };
    const auto value = [&](const char* name) {
        const std::string written = text(name);
        char* end = nullptr;
        double read = std::strtod(written.c_str(), &end);
        if (end == written.c_str() || !std::isfinite(read))
            for (const ParamSpec& each : defaults.params)
                if (each.name == name)
                    read = each.value;
        return read;
    };
    Settings s;
    s.kind = text("kind");
    s.series = parseSeries(text("values"));
    // Part way to other values: each on its way to the one in its place, a
    // new one from nothing.
    if (const double morph = std::clamp(value("morph") / 100.0, 0.0, 1.0); morph > 0.0)
        if (const auto to = parseSeries(text("values2")); !to.empty())
        {
            std::vector<std::vector<double>> between(morph >= 1.0 ? to.size() : std::max(s.series.size(), to.size()));
            for (size_t i = 0; i < between.size(); ++i)
            {
                static const std::vector<double> none;
                const std::vector<double>& a = i < s.series.size() ? s.series[i] : none;
                const std::vector<double>& b = i < to.size() ? to[i] : none;
                between[i].resize(morph >= 1.0 ? b.size() : std::max(a.size(), b.size()));
                for (size_t k = 0; k < between[i].size(); ++k)
                {
                    const double from = k < a.size() ? a[k] : 0.0;
                    const double until = k < b.size() ? b[k] : 0.0;
                    between[i][k] = morph >= 1.0 ? until
                        : !std::isfinite(from) && !std::isfinite(until)
                        ? from
                        : (std::isfinite(from) ? from : 0.0) * (1.0 - morph) + (std::isfinite(until) ? until : 0.0) * morph;
                }
            }
            s.series = std::move(between);
        }
    s.categories = parseNames(text("categories"));
    s.names = parseNames(text("names"));
    for (const std::string& each : split(text("colors"), ",; \n"))
        if (unsigned color = 0; colorOf(each, color))
            s.colors.push_back(color);
    colorOf(text("textColor"), s.textColor);
    s.max = value("max");
    s.reveal = value("reveal") / 100.0;
    s.stagger = value("stagger") / 100.0;
    s.gap = value("gap") / 100.0;
    s.corner = std::max(0.0, value("corner"));
    s.lineWidth = std::max(0.0, value("line"));
    const std::string dots = text("dots");
    s.dots = dots == "true" || dots == "1";
    s.labels = text("labels");
    s.style = text("style");
    s.places = static_cast<int>(std::clamp(value("places"), 0.0, 6.0));
    s.prefix = text("prefix");
    s.suffix = text("suffix");
    s.font = text("font");
    s.textSize = std::clamp(value("size"), 0.0, 2000.0);
    s.grid = static_cast<int>(std::clamp(std::round(value("grid")), 0.0, 20.0));
    return s;
}

const Applied* chartOf(const std::vector<Applied>& list)
{
    for (const Applied& applied : list)
        if (applied.enabled && applied.type == kOperator)
            return &applied;
    return nullptr;
}

std::vector<std::vector<double>> parseSeries(const std::string& text)
{
    std::vector<std::vector<double>> series;
    for (const std::string& part : split(text, ";\n"))
    {
        if (part.empty() || series.size() >= kMostSeries)
            continue;
        std::vector<double> values;
        size_t i = 0;
        while (i < part.size() && values.size() < kMostValues)
        {
            i = part.find_first_not_of(" \t\r", i);
            if (i == std::string::npos)
                break;
            const size_t end = std::min(part.find_first_of(", \t\r", i), part.size());
            double value = 0.0;
            values.push_back(end > i && numbers::parse(part.substr(i, end - i), value)
                    ? value : std::numeric_limits<double>::quiet_NaN());
            // One comma, with or without spaces about it, goes with it.
            i = part.find_first_not_of(" \t\r", end);
            if (i != std::string::npos && part[i] == ',')
                ++i;
            if (i == std::string::npos)
                break;
        }
        series.push_back(std::move(values));
    }
    return series;
}

std::vector<std::string> parseNames(const std::string& text)
{
    if (trimmed(text).empty())
        return {};
    return split(text, text.find('\n') != std::string::npos ? "\n" : ",;");
}

Drawing draw(const Settings& settings, double left, double top, double width, double height, const TextWidth& textWidth)
{
    return Drawer(settings, Box{left, top, left + width, top + height}, textWidth).run();
}

} // namespace fla::charts
