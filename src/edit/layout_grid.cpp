#include "layout_grid.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace fla::layout {

namespace {

std::vector<std::vector<size_t>> rowsOf(const std::vector<Box>& boxes)
{
    std::vector<size_t> order(boxes.size());
    std::iota(order.begin(), order.end(), size_t(0));
    const auto middle = [&boxes](size_t i) { return boxes[i].top + boxes[i].height / 2.0; };
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return middle(a) < middle(b); });
    std::vector<std::vector<size_t>> rows;
    for (size_t i : order)
    {
        const Box* first = rows.empty() ? nullptr : &boxes[rows.back().front()];
        // Beside it when the middle of either is within the other.
        if (!first || (middle(i) > first->top + first->height && middle(rows.back().front()) < boxes[i].top))
            rows.emplace_back();
        rows.back().push_back(i);
    }
    for (std::vector<size_t>& row : rows)
        std::stable_sort(row.begin(), row.end(), [&boxes](size_t a, size_t b) { return boxes[a].left < boxes[b].left; });
    return rows;
}

} // namespace

std::vector<size_t> readingOrder(const std::vector<Box>& boxes)
{
    std::vector<size_t> order;
    for (const std::vector<size_t>& row : rowsOf(boxes))
        order.insert(order.end(), row.begin(), row.end());
    return order;
}

int firstRowCount(const std::vector<Box>& boxes)
{
    const auto rows = rowsOf(boxes);
    return rows.empty() ? 0 : static_cast<int>(rows.front().size());
}

std::vector<Point> gridMoves(const std::vector<Box>& boxes, const Grid& grid, Point* size)
{
    std::vector<Point> moves(boxes.size());
    if (size)
        *size = Point();
    if (boxes.empty())
        return moves;
    const size_t columns = std::min(boxes.size(), static_cast<size_t>(std::max(1, grid.columns)));
    const size_t rows = (boxes.size() + columns - 1) / columns;
    const std::vector<size_t> order = readingOrder(boxes);
    std::vector<double> widths(columns, 0.0);
    std::vector<double> heights(rows, 0.0);
    double left = boxes.front().left;
    double top = boxes.front().top;
    for (size_t place = 0; place < order.size(); ++place)
    {
        const Box& box = boxes[order[place]];
        widths[place % columns] = std::max(widths[place % columns], box.width);
        heights[place / columns] = std::max(heights[place / columns], box.height);
        left = std::min(left, box.left);
        top = std::min(top, box.top);
    }
    if (grid.even)
    {
        std::fill(widths.begin(), widths.end(), *std::max_element(widths.begin(), widths.end()));
        std::fill(heights.begin(), heights.end(), *std::max_element(heights.begin(), heights.end()));
    }
    std::vector<double> xs(1, left);
    std::vector<double> ys(1, top);
    for (double width : widths)
        xs.push_back(xs.back() + width + grid.gapX);
    for (double height : heights)
        ys.push_back(ys.back() + height + grid.gapY);
    for (size_t place = 0; place < order.size(); ++place)
    {
        const size_t c = place % columns;
        const size_t r = place / columns;
        const Box& box = boxes[order[place]];
        moves[order[place]] = Point(xs[c] + (widths[c] - box.width) * grid.alignX - box.left,
            ys[r] + (heights[r] - box.height) * grid.alignY - box.top);
    }
    if (size)
        *size = Point(xs.back() - grid.gapX - left, ys.back() - grid.gapY - top);
    return moves;
}

std::vector<double> layoutGuides(double length, double before, double after, int parts, double gutter)
{
    std::vector<double> lines;
    const auto add = [&lines](double at) {
        // Hundredths of a pixel; no two in one place.
        at = std::round(at * 100.0) / 100.0;
        if (lines.empty() || std::abs(lines.back() - at) > 0.005)
            lines.push_back(at);
    };
    const double room = length - before - after;
    if (room <= 0.0)
        return lines;
    if (parts <= 1)
    {
        if (before > 0.0 || after > 0.0)
        {
            add(before);
            add(length - after);
        }
        return lines;
    }
    const double size = (room - gutter * (parts - 1)) / parts;
    if (size <= 0.0)
        return lines;
    for (int i = 0; i < parts; ++i)
    {
        add(before + i * (size + gutter));
        add(before + i * (size + gutter) + size);
    }
    return lines;
}

} // namespace fla::layout
