#pragma once

#include "audio_engine.h"

#include "../edit/sound_timing.h"

#include <QDialog>
#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>

#include <functional>
#include <map>
#include <memory>
#include <set>
#include <utility>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QScrollBar;
class QSlider;
class QSpinBox;
class QVBoxLayout;

/// A scene's sound along its frames, with what is made of it: markers to
/// add and take away with a double-click, the beats of a grid, or a curve.
/// A click puts the playhead there; the wheel zooms about the pointer.
class SoundView : public QWidget
{
    Q_OBJECT

public:
    explicit SoundView(QWidget* parent = nullptr);

    void setSound(std::shared_ptr<const PcmBuffer> sound, double fps, int frames);
    void setMarks(const std::vector<int>& marks);
    void setGrid(const std::vector<int>& beats, const std::vector<int>& bars);
    /// \a curve, 0 to 1 a frame, from frame \a first.
    void setCurve(const std::vector<double>& curve, int first);
    void setPlayhead(double frame, bool follow = false);
    double playhead() const { return _playhead; }
    /// Whether a double-click adds or takes away a marker.
    void setMarkable(bool on) { _markable = on; }
    /// Shows frames \a first to \a last.
    void showFrames(double first, double last);
    void zoom(double factor, double aboutX = -1.0);

signals:
    void playheadMoved(double frame);
    void markToggled(int frame);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    QSize sizeHint() const override { return QSize(680, 190); }

private:
    double xOf(double frame) const;
    double frameAt(double x) const;
    double plotHeight() const;
    /// The marker within reach of \a x, or -1.
    int markNear(double x) const;

    std::shared_ptr<const PcmBuffer> _sound;
    /// The loudest sample of each run of kBlock, for drawing.
    std::vector<float> _peaks;
    double _fps = 24.0;
    int _frames = 1;
    std::vector<int> _marks;
    std::vector<int> _beats;
    std::vector<int> _bars;
    std::vector<double> _curve;
    int _curveFirst = 0;
    double _playhead = 0.0;
    double _start = 0.0;
    double _span = 1.0;
    bool _markable = false;
    QScrollBar* _scroll;
};

/// What the sound timing dialogs listen to: the whole scene's sound, or one
/// layer's.
struct SoundSource
{
    QString name;
    std::function<std::shared_ptr<const PcmBuffer>()> mix;
};

/// What the two dialogs share: which sound, which of its frequencies, the
/// view of it and playing it.
class SoundTimingDialog : public QDialog
{
    Q_OBJECT

public:
    ~SoundTimingDialog() override;

protected:
    SoundTimingDialog(std::vector<SoundSource> sources, double fps, int frames, int playhead, QWidget* parent);

    /// The sound chosen was changed; its analysis is in sound().
    virtual void soundChanged() = 0;
    /// The frequencies listened to, or a setting, were.
    virtual void settingsChanged() = 0;
    /// Frames to click on while playing.
    virtual std::vector<int> clicks() const { return {}; }

    /// Loads the first sound; for the end of a constructor.
    void begin();
    const fla::audio::Analysis& sound() const;
    const std::shared_ptr<const PcmBuffer>& pcm() const;
    int firstBand() const;
    int lastBand() const;
    bool playing() const { return _voice >= 0; }
    void stop();

    QFormLayout* _form;
    QVBoxLayout* _layout;
    SoundView* _view;
    double _fps;
    int _frames;

private:
    void togglePlay();

    struct Heard
    {
        std::shared_ptr<const PcmBuffer> pcm;
        fla::audio::Analysis analysis;
    };
    std::vector<SoundSource> _sources;
    std::map<int, Heard> _heard;
    QComboBox* _source;
    QComboBox* _range;
    QPushButton* _play;
    int _voice = -1;
    double _playedFrom = 0.0;
    QElapsedTimer _clock;
    QTimer _tick;
};

/// Sound Markers: frame labels where a scene's sound has something to
/// animate to (its hits, its beats, its bars, its spoken lines).
class SoundMarkersDialog : public SoundTimingDialog
{
    Q_OBJECT

public:
    /// \a taken tells whether a marker layer for a label is there already.
    SoundMarkersDialog(std::vector<SoundSource> sources, double fps, int frames, int playhead,
        std::function<bool(const QString& label)> taken, QWidget* parent);

    struct Marker
    {
        int frame = 0;
        /// Empty where a line ends.
        QString label;
    };
    std::vector<Marker> markers() const;
    /// What the markers are called, before any number.
    QString label() const;
    bool replaces() const;

protected:
    void soundChanged() override;
    void settingsChanged() override;
    std::vector<int> clicks() const override { return _marks; }

private:
    enum Kind { Hits, Beats, Bars, Lines };
    Kind kind() const;
    fla::audio::Grid grid() const;
    int division() const;
    void estimate();
    void tap();
    void refresh();

    QComboBox* _kind;
    QSlider* _sensitivity;
    QDoubleSpinBox* _pause;
    QCheckBox* _snap;
    QComboBox* _division;
    QWidget* _gridRow;
    QDoubleSpinBox* _tempo;
    QDoubleSpinBox* _downbeat;
    QSpinBox* _beatsPerBar;
    QLineEdit* _label;
    QCheckBox* _number;
    QCheckBox* _replace;
    QLabel* _found;
    QPushButton* _ok;
    std::function<bool(const QString&)> _taken;
    /// The tempo was set by hand, and stays when the frequencies change.
    bool _ownTempo = false;
    bool _ownLabel = false;
    std::vector<double> _levels;
    std::vector<std::pair<int, int>> _lines;
    /// Taken away and added by hand, over what is found.
    std::set<int> _removed;
    std::set<int> _added;
    std::vector<int> _marks;
    std::vector<double> _taps;
    QElapsedTimer _tapClock;
};

/// Somewhere Sound to Keys can write: a numeric setting and the frames it
/// is there for.
struct SoundTarget
{
    QString name;
    double low = 0.0;
    double high = 100.0;
    double min = -100000.0;
    double max = 100000.0;
    int first = 0;
    int last = 0;
};

/// Sound to Keys: the level of a range of frequencies, as keys on a setting.
class SoundKeysDialog : public SoundTimingDialog
{
    Q_OBJECT

public:
    SoundKeysDialog(std::vector<SoundSource> sources, std::vector<SoundTarget> targets, double fps, int frames,
        int playhead, QWidget* parent);

    int target() const;
    /// The keys, by frame on the timeline.
    std::vector<std::pair<int, double>> keys() const;

protected:
    void soundChanged() override { settingsChanged(); }
    void settingsChanged() override;

private:
    std::vector<SoundTarget> _targets;
    QComboBox* _target;
    QDoubleSpinBox* _low;
    QDoubleSpinBox* _high;
    QSpinBox* _attack;
    QSpinBox* _release;
    QSpinBox* _quiet;
    QSpinBox* _detail;
    QLabel* _found;
    std::vector<std::pair<int, double>> _keys;
};
