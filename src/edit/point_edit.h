#pragma once

#include "editable_path.h"

namespace fla::points
{

enum class Falloff
{
    Smooth,
    Linear,
    Sharp,
    Bell
};
enum class Direction
{
    Both,
    Previous,
    Next
};
enum class Brush
{
    Move,
    Smooth,
    Push,
    Inflate,
    Pinch
};

struct Options
{
    bool soft = false;
    double radius = 80.0;
    Falloff falloff = Falloff::Smooth;
    Direction direction = Direction::Both;
    bool corners = true;
    bool tangents = true;
    bool keepArea = false;
    bool mirror = false;
    bool horizontal = false;
    double axis = 0;
};

/// Each gesture works from immutable originals, including after a radius change.
struct Part
{
    Edge* edge = nullptr;
    size_t index = 0;
    EditablePath before;
    EditablePath after;
    std::vector<size_t> selected;
    std::vector<double> weights;
    std::vector<double> reflected;
};

double influence(double fraction, Falloff falloff);
void plan(std::vector<Part>& parts, const Options& options);
void move(Part& part, const Options& options, double dx, double dy);
void setMode(EditablePath& path, size_t index, Anchor::Mode mode);
void updateAuto(EditablePath& path);
void brush(Part& part, const Options& options, Brush kind, const Point& center, double dx, double dy, double strength);
void relax(EditablePath& path, const std::vector<size_t>& indices, double amount);
void simplify(EditablePath& path, std::vector<size_t> indices, double tolerance);
bool round(EditablePath& path, size_t index, double radius);
bool slide(EditablePath& path, size_t index, double fraction);
double area(const EditablePath& path);
bool equivalent(const EditablePath& a, const EditablePath& b);

} // namespace fla::points
