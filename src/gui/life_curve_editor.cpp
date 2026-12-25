#include "life_curve_editor.h"

#include "theme.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

using fla::behaviors::CurvePoint;

LifeCurveEditor::LifeCurveEditor(QWidget* parent)
    : QWidget(parent)
{
    setMinimumHeight(66);
    setToolTip("Birth is at the left, death at the right. Click to add a point, drag to move it, "
               "right-click it to remove it");
}

void LifeCurveEditor::setPoints(const std::vector<CurvePoint>& points)
{
    _points = points;
    update();
}

QRectF LifeCurveEditor::box() const
{
    return QRectF(rect()).adjusted(6.5, 6.5, -6.5, -6.5);
}

QPointF LifeCurveEditor::placeOf(const CurvePoint& point) const
{
    const QRectF area = box();
    return QPointF(area.left() + point.at * area.width(), area.bottom() - point.value * area.height());
}

CurvePoint LifeCurveEditor::pointFrom(const QPointF& place) const
{
    const QRectF area = box();
    CurvePoint point;
    point.at = std::clamp((place.x() - area.left()) / std::max(1.0, area.width()), 0.0, 1.0);
    point.value = std::clamp((area.bottom() - place.y()) / std::max(1.0, area.height()), 0.0, 1.0);
    return point;
}

int LifeCurveEditor::pointAt(const QPointF& place) const
{
    int found = -1;
    double best = 9.0;
    for (size_t i = 0; i < _points.size(); ++i)
    {
        const QPointF off = placeOf(_points[i]) - place;
        const double distance = std::hypot(off.x(), off.y());
        if (distance <= best)
        {
            best = distance;
            found = static_cast<int>(i);
        }
    }
    return found;
}

void LifeCurveEditor::removePoint(int index)
{
    // A curve keeps one point at least; Off in its menu takes it away.
    if (index < 0 || index >= static_cast<int>(_points.size()) || _points.size() < 2)
        return;
    _points.erase(_points.begin() + index);
    update();
    emit changed();
}

void LifeCurveEditor::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    const QRectF area = box();
    painter.fillRect(area, palette().color(QPalette::Base));
    painter.setPen(theme::withAlpha(palette().color(QPalette::Text), 40));
    for (int i = 1; i < 4; ++i)
        painter.drawLine(QPointF(area.left() + area.width() * i / 4.0, area.top()),
            QPointF(area.left() + area.width() * i / 4.0, area.bottom()));
    painter.drawLine(QPointF(area.left(), area.center().y()), QPointF(area.right(), area.center().y()));
    painter.setPen(theme::color("swatchBorder"));
    painter.drawRect(area);

    painter.setRenderHint(QPainter::Antialiasing, true);
    const QColor accent = palette().color(QPalette::Highlight);
    QPainterPath line;
    const int steps = std::max(2, static_cast<int>(area.width() / 2.0));
    for (int i = 0; i <= steps; ++i)
    {
        const double at = static_cast<double>(i) / steps;
        const QPointF place = placeOf({at, fla::behaviors::curveAt(_points, at)});
        if (i == 0)
            line.moveTo(place);
        else
            line.lineTo(place);
    }
    painter.setPen(QPen(accent, 2.0));
    painter.drawPath(line);
    for (size_t i = 0; i < _points.size(); ++i)
    {
        painter.setPen(QPen(accent, 1.5));
        painter.setBrush(static_cast<int>(i) == _dragged ? accent : palette().color(QPalette::Base));
        painter.drawEllipse(placeOf(_points[i]), 4.0, 4.0);
    }
}

void LifeCurveEditor::mousePressEvent(QMouseEvent* event)
{
    const int hit = pointAt(event->position());
    if (event->button() == Qt::RightButton)
        return removePoint(hit);
    if (event->button() != Qt::LeftButton)
        return;
    _dragged = hit;
    if (hit < 0 && _points.size() < 20)
    {
        const CurvePoint point = pointFrom(event->position());
        const auto at = std::find_if(_points.begin(), _points.end(), [&](const CurvePoint& each) { return each.at > point.at; });
        _dragged = static_cast<int>(_points.insert(at, point) - _points.begin());
        emit changed();
    }
    update();
}

void LifeCurveEditor::mouseMoveEvent(QMouseEvent* event)
{
    if (_dragged < 0 || _dragged >= static_cast<int>(_points.size()))
        return;
    _removing = _points.size() > 1 && !QRectF(rect()).adjusted(-30, -30, 30, 30).contains(event->position());
    CurvePoint point = pointFrom(event->position());
    // Kept between the points either side of it.
    const size_t index = static_cast<size_t>(_dragged);
    if (index > 0)
        point.at = std::max(point.at, _points[index - 1].at);
    if (index + 1 < _points.size())
        point.at = std::min(point.at, _points[index + 1].at);
    _points[index] = point;
    update();
    emit changed();
}

void LifeCurveEditor::mouseReleaseEvent(QMouseEvent*)
{
    const int dragged = _dragged;
    _dragged = -1;
    if (_removing)
        removePoint(dragged);
    _removing = false;
    update();
}
