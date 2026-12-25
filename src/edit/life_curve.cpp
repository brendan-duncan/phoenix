#include "life_curve.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace fla::behaviors {

namespace {

std::string number(double value)
{
    char text[32];
    std::snprintf(text, sizeof(text), "%.4g", value);
    return text;
}

} // namespace

std::vector<CurvePoint> curveOf(const std::string& text)
{
    std::vector<CurvePoint> points;
    std::istringstream words(text);
    std::string word;
    while (words >> word)
    {
        CurvePoint point;
        if (std::sscanf(word.c_str(), "%lf,%lf", &point.at, &point.value) != 2 || !std::isfinite(point.at) ||
            !std::isfinite(point.value))
            continue;
        point.at = std::clamp(point.at, 0.0, 1.0);
        point.value = std::clamp(point.value, 0.0, 1.0);
        points.push_back(point);
    }
    std::stable_sort(points.begin(), points.end(), [](const CurvePoint& a, const CurvePoint& b) { return a.at < b.at; });
    return points;
}

std::string curveText(const std::vector<CurvePoint>& points)
{
    std::string text;
    for (const CurvePoint& point : points)
        text += (text.empty() ? "" : " ") + number(point.at) + "," + number(point.value);
    return text;
}

double curveAt(const std::vector<CurvePoint>& points, double at)
{
    if (points.empty())
        return 1.0;
    if (at <= points.front().at)
        return points.front().value;
    if (at >= points.back().at)
        return points.back().value;
    size_t i = 1;
    while (i + 1 < points.size() && points[i].at <= at)
        ++i;
    const CurvePoint& a = points[i - 1];
    const CurvePoint& b = points[i];
    const double span = b.at - a.at;
    if (span <= 0.0)
        return b.value;
    const auto slope = [&points](size_t from) {
        const double width = points[from + 1].at - points[from].at;
        return width > 0.0 ? (points[from + 1].value - points[from].value) / width : 0.0;
    };
    // A cubic through the points, its slope at each limited so that it
    // doesn't overshoot them: level at a peak or a dip.
    const auto tangent = [&](size_t point) {
        if (point == 0)
            return slope(0);
        if (point + 1 == points.size())
            return slope(point - 1);
        const double before = slope(point - 1);
        const double after = slope(point);
        return before * after <= 0.0 ? 0.0 : 2.0 * before * after / (before + after);
    };
    const double t = (at - a.at) / span;
    const double t2 = t * t;
    const double t3 = t2 * t;
    const double value = (2 * t3 - 3 * t2 + 1) * a.value + (t3 - 2 * t2 + t) * span * tangent(i - 1) +
        (3 * t2 - 2 * t3) * b.value + (t3 - t2) * span * tangent(i);
    return std::clamp(value, std::min(a.value, b.value), std::max(a.value, b.value));
}

std::vector<GradientStop> gradientOf(const std::string& text)
{
    std::vector<GradientStop> stops;
    std::istringstream words(text);
    std::string word;
    while (words >> word)
    {
        GradientStop stop;
        unsigned int rgb = 0;
        if (std::sscanf(word.c_str(), "%lf:#%6x", &stop.at, &rgb) != 2 || !std::isfinite(stop.at))
            continue;
        stop.at = std::clamp(stop.at, 0.0, 1.0);
        stop.red = static_cast<int>((rgb >> 16) & 0xFF);
        stop.green = static_cast<int>((rgb >> 8) & 0xFF);
        stop.blue = static_cast<int>(rgb & 0xFF);
        stops.push_back(stop);
    }
    std::stable_sort(stops.begin(), stops.end(), [](const GradientStop& a, const GradientStop& b) { return a.at < b.at; });
    return stops;
}

std::string gradientText(const std::vector<GradientStop>& stops)
{
    std::string text;
    for (const GradientStop& stop : stops)
        text += (text.empty() ? "" : " ") + number(stop.at) + ":" + colorText(stop);
    return text;
}

GradientStop gradientAt(const std::vector<GradientStop>& stops, double at)
{
    if (stops.empty())
        return GradientStop();
    if (at <= stops.front().at)
        return stops.front();
    for (size_t i = 1; i < stops.size(); ++i)
    {
        const GradientStop& a = stops[i - 1];
        const GradientStop& b = stops[i];
        if (at >= b.at)
            continue;
        const double t = (at - a.at) / (b.at - a.at);
        const auto mix = [t](int from, int to) { return static_cast<int>(std::lround(from + (to - from) * t)); };
        return {at, mix(a.red, b.red), mix(a.green, b.green), mix(a.blue, b.blue)};
    }
    return stops.back();
}

std::string colorText(const GradientStop& stop)
{
    char text[8];
    std::snprintf(text, sizeof(text), "#%02X%02X%02X", stop.red & 0xFF, stop.green & 0xFF, stop.blue & 0xFF);
    return text;
}

} // namespace fla::behaviors
