#pragma once

#include <QFile>
#include <QPointF>
#include <QPointer>

class PhoenixView;
class QAction;
class QPixmap;
class QWidget;
class QMenu;

/// Optional stage-only output of capture-window. Durations are ticks at 25 fps,
/// independent of event-loop, rendering and encoding time.
class StageRecording
{
public:
    bool start(PhoenixView* view, const QPointF& center, const QString& directory, const QString& title);
    bool active() const { return _timeline.isOpen(); }
    bool records(const QWidget* widget) const;
    void caption(const QString& text);
    void pointer(QPointF at, bool down);
    void choice(QMenu* menu, QAction* action, QPointF at);
    void inset(QWidget* widget);
    void frame(int ticks, const QPixmap* popup = nullptr);
    QString error() const { return _error; }

private:
    QFile _timeline;
    QPointer<PhoenixView> _stage;
    QString _title;
    QString _caption;
    QString _error;
    QPoint _origin;
    QPointF _pointer;
    bool _visible = false;
    bool _down = false;
    int _index = 0;
};
