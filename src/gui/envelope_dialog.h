#pragma once

#include "audio_engine.h"

#include "../edit/frame_sound.h"

#include <QDialog>
#include <QWidget>

#include <memory>
#include <vector>

class QScrollBar;

/// The waveform of a sound in two lanes, left channel over right, each with
/// its volume envelope as a line through square handles, and the in and out
/// points as bars on the ruler between them. Click a lane to add a point,
/// drag a handle to move it, drag it out of its lane to take it away; drag
/// a bar to trim the sound.
class EnvelopeEditor : public QWidget
{
    Q_OBJECT

public:
    EnvelopeEditor(std::shared_ptr<const PcmBuffer> sound, double frameRate, int firstFrame, int animationEnd,
        int streamEnd, QWidget* parent);

    std::vector<fla::frame_sound::EnvelopePoint> points;
    size_t in = 0;
    /// 0 for the sound's end.
    size_t out = 0;

    void zoom(double factor);
    void fitAnimation();
    void fitSound();
    void setLinked(bool linked) { _linked = linked; }
    void copyChannel(int from);
    void setShowFrames(bool frames);
    size_t length() const;

signals:
    void changed();
    void positionChanged(const QString& text);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    QSize sizeHint() const override { return QSize(640, 300); }

private:
    QRectF lane(int channel) const;
    QRectF ruler() const;
    double xOf(size_t sample) const;
    size_t sampleAt(double x) const;
    double samplesPerPixel() const;
    void setRange(double start, double span);
    size_t animationEnd() const;
    size_t playbackEnd() const;
    double plotHeight() const;

    std::shared_ptr<const PcmBuffer> _sound;
    double _frameRate;
    int _firstFrame;
    int _animationEnd;
    int _streamEnd;
    QScrollBar* _scroll;
    double _start = 0;
    double _span = 1;
    bool _showFrames = true;
    bool _linked = true;
    /// What is being dragged: a point (index, channel), or a trim bar.
    int _point = -1;
    int _channel = 0;
    int _bar = 0;
    QPointF _press;
    fla::frame_sound::EnvelopePoint _original;
    bool _adding = false;
};

/// Edit Envelope: the editor with zoom, seconds or frames, and play.
class EnvelopeDialog : public QDialog
{
    Q_OBJECT

public:
    EnvelopeDialog(std::shared_ptr<const PcmBuffer> sound, double frameRate,
        const std::vector<fla::frame_sound::EnvelopePoint>& points, size_t in, size_t out, int firstFrame,
        int animationEnd, int streamEnd, QWidget* parent = nullptr);
    ~EnvelopeDialog() override;

    EnvelopeEditor* editor() const { return _editor; }

private:
    EnvelopeEditor* _editor;
    std::shared_ptr<const PcmBuffer> _sound;
    int _voice = -1;
};
