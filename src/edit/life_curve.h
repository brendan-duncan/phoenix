#pragma once

#include <string>
#include <vector>

namespace fla::behaviors {

/// How a particle's size, opacity or color runs over its life, as a
/// behavior's settings keep it: a curve as text ("0,1 0.5,0.2 1,0", pairs
/// of how far through its life and the value there, both 0 to 1) and a
/// gradient ("0:#FFDD65 1:#E23817"). Empty text is no curve or gradient.
/// Free of Qt.

struct CurvePoint
{
    double at = 0.0;
    double value = 0.0;
};

/// The points of \a text in order; none when it is not a curve.
std::vector<CurvePoint> curveOf(const std::string& text);
std::string curveText(const std::vector<CurvePoint>& points);
/// The curve at \a at: smooth through its points, never beyond the values
/// either side, and held before the first and after the last.
double curveAt(const std::vector<CurvePoint>& points, double at);

struct GradientStop
{
    double at = 0.0;
    int red = 0;
    int green = 0;
    int blue = 0;
};

std::vector<GradientStop> gradientOf(const std::string& text);
std::string gradientText(const std::vector<GradientStop>& stops);
/// The color at \a at, in a straight line from stop to stop.
GradientStop gradientAt(const std::vector<GradientStop>& stops, double at);
/// \a stop's color as "#RRGGBB".
std::string colorText(const GradientStop& stop);

} // namespace fla::behaviors
