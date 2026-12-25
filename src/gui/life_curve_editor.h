#pragma once

#include "../edit/life_curve.h"

#include <QWidget>

/// A small editor of a curve over a particle's life, birth at the left and
/// death at the right: click to add a point, drag one to move it, and
/// right-click it or drag it well off to take it away.
class LifeCurveEditor : public QWidget
{
    Q_OBJECT

public:
    explicit LifeCurveEditor(QWidget* parent = nullptr);

    void setPoints(const std::vector<fla::behaviors::CurvePoint>& points);
    const std::vector<fla::behaviors::CurvePoint>& points() const { return _points; }

    QSize sizeHint() const override { return QSize(200, 66); }

signals:
    void changed();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    QRectF box() const;
    QPointF placeOf(const fla::behaviors::CurvePoint& point) const;
    fla::behaviors::CurvePoint pointFrom(const QPointF& place) const;
    int pointAt(const QPointF& place) const;
    void removePoint(int index);

    std::vector<fla::behaviors::CurvePoint> _points;
    int _dragged = -1;
    bool _removing = false;
};
