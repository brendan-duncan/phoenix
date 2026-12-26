#pragma once

#include "../data/point.h"

#include <cstddef>
#include <vector>

namespace fla {

/// Laying things out on a page: objects set in the rows and columns of a
/// grid, and the guides of a column layout. Free of Qt.
namespace layout {

struct Box
{
    double left = 0.0;
    double top = 0.0;
    double width = 0.0;
    double height = 0.0;
};

/// \a boxes as they are read: in rows from the top, each from the left. A box
/// is on a row when its middle is within the first one there, or that one's
/// within it.
std::vector<size_t> readingOrder(const std::vector<Box>& boxes);
/// How many are on the first of those rows.
int firstRowCount(const std::vector<Box>& boxes);

struct Grid
{
    int columns = 3;
    double gapX = 20.0;
    double gapY = 20.0;
    /// Where each stands in its cell: 0 at the left or top, 0.5 in the
    /// middle, 1 at the right or bottom.
    double alignX = 0.5;
    double alignY = 0.5;
    /// Every cell the size of the largest, rather than each column as wide
    /// and each row as tall as what is in it.
    bool even = false;
};

/// How far to move each of \a boxes to stand in the grid, in reading order,
/// its top left where theirs is. \a size takes the grid's own size.
std::vector<Point> gridMoves(const std::vector<Box>& boxes, const Grid& grid, Point* size = nullptr);

/// The guides of a layout across a length: a line at each margin and at both
/// sides of each of \a parts parts with \a gutter between them. Empty when
/// there is no room.
std::vector<double> layoutGuides(double length, double before, double after, int parts, double gutter);

} // namespace layout

} // namespace fla
