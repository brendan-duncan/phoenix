#include "paint3d_icons.h"

#include "theme.h"
#include "tool_icons.h"

#include <QApplication>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPolygonF>
#include <QProxyStyle>

#include <cmath>

namespace paint3dicons {
namespace {

/// All are drawn on a square of this many units.
constexpr double kGrid = 24.0;

void line(QPainter& p, double x1, double y1, double x2, double y2)
{
    p.drawLine(QPointF(x1, y1), QPointF(x2, y2));
}

/// A filled arrowhead with its tip at (x, y), pointing along (dx, dy).
void head(QPainter& p, double x, double y, double dx, double dy, double size = 4.0)
{
    const double length = std::hypot(dx, dy);
    dx /= length;
    dy /= length;
    const QPointF tip(x, y);
    const QPointF back(x - dx * size, y - dy * size);
    const QPointF side(-dy * size * 0.75, dx * size * 0.75);
    p.save();
    p.setBrush(p.pen().color());
    p.setPen(Qt::NoPen);
    p.drawPolygon(QPolygonF({tip, back + side, back - side}));
    p.restore();
}

/// A box in space around (x, y), \a r from its middle to its corners.
void cube(QPainter& p, double x, double y, double r)
{
    const double w = r * 0.87;
    const double h = r * 0.5;
    p.drawPolygon(QPolygonF({{x, y - r}, {x + w, y - h}, {x + w, y + h}, {x, y + r}, {x - w, y + h}, {x - w, y - h}}));
    p.drawPolyline(QPolygonF({{x - w, y - h}, {x, y}, {x + w, y - h}}));
    line(p, x, y, x, y + r);
}

/// A keyframe's diamond.
void diamond(QPainter& p, double x, double y, double r)
{
    p.save();
    p.setBrush(p.pen().color());
    p.setPen(Qt::NoPen);
    p.drawPolygon(QPolygonF({{x, y - r}, {x + r, y}, {x, y + r}, {x - r, y}}));
    p.restore();
}

/// An arrow that curves back, to the left.
void backArrow(QPainter& p)
{
    p.setPen(QPen(p.pen().color(), 2.0, Qt::SolidLine, Qt::RoundCap));
    QPainterPath path(QPointF(7.5, 8.5));
    path.lineTo(14.0, 8.5);
    path.cubicTo(21.5, 8.5, 21.5, 18.5, 14.0, 18.5);
    path.lineTo(8.5, 18.5);
    p.drawPath(path);
    head(p, 3.0, 8.5, -1.0, 0.0, 5.5);
}

void camera(QPainter& p, double y)
{
    p.drawRoundedRect(QRectF(2.5, y, 12.0, 9.0), 1.5, 1.5);
    p.drawPolygon(QPolygonF({{14.5, y + 4.5}, {20.5, y + 1.0}, {20.5, y + 8.0}}));
}

void draw(QPainter& p, Icon which)
{
    switch (which)
    {
    case Icon::Paint:
    {
        // A brush at the end of its stroke.
        QPainterPath handle(QPointF(20.8, 2.2));
        handle.cubicTo(22.5, 3.8, 21.0, 5.5, 14.2, 12.6);
        handle.lineTo(11.4, 9.8);
        handle.cubicTo(18.0, 3.0, 19.2, 0.8, 20.8, 2.2);
        p.drawPath(handle);
        p.setBrush(p.pen().color());
        QPainterPath hair(QPointF(9.8, 11.4));
        hair.cubicTo(6.0, 11.0, 6.8, 16.0, 2.8, 17.2);
        hair.cubicTo(6.5, 19.8, 12.6, 18.8, 12.6, 14.2);
        hair.closeSubpath();
        p.drawPath(hair);
        line(p, 13.0, 21.2, 21.0, 21.2);
        break;
    }
    case Icon::Strokes:
    {
        // A painted stroke with the pointer on it.
        p.setPen(QPen(p.pen().color(), 3.0, Qt::SolidLine, Qt::RoundCap));
        QPainterPath path(QPointF(3.5, 11.0));
        path.cubicTo(7.0, 1.5, 12.0, 11.5, 19.5, 4.0);
        p.drawPath(path);
        p.setBrush(p.pen().color());
        p.setPen(Qt::NoPen);
        p.drawPolygon(QPolygonF({{10.5, 10.0}, {10.5, 21.0}, {13.3, 18.5}, {15.0, 22.5}, {17.0, 21.6}, {15.3, 17.8}, {19.0, 17.4}}));
        break;
    }
    case Icon::Place:
        cube(p, 9.5, 9.5, 7.5);
        p.setBrush(p.pen().color());
        p.setPen(Qt::NoPen);
        p.drawPolygon(QPolygonF({{13.5, 11.5}, {13.5, 21.5}, {16.0, 19.3}, {17.6, 23.0}, {19.5, 22.2}, {17.9, 18.6}, {21.3, 18.3}}));
        break;
    case Icon::Stamp:
        p.drawEllipse(QPointF(12.0, 5.5), 3.0, 3.0);
        line(p, 10.8, 8.4, 10.0, 13.5);
        line(p, 13.2, 8.4, 14.0, 13.5);
        p.drawRoundedRect(QRectF(4.5, 13.5, 15.0, 4.0), 1.0, 1.0);
        line(p, 4.5, 20.8, 19.5, 20.8);
        break;
    case Icon::Undo:
        backArrow(p);
        break;
    case Icon::Redo:
        p.translate(kGrid, 0.0);
        p.scale(-1.0, 1.0);
        backArrow(p);
        break;
    case Icon::Add:
        cube(p, 9.5, 13.0, 7.5);
        p.setPen(QPen(p.pen().color(), 2.0));
        line(p, 19.0, 2.0, 19.0, 9.0);
        line(p, 15.5, 5.5, 22.5, 5.5);
        break;
    case Icon::Duplicate:
        p.drawRoundedRect(QRectF(8.5, 8.5, 12.0, 12.0), 1.5, 1.5);
        p.drawPolyline(QPolygonF({{5.8, 15.5}, {3.5, 15.5}, {3.5, 3.5}, {15.5, 3.5}, {15.5, 5.8}}));
        break;
    case Icon::Delete:
        line(p, 4.0, 6.5, 20.0, 6.5);
        p.drawPolyline(QPolygonF({{9.0, 6.0}, {9.0, 3.5}, {15.0, 3.5}, {15.0, 6.0}}));
        p.drawPolyline(QPolygonF({{6.0, 7.0}, {7.0, 20.5}, {17.0, 20.5}, {18.0, 7.0}}));
        line(p, 10.2, 10.0, 10.5, 17.5);
        line(p, 13.8, 10.0, 13.5, 17.5);
        break;
    case Icon::Arrange:
        // Boxes on one ground.
        p.drawRect(QRectF(3.5, 11.0, 7.0, 7.0));
        p.drawRect(QRectF(13.5, 4.5, 7.0, 13.5));
        p.setPen(QPen(p.pen().color(), 2.0));
        line(p, 2.0, 21.0, 22.0, 21.0);
        break;
    case Icon::Drawing:
        // Sheets that follow each other.
        p.drawPolyline(QPolygonF({{6.0, 16.0}, {3.0, 16.0}, {3.0, 3.5}, {15.0, 3.5}, {15.0, 6.0}}));
        p.drawRect(QRectF(7.5, 7.5, 13.5, 13.0));
        {
            QPainterPath path(QPointF(10.0, 16.5));
            path.cubicTo(12.0, 9.0, 15.0, 20.0, 18.5, 11.5);
            p.drawPath(path);
        }
        break;
    case Icon::Show:
    {
        QPainterPath path(QPointF(2.0, 12.0));
        path.quadTo(12.0, 1.5, 22.0, 12.0);
        path.quadTo(12.0, 22.5, 2.0, 12.0);
        p.drawPath(path);
        p.setBrush(p.pen().color());
        p.drawEllipse(QPointF(12.0, 12.0), 2.6, 2.6);
        break;
    }
    case Icon::FromCamera:
        camera(p, 7.5);
        break;
    case Icon::SetCamera:
        camera(p, 3.5);
        diamond(p, 12.0, 18.5, 4.0);
        break;
    case Icon::KeyModel:
        cube(p, 9.0, 9.5, 7.5);
        diamond(p, 18.0, 18.0, 4.5);
        break;
    case Icon::Fill:
        // A shape full of strokes.
        p.drawRoundedRect(QRectF(3.0, 3.0, 18.0, 18.0), 2.0, 2.0);
        p.setPen(QPen(p.pen().color(), 2.0, Qt::SolidLine, Qt::RoundCap));
        line(p, 6.5, 11.0, 11.0, 6.5);
        line(p, 6.8, 17.2, 17.2, 6.8);
        line(p, 13.0, 17.5, 17.5, 13.0);
        break;
    case Icon::Options:
        for (const auto& [y, x] : {std::pair{6.0, 15.5}, std::pair{12.0, 8.5}, std::pair{18.0, 13.5}})
        {
            line(p, 3.0, y, x - 2.5, y);
            line(p, x + 2.5, y, 21.0, y);
            p.drawEllipse(QPointF(x, y), 2.3, 2.3);
        }
        break;
    case Icon::Move:
        line(p, 12.0, 5.0, 12.0, 19.0);
        line(p, 5.0, 12.0, 19.0, 12.0);
        head(p, 12.0, 1.5, 0.0, -1.0, 4.5);
        head(p, 12.0, 22.5, 0.0, 1.0, 4.5);
        head(p, 1.5, 12.0, -1.0, 0.0, 4.5);
        head(p, 22.5, 12.0, 1.0, 0.0, 4.5);
        break;
    case Icon::Turn:
        p.setPen(QPen(p.pen().color(), 1.9));
        p.drawArc(QRectF(4.0, 4.0, 16.0, 16.0), 60 * 16, 290 * 16);
        head(p, 17.8, 7.0, 1.0, 0.75, 6.0);
        break;
    case Icon::Resize:
        p.drawRect(QRectF(3.5, 13.0, 7.5, 7.5));
        p.drawPolyline(QPolygonF({{3.5, 9.5}, {3.5, 3.5}, {20.5, 3.5}, {20.5, 20.5}, {14.5, 20.5}}));
        line(p, 11.5, 12.5, 15.5, 8.5);
        head(p, 18.0, 6.0, 1.0, -1.0, 4.5);
        break;
    case Icon::OwnAxes:
        // Axes that lean with their box.
        p.translate(12.0, 12.0);
        p.rotate(20.0);
        p.translate(-12.0, -12.0);
        p.drawRect(QRectF(6.5, 11.0, 7.0, 7.0));
        line(p, 6.5, 11.0, 6.5, 4.5);
        line(p, 13.5, 18.0, 19.0, 18.0);
        head(p, 6.5, 1.5, 0.0, -1.0);
        head(p, 22.0, 18.0, 1.0, 0.0);
        break;
    case Icon::Snap:
    {
        // A magnet.
        QPainterPath path(QPointF(4.0, 3.5));
        path.lineTo(4.0, 12.5);
        path.cubicTo(4.0, 23.5, 20.0, 23.5, 20.0, 12.5);
        path.lineTo(20.0, 3.5);
        path.lineTo(15.0, 3.5);
        path.lineTo(15.0, 12.5);
        path.cubicTo(15.0, 16.8, 9.0, 16.8, 9.0, 12.5);
        path.lineTo(9.0, 3.5);
        path.closeSubpath();
        p.drawPath(path);
        line(p, 4.0, 8.0, 9.0, 8.0);
        line(p, 15.0, 8.0, 20.0, 8.0);
        break;
    }
    case Icon::OnSurfaces:
    {
        // A box standing on a hill.
        p.drawRect(QRectF(8.0, 4.5, 8.0, 8.0));
        QPainterPath path(QPointF(2.0, 20.0));
        path.cubicTo(7.0, 10.5, 17.0, 10.5, 22.0, 20.0);
        p.setPen(QPen(p.pen().color(), 2.0));
        p.drawPath(path);
        break;
    }
    case Icon::ToEdges:
        // Two boxes, corner to corner.
        p.drawRect(QRectF(3.0, 12.0, 9.0, 9.0));
        p.drawRect(QRectF(12.0, 3.0, 9.0, 9.0));
        p.setBrush(p.pen().color());
        p.drawRect(QRectF(10.2, 10.2, 3.6, 3.6));
        break;
    case Icon::SharePaint:
        // Links of a chain.
        p.setPen(QPen(p.pen().color(), 1.9));
        p.translate(12.0, 12.0);
        p.rotate(-45.0);
        p.drawRoundedRect(QRectF(-10.5, -3.5, 12.0, 7.0), 3.5, 3.5);
        p.drawRoundedRect(QRectF(-1.5, -3.5, 12.0, 7.0), 3.5, 3.5);
        break;
    default:
        break;
    }
}

/// What a button that is on writes its name in. Windows 11's fills it with
/// the accent color, and writes on that in black or white.
QColor inkWhenOn()
{
    const QStyle* style = QApplication::style();
    while (const auto* proxy = qobject_cast<const QProxyStyle*>(style))
        style = proxy->baseStyle();
    if (style && style->name().compare("windows11", Qt::CaseInsensitive) == 0)
        return theme::isDark() ? QColor(Qt::black) : QColor(Qt::white);
    return theme::color("icon");
}

/// With pictures for a button that is on, and for one that can't be used:
/// what the style makes of that by itself is hard to tell from one that can.
QIcon withStates(QIcon of)
{
    const QColor ink = inkWhenOn();
    for (const QSize& size : of.availableSizes())
    {
        const QPixmap plain = of.pixmap(size, 1.0);
        QPixmap faint(size);
        faint.fill(Qt::transparent);
        QPainter p(&faint);
        p.setOpacity(0.35);
        p.drawPixmap(0, 0, plain);
        p.end();
        of.addPixmap(faint, QIcon::Disabled, QIcon::Off);
        of.addPixmap(faint, QIcon::Disabled, QIcon::On);
        QPixmap on = plain;
        p.begin(&on);
        p.setCompositionMode(QPainter::CompositionMode_SourceIn);
        p.fillRect(on.rect(), ink);
        p.end();
        for (const QIcon::Mode mode : {QIcon::Normal, QIcon::Active, QIcon::Selected})
            of.addPixmap(on, mode, QIcon::On);
    }
    return of;
}

} // namespace

QIcon icon(Icon which)
{
    switch (which)
    {
    case Icon::None: return {};
    case Icon::Erase: return withStates(ToolIcons::icon(ToolIcons::Tool::Eraser));
    case Icon::Recolor: return withStates(ToolIcons::icon(ToolIcons::Tool::PaintBucket));
    default: break;
    }
    QIcon made;
    for (const int size : {16, 18, 20, 24, 32, 40, 48})
    {
        QPixmap picture(size, size);
        picture.fill(Qt::transparent);
        QPainter p(&picture);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(size / kGrid, size / kGrid);
        p.setPen(QPen(theme::color("icon"), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        draw(p, which);
        p.end();
        made.addPixmap(picture);
    }
    return withStates(made);
}

} // namespace paint3dicons
