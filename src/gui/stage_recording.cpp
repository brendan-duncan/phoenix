#include "stage_recording.h"

#include "phoenix_view.h"

#include <QDir>
#include <QDockWidget>
#include <QFileInfo>
#include <QMenu>
#include <QPainter>

namespace {
constexpr int width = 800;
constexpr int height = 370;
constexpr int header = 80;
}

bool StageRecording::start(PhoenixView* view, const QPointF& center, const QString& directory, const QString& title)
{
    if (active() || !view || directory.isEmpty() || !QDir().mkpath(directory))
        return false;
    _stage = view;
    _origin = view->mapToWidget(center).toPoint() - QPoint(width / 2, height / 2);
    _title = title;
    _timeline.setFileName(QDir(directory).filePath("frames.ffconcat"));
    return _timeline.open(QIODevice::WriteOnly | QIODevice::Truncate);
}

bool StageRecording::records(const QWidget* widget) const
{
    return active() && widget == _stage.data();
}

void StageRecording::caption(const QString& text)
{
    _caption = text;
    if (!_down)
        _visible = false;
    frame(30);
}

void StageRecording::pointer(QPointF at, bool down)
{
    if (!active())
        return;
    _pointer = at - _origin;
    _visible = true;
    const bool changed = down != _down;
    _down = down;
    frame(changed ? 9 : down ? 1 : 6);
}

void StageRecording::choice(QMenu* menu, QAction* action, QPointF at)
{
    if (!active())
        return;
    if (!at.isNull())
        pointer(at, true);
    else
        _visible = false;
    menu->setFont(QFont("Segoe UI", 10));
    menu->ensurePolished();
    menu->adjustSize();
    menu->setActiveAction(action);
    const QRect row = menu->actionGeometry(action);
    // Keep the chosen action and its immediate neighbors legible.
    const QPixmap crop = menu->grab(row.adjusted(0, -48, 0, 48).intersected(menu->rect()));
    frame(34, &crop);
    _visible = _down = false;
}

void StageRecording::inset(QWidget* widget)
{
    if (!active())
        return;
    _visible = false;
    // Docks can be as tall as the editor. Show the controls at the top
    // at their native size instead of shrinking the text to fit the stage.
    const QPixmap image = qobject_cast<QDockWidget*>(widget)
        ? widget->grab(QRect(0, 0, widget->width(), qMin(widget->height(), height - 16)))
        : widget->grab();
    const QPixmap fitted = image.height() > height - 16 || image.width() > width - 16
        ? image.scaled(width - 16, height - 16, Qt::KeepAspectRatio, Qt::SmoothTransformation) : image;
    frame(48, &fitted);
}

void StageRecording::frame(int ticks, const QPixmap* popup)
{
    if (!active() || !_error.isEmpty())
        return;
    const QRect crop(_origin, QSize(width, height));
    if (ticks < 1 || ticks > 1500 || !_stage || !_stage->rect().contains(crop))
    {
        _error = "invalid frame duration or stage crop outside the view";
        return;
    }
    QImage image(width, height + header, QImage::Format_RGB32);
    QPainter painter(&image);
    painter.fillRect(image.rect(), QColor("#182038"));
    painter.drawPixmap(0, header, _stage->grab(crop));
    QFont font("Segoe UI");
    font.setPixelSize(15);
    font.setBold(true);
    font.setLetterSpacing(QFont::AbsoluteSpacing, 1.3);
    painter.setFont(font);
    painter.setPen(QColor("#ffb582"));
    painter.drawText(24, 27, _title.toUpper());
    font.setLetterSpacing(QFont::AbsoluteSpacing, 0);
    font.setPixelSize(22);
    font.setBold(false);
    painter.setPen(Qt::white);
    for (; font.pixelSize() >= 18; font.setPixelSize(font.pixelSize() - 1))
    {
        painter.setFont(font);
        if (painter.fontMetrics().horizontalAdvance(_caption) <= width - 48)
            break;
    }
    if (font.pixelSize() < 18)
        _error = "caption too long";
    painter.drawText(23, 60, _caption);
    painter.translate(0, header);
    painter.setClipRect(0, 0, width, height);
    if (popup)
    {
        const int x = _pointer.x() > width / 2 ? _pointer.x() - popup->width() - 14 : _pointer.x() + 20;
        if (_visible)
            painter.drawPixmap(x, qBound(0, int(_pointer.y()) - popup->height() / 2, height - popup->height()), *popup);
        else
            painter.drawPixmap((width - popup->width()) / 2, (height - popup->height()) / 2, *popup);
    }
    if (_visible)
    {
        painter.setRenderHint(QPainter::Antialiasing);
        painter.translate(_pointer);
        if (_down)
        {
            painter.setPen(QPen(QColor("#ff641b"), 2.5));
            painter.setBrush(QColor(255, 138, 55, 55));
            painter.drawEllipse(QPointF(), 16, 16);
        }
        painter.setPen(QPen(QColor("#101729"), 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(Qt::white);
        painter.drawPolygon(QPolygonF{{0, 0}, {2, 20}, {7, 15}, {12, 24}, {16, 22}, {11, 13}, {18, 12}});
    }
    painter.end();

    // One image per distinct pose, even for long reading pauses.
    const QString name = QString::number(++_index) + ".bmp";
    const QByteArray entry = QString("file %1\nduration %2\n").arg(name).arg(ticks / 25.0, 0, 'f', 2).toUtf8();
    if (!image.save(QFileInfo(_timeline).dir().filePath(name)) || _timeline.write(entry) != entry.size())
        _error = "could not write recording";
}
