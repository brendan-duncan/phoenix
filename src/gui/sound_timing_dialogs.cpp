#include "sound_timing_dialogs.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace {

constexpr size_t kBlock = 256;
constexpr double kRuler = 20.0;
constexpr int kScrollSteps = 100000;
/// Fewer frames than this never fill the view.
constexpr double kClosest = 12.0;

const QColor kMark("#ff9f1c");

} // namespace

SoundView::SoundView(QWidget* parent)
    : QWidget(parent)
    , _scroll(new QScrollBar(Qt::Horizontal, this))
{
    setObjectName("soundView");
    setAccessibleName("Sound");
    setMinimumSize(240, 130);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setMouseTracking(true);
    _scroll->setAccessibleName("Pan sound");
    connect(_scroll, &QScrollBar::valueChanged, this, [this](int value) {
        _start = std::max(0.0, _frames - _span) * value / kScrollSteps;
        update();
    });
}

void SoundView::setSound(std::shared_ptr<const PcmBuffer> sound, double fps, int frames)
{
    _sound = std::move(sound);
    _fps = fps;
    const bool same = _frames == std::max(1, frames);
    _frames = std::max(1, frames);
    _peaks.clear();
    if (_sound)
        for (size_t at = 0; at < _sound->samples.size(); at += kBlock * 2)
        {
            float peak = 0.0f;
            const size_t end = std::min(_sound->samples.size(), at + kBlock * 2);
            for (size_t i = at; i < end; ++i)
                peak = std::max(peak, std::fabs(_sound->samples[i]));
            _peaks.push_back(peak);
        }
    if (!same || _span <= 1.0)
        showFrames(0, _frames);
    update();
}

void SoundView::setMarks(const std::vector<int>& marks)
{
    _marks = marks;
    update();
}

void SoundView::setGrid(const std::vector<int>& beats, const std::vector<int>& bars)
{
    _beats = beats;
    _bars = bars;
    update();
}

void SoundView::setCurve(const std::vector<double>& curve, int first)
{
    _curve = curve;
    _curveFirst = first;
    update();
}

void SoundView::setPlayhead(double frame, bool follow)
{
    _playhead = std::clamp(frame, 0.0, static_cast<double>(_frames));
    if (follow && (_playhead < _start || _playhead > _start + _span))
        showFrames(_playhead, _playhead + _span);
    update();
}

void SoundView::showFrames(double first, double last)
{
    _span = std::clamp(last - first, std::min(kClosest, static_cast<double>(_frames)), static_cast<double>(_frames));
    const double room = _frames - _span;
    _start = std::clamp(first, 0.0, room);
    const QSignalBlocker block(_scroll);
    _scroll->setRange(0, room > 0.0 ? kScrollSteps : 0);
    const int page = room > 0.0 ? std::max(1, static_cast<int>(std::min(1e8, kScrollSteps * _span / room))) : 1;
    _scroll->setPageStep(page);
    _scroll->setSingleStep(std::max(1, page / 12));
    _scroll->setValue(room > 0.0 ? qRound(_start * kScrollSteps / room) : 0);
    update();
}

void SoundView::zoom(double factor, double aboutX)
{
    const double part = aboutX < 0.0 ? 0.5 : std::clamp(aboutX / std::max(1, width()), 0.0, 1.0);
    const double about = _start + _span * part;
    const double span = std::clamp(_span / factor, std::min(kClosest, static_cast<double>(_frames)), static_cast<double>(_frames));
    showFrames(about - span * part, about + span * (1.0 - part));
}

double SoundView::xOf(double frame) const
{
    return (frame - _start) * width() / _span;
}

double SoundView::frameAt(double x) const
{
    return std::clamp(_start + x * _span / std::max(1, width()), 0.0, static_cast<double>(_frames));
}

double SoundView::plotHeight() const
{
    return height() - _scroll->sizeHint().height();
}

void SoundView::resizeEvent(QResizeEvent*)
{
    _scroll->setGeometry(0, static_cast<int>(plotHeight()), width(), _scroll->sizeHint().height());
}

void SoundView::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    const double bottom = plotHeight();
    painter.fillRect(rect(), palette().color(QPalette::Base));
    painter.fillRect(QRectF(0, 0, width(), kRuler), palette().color(QPalette::Window));
    const QRectF area(0, kRuler, width(), bottom - kRuler);
    const double perFrame = width() / _span;

    // The grid under everything, its beats only where there is room.
    QColor line = palette().color(QPalette::Text);
    const auto rule = [&](const std::vector<int>& frames, int alpha) {
        if (frames.size() < 2 || (frames[1] - frames[0]) * perFrame < 5.0)
            return;
        line.setAlpha(alpha);
        painter.setPen(line);
        for (int frame : frames)
            if (const double x = xOf(frame); x >= 0 && x <= width())
                painter.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
    };
    rule(_beats, 40);
    rule(_bars, 100);

    // The sound, about its middle.
    QColor wave = palette().color(QPalette::Text);
    wave.setAlpha(140);
    painter.setPen(wave);
    const double middle = area.center().y();
    const double reach = area.height() / 2.0 - 4.0;
    const double perSample = PcmBuffer::kRate / _fps;
    for (int x = 0; x < width() && !_peaks.empty(); ++x)
    {
        const size_t first = static_cast<size_t>(frameAt(x) * perSample) / kBlock;
        const size_t last = std::min(_peaks.size(), std::max(first + 1, static_cast<size_t>(frameAt(x + 1) * perSample) / kBlock));
        float peak = 0.0f;
        for (size_t i = first; i < last; ++i)
            peak = std::max(peak, _peaks[i]);
        painter.drawLine(QPointF(x + 0.5, middle - peak * reach), QPointF(x + 0.5, middle + peak * reach));
    }

    if (!_curve.empty())
    {
        const double end = _curveFirst + static_cast<double>(_curve.size());
        painter.fillRect(QRectF(0, area.top(), std::max(0.0, xOf(_curveFirst)), area.height()), QColor(0, 0, 0, 75));
        painter.fillRect(QRectF(xOf(end), area.top(), std::max(0.0, width() - xOf(end)), area.height()), QColor(0, 0, 0, 75));
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setPen(QPen(kMark, 1.6));
        QPainterPath path;
        for (size_t i = 0; i < _curve.size(); ++i)
        {
            const QPointF at(xOf(_curveFirst + static_cast<double>(i) + 0.5), area.bottom() - 4.0 - _curve[i] * (area.height() - 8.0));
            i ? path.lineTo(at) : path.moveTo(at);
        }
        painter.drawPath(path);
        painter.setRenderHint(QPainter::Antialiasing, false);
    }

    // Frame numbers, as the timeline counts them.
    painter.setPen(palette().color(QPalette::WindowText));
    int step = 1;
    for (int i = 0; step * perFrame < 60.0; ++i)
        step = i % 3 == 0 ? step * 5 : step * 2;
    for (int frame = static_cast<int>(_start) / step * step; frame <= _start + _span && frame < _frames; frame += step)
    {
        const double x = xOf(frame);
        painter.drawLine(QPointF(x, kRuler - 5), QPointF(x, kRuler));
        painter.drawText(QPointF(x + 3, kRuler - 6), QString::number(frame + 1));
    }

    for (int mark : _marks)
    {
        const double x = xOf(mark);
        if (x < -6 || x > width() + 6)
            continue;
        painter.setPen(kMark);
        painter.drawLine(QPointF(x, kRuler), QPointF(x, bottom));
        painter.setPen(Qt::NoPen);
        painter.setBrush(kMark);
        if (_marks.size() < 2 || perFrame * _frames / static_cast<double>(_marks.size()) > 9.0)
            painter.drawPolygon(QPolygonF({QPointF(x - 4, kRuler), QPointF(x + 4, kRuler), QPointF(x, kRuler + 7)}));
        painter.setBrush(Qt::NoBrush);
    }
    painter.setPen(QPen(QColor(230, 60, 60), 1.5));
    painter.drawLine(QPointF(xOf(_playhead), 0), QPointF(xOf(_playhead), bottom));
}

int SoundView::markNear(double x) const
{
    int nearest = -1;
    double reach = 6.0;
    for (int mark : _marks)
        if (const double off = std::fabs(xOf(mark) - x); off < reach)
        {
            reach = off;
            nearest = mark;
        }
    return nearest;
}

void SoundView::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton)
        return;
    setPlayhead(frameAt(event->position().x()));
    emit playheadMoved(_playhead);
}

void SoundView::mouseMoveEvent(QMouseEvent* event)
{
    if (event->buttons() & Qt::LeftButton)
    {
        setPlayhead(frameAt(event->position().x()));
        emit playheadMoved(_playhead);
    }
    else
        setToolTip(QString("Frame %1").arg(std::min(_frames, static_cast<int>(frameAt(event->position().x())) + 1)));
}

void SoundView::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton || !_markable)
        return;
    const int near = markNear(event->position().x());
    emit markToggled(near >= 0 ? near : std::min(_frames - 1, static_cast<int>(frameAt(event->position().x()))));
}

void SoundView::wheelEvent(QWheelEvent* event)
{
    const QPoint turn = event->angleDelta();
    if (std::abs(turn.x()) > std::abs(turn.y()))
        showFrames(_start - turn.x() * _span / 1200.0, _start - turn.x() * _span / 1200.0 + _span);
    else if (turn.y())
        zoom(std::pow(1.25, turn.y() / 120.0), event->position().x());
    event->accept();
}

SoundTimingDialog::SoundTimingDialog(std::vector<SoundSource> sources, double fps, int frames, int playhead, QWidget* parent)
    : QDialog(parent)
    , _fps(fps)
    , _frames(std::max(1, frames))
    , _sources(std::move(sources))
{
    _layout = new QVBoxLayout(this);
    _view = new SoundView(this);
    _view->setPlayhead(playhead);
    _layout->addWidget(_view, 1);

    auto* bar = new QHBoxLayout;
    _play = new QPushButton("Play", this);
    _play->setAutoDefault(false);
    bar->addWidget(_play);
    bar->addStretch();
    for (const auto& [name, factor] : {std::pair<const char*, double>{"Zoom Out", 0.5}, {"Zoom In", 2.0}, {"Fit", 0.0}})
    {
        auto* button = new QPushButton(name, this);
        button->setAutoDefault(false);
        bar->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this, by = factor]() {
            if (by > 0.0)
                _view->zoom(by);
            else
                _view->showFrames(0, _frames);
        });
    }
    _layout->addLayout(bar);

    _form = new QFormLayout;
    _layout->addLayout(_form);
    _source = new QComboBox(this);
    for (const SoundSource& each : _sources)
        _source->addItem(each.name);
    _form->addRow("Sound", _source);
    _range = new QComboBox(this);
    _range->addItem("All");
    _range->addItem("Low (kick, bass)");
    _range->addItem("Middle (voice, snare)");
    _range->addItem("High (hats, cymbals)");
    _form->addRow("Frequencies", _range);

    connect(_source, &QComboBox::currentIndexChanged, this, [this]() { begin(); });
    connect(_range, &QComboBox::currentIndexChanged, this, [this]() { settingsChanged(); });
    connect(_play, &QPushButton::clicked, this, &SoundTimingDialog::togglePlay);
    connect(_view, &SoundView::playheadMoved, this, [this]() {
        if (playing())
        {
            stop();
            togglePlay();
        }
    });
    _tick.setInterval(33);
    connect(&_tick, &QTimer::timeout, this, [this]() {
        const double at = _playedFrom + _clock.elapsed() / 1000.0 * _fps;
        if (at >= _frames)
        {
            stop();
            _view->setPlayhead(_playedFrom, true);
        }
        else
            _view->setPlayhead(at, true);
    });
}

SoundTimingDialog::~SoundTimingDialog()
{
    stop();
}

void SoundTimingDialog::begin()
{
    stop();
    const int index = _source->currentIndex();
    if (index >= 0 && !_heard.count(index))
    {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        Heard heard;
        heard.pcm = _sources[static_cast<size_t>(index)].mix();
        if (!heard.pcm)
            heard.pcm = std::make_shared<PcmBuffer>();
        const bool any = std::any_of(heard.pcm->samples.begin(), heard.pcm->samples.end(),
            [](float each) { return std::fabs(each) > 1e-4f; });
        if (any)
            heard.analysis = fla::audio::analyze(heard.pcm->samples, PcmBuffer::kRate, _fps, _frames);
        _heard[index] = std::move(heard);
        QApplication::restoreOverrideCursor();
    }
    _view->setSound(pcm(), _fps, _frames);
    soundChanged();
}

const fla::audio::Analysis& SoundTimingDialog::sound() const
{
    static const fla::audio::Analysis none;
    const auto found = _heard.find(_source->currentIndex());
    return found == _heard.end() ? none : found->second.analysis;
}

const std::shared_ptr<const PcmBuffer>& SoundTimingDialog::pcm() const
{
    static const std::shared_ptr<const PcmBuffer> none = std::make_shared<PcmBuffer>();
    const auto found = _heard.find(_source->currentIndex());
    return found == _heard.end() ? none : found->second.pcm;
}

int SoundTimingDialog::firstBand() const
{
    const int range = _range->currentIndex();
    return range == 2 ? fla::audio::bandAt(250, 32) : range == 3 ? fla::audio::bandAt(4000, 32) : 0;
}

int SoundTimingDialog::lastBand() const
{
    const int range = _range->currentIndex();
    return range == 1 ? fla::audio::bandAt(200, 32) : range == 2 ? fla::audio::bandAt(3500, 32) : -1;
}

void SoundTimingDialog::stop()
{
    if (_voice >= 0)
        AudioEngine::instance().stop(_voice);
    _voice = -1;
    _tick.stop();
    _play->setText("Play");
}

void SoundTimingDialog::togglePlay()
{
    if (playing())
    {
        stop();
        return;
    }
    std::shared_ptr<const PcmBuffer> heard = pcm();
    if (!heard || heard->samples.empty())
        return;
    const double perFrame = PcmBuffer::kRate / _fps;
    if (const std::vector<int> marks = clicks(); !marks.empty())
    {
        // A tick at each marker, over the sound turned down a little.
        auto mixed = std::make_shared<PcmBuffer>(*heard);
        for (float& sample : mixed->samples)
            sample *= 0.7f;
        for (int mark : marks)
            for (size_t i = 0; i < 1300; ++i)
            {
                const size_t at = static_cast<size_t>(std::llround(mark * perFrame)) + i;
                if (at >= mixed->frames())
                    break;
                const float tick = 0.5f * std::exp(-static_cast<float>(i) / 260.0f) * std::sin(static_cast<float>(i) * 0.27f);
                for (size_t side = 0; side < 2; ++side)
                    mixed->samples[at * 2 + side] = std::clamp(mixed->samples[at * 2 + side] + tick, -1.0f, 1.0f);
            }
        heard = mixed;
    }
    _playedFrom = _view->playhead() >= _frames ? 0.0 : _view->playhead();
    _voice = AudioEngine::instance().play(heard, static_cast<size_t>(_playedFrom * perFrame), heard->frames());
    if (_voice < 0)
        return;
    _clock.start();
    _tick.start();
    _play->setText("Stop");
}

SoundMarkersDialog::SoundMarkersDialog(std::vector<SoundSource> sources, double fps, int frames, int playhead,
    std::function<bool(const QString& label)> taken, QWidget* parent)
    : SoundTimingDialog(std::move(sources), fps, frames, playhead, parent)
    , _taken(std::move(taken))
{
    setWindowTitle("Sound Markers");
    _view->setMarkable(true);
    _view->setWhatsThis("Double-click to add a marker or take one away. The wheel zooms.");

    _kind = new QComboBox(this);
    _kind->addItems({"Sounds heard", "Every beat", "Every bar", "Spoken lines"});
    _form->insertRow(0, "Mark", _kind);

    _sensitivity = new QSlider(Qt::Horizontal, this);
    _sensitivity->setRange(0, 100);
    _sensitivity->setValue(75);
    _form->addRow("Sensitivity", _sensitivity);

    _pause = new QDoubleSpinBox(this);
    _pause->setRange(0.05, 5.0);
    _pause->setSingleStep(0.05);
    _pause->setValue(0.35);
    _pause->setSuffix(" s");
    _pause->setToolTip("A silence this long ends a line");
    _form->addRow("Pause between lines", _pause);

    _gridRow = new QWidget(this);
    auto* row = new QHBoxLayout(_gridRow);
    row->setContentsMargins(0, 0, 0, 0);
    _tempo = new QDoubleSpinBox(_gridRow);
    _tempo->setRange(0.0, 400.0);
    _tempo->setDecimals(2);
    _tempo->setSpecialValueText("None");
    _tempo->setSuffix(" BPM");
    _tempo->setAccessibleName("Tempo");
    row->addWidget(_tempo);
    auto* tapped = new QPushButton("Tap", _gridRow);
    tapped->setAutoDefault(false);
    tapped->setToolTip("Tap along, starting on the first beat of a bar. While the sound plays, that sets where the bars start too.");
    row->addWidget(tapped);
    auto* found = new QPushButton("Estimate", _gridRow);
    found->setAutoDefault(false);
    found->setToolTip("Work the tempo out from the sound again");
    row->addWidget(found);
    row->addStretch();
    _form->addRow("Tempo", _gridRow);

    auto* bars = new QWidget(this);
    auto* barsRow = new QHBoxLayout(bars);
    barsRow->setContentsMargins(0, 0, 0, 0);
    _downbeat = new QDoubleSpinBox(bars);
    _downbeat->setRange(1.0, std::max(1, frames));
    _downbeat->setDecimals(1);
    _downbeat->setAccessibleName("First beat");
    barsRow->addWidget(_downbeat);
    auto* here = new QPushButton("From Playhead", bars);
    here->setAutoDefault(false);
    barsRow->addWidget(here);
    barsRow->addWidget(new QLabel("Beats in a bar", bars));
    _beatsPerBar = new QSpinBox(bars);
    _beatsPerBar->setRange(1, 16);
    _beatsPerBar->setValue(4);
    barsRow->addWidget(_beatsPerBar);
    barsRow->addStretch();
    _form->addRow("First beat at frame", bars);

    auto* snapping = new QWidget(this);
    auto* snapRow = new QHBoxLayout(snapping);
    snapRow->setContentsMargins(0, 0, 0, 0);
    _snap = new QCheckBox("Move to the nearest beat", snapping);
    snapRow->addWidget(_snap);
    _division = new QComboBox(snapping);
    _division->addItems({"Whole beats", "Half beats", "Quarter beats"});
    _division->setAccessibleName("Beat division");
    snapRow->addWidget(_division);
    snapRow->addStretch();
    _form->addRow("Beats", snapping);

    auto* names = new QWidget(this);
    auto* nameRow = new QHBoxLayout(names);
    nameRow->setContentsMargins(0, 0, 0, 0);
    _label = new QLineEdit("Beat", names);
    _label->setAccessibleName("Frame label");
    nameRow->addWidget(_label, 1);
    _number = new QCheckBox("Number them", names);
    nameRow->addWidget(_number);
    _form->addRow("Frame label", names);
    _replace = new QCheckBox("Replace the marker layer of that name", this);
    _replace->setChecked(true);
    _form->addRow(QString(), _replace);

    _found = new QLabel(this);
    _found->setWordWrap(true);
    _layout->addWidget(_found);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    _ok = buttons->button(QDialogButtonBox::Ok);
    _layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    const auto anew = [this]() {
        _removed.clear();
        _added.clear();
        refresh();
    };
    connect(_kind, &QComboBox::currentIndexChanged, this, [this, anew]() {
        if (!_ownLabel)
            _label->setText(kind() == Bars ? "Bar" : kind() == Lines ? "Line" : "Beat");
        _number->setChecked(kind() == Lines);
        anew();
    });
    // What was added and taken away by hand stays as the rest is adjusted.
    connect(_sensitivity, &QSlider::valueChanged, this, [this]() { refresh(); });
    connect(_pause, &QDoubleSpinBox::valueChanged, this, [this]() { refresh(); });
    connect(_snap, &QCheckBox::toggled, this, [this]() { refresh(); });
    connect(_division, &QComboBox::currentIndexChanged, this, [this]() { refresh(); });
    connect(_tempo, &QDoubleSpinBox::valueChanged, this, [this]() {
        _ownTempo = true;
        refresh();
    });
    connect(_downbeat, &QDoubleSpinBox::valueChanged, this, [this]() {
        _ownTempo = true;
        refresh();
    });
    connect(_beatsPerBar, &QSpinBox::valueChanged, this, [this]() { refresh(); });
    connect(tapped, &QPushButton::pressed, this, &SoundMarkersDialog::tap);
    connect(found, &QPushButton::clicked, this, [this]() {
        estimate();
        refresh();
    });
    connect(here, &QPushButton::clicked, this, [this]() { _downbeat->setValue(std::floor(_view->playhead()) + 1.0); });
    connect(_label, &QLineEdit::textEdited, this, [this]() { _ownLabel = true; });
    connect(_label, &QLineEdit::textChanged, this, [this]() { refresh(); });
    connect(_view, &SoundView::markToggled, this, [this](int frame) {
        if (std::binary_search(_marks.begin(), _marks.end(), frame))
        {
            _added.erase(frame);
            _removed.insert(frame);
        }
        else
        {
            _removed.erase(frame);
            _added.insert(frame);
        }
        refresh();
    });
    begin();
}

SoundMarkersDialog::Kind SoundMarkersDialog::kind() const
{
    return static_cast<Kind>(std::max(0, _kind->currentIndex()));
}

fla::audio::Grid SoundMarkersDialog::grid() const
{
    fla::audio::Grid grid;
    grid.bpm = _tempo->value();
    grid.first = _downbeat->value() - 1.0;
    grid.beats = _beatsPerBar->value();
    return grid;
}

int SoundMarkersDialog::division() const
{
    return 1 << std::max(0, _division->currentIndex());
}

void SoundMarkersDialog::soundChanged()
{
    _levels = fla::audio::levels(pcm()->samples, PcmBuffer::kRate, _fps, _frames);
    _removed.clear();
    _added.clear();
    _ownTempo = false;
    settingsChanged();
}

void SoundMarkersDialog::settingsChanged()
{
    if (!_ownTempo)
        estimate();
    refresh();
}

void SoundMarkersDialog::estimate()
{
    const fla::audio::Grid found = fla::audio::estimateGrid(sound(), _fps, firstBand(), lastBand());
    const QSignalBlocker tempo(_tempo);
    const QSignalBlocker downbeat(_downbeat);
    _tempo->setValue(found.bpm);
    _downbeat->setValue(found.first + 1.0);
    _ownTempo = false;
}

void SoundMarkersDialog::tap()
{
    // After a couple of seconds without one, a tap starts over.
    if (!_tapClock.isValid() || (!_taps.empty() && _tapClock.elapsed() / 1000.0 - _taps.back() > 2.0))
    {
        _tapClock.start();
        _taps.clear();
    }
    _taps.push_back(_tapClock.elapsed() / 1000.0);
    if (_taps.size() == 1 && playing())
    {
        const QSignalBlocker block(_downbeat);
        _downbeat->setValue(_view->playhead() + 1.0);
        _ownTempo = true;
    }
    if (const double bpm = fla::audio::tappedTempo(_taps); bpm > 0.0)
        _tempo->setValue(bpm);
}

void SoundMarkersDialog::refresh()
{
    const Kind marks = kind();
    const fla::audio::Grid beats = grid();
    const double sensitivity = _sensitivity->value();
    std::vector<int> found;
    _lines.clear();
    if (marks == Hits)
    {
        found = fla::audio::detectBeats(sound(), _fps, 3.0 - sensitivity * 0.02, firstBand(), lastBand()).frames;
        if (_snap->isChecked())
            found = fla::audio::snapToGrid(found, beats, _fps, _frames, division());
    }
    else if (marks == Lines)
    {
        _lines = fla::audio::phrases(_levels, _fps, 0.01 + 0.2 * (1.0 - sensitivity / 100.0), _pause->value());
        for (const auto& [first, last] : _lines)
            found.push_back(first);
    }
    else
        found = fla::audio::gridFrames(beats, _fps, _frames, marks == Bars, division());

    std::set<int> all(found.begin(), found.end());
    for (int frame : _removed)
        all.erase(frame);
    all.insert(_added.begin(), _added.end());
    _marks.assign(all.begin(), all.end());

    _form->setRowVisible(_sensitivity, marks == Hits || marks == Lines);
    _form->setRowVisible(_pause, marks == Lines);
    _form->setRowVisible(_gridRow, marks != Lines);
    _form->setRowVisible(_downbeat->parentWidget(), marks != Lines);
    _form->setRowVisible(_snap->parentWidget(), marks == Hits || marks == Beats);
    _snap->setVisible(marks == Hits);
    _division->setEnabled(marks == Beats || _snap->isChecked());
    _replace->setVisible(_taken && _taken(label()));

    _view->setMarks(_marks);
    if (marks == Lines)
        _view->setGrid({}, {});
    else
        _view->setGrid(fla::audio::gridFrames(beats, _fps, _frames, false), fla::audio::gridFrames(beats, _fps, _frames, true));
    QString note = sound().frames ? QString("%1 marker%2.").arg(_marks.size()).arg(_marks.size() == 1 ? "" : "s")
                                  : QString("There is no sound to hear here.");
    if (sound().frames && marks != Lines && beats.bpm <= 0.0)
        note += " No steady beat was found: set the tempo, or tap it.";
    _found->setText(note + " Double-click the sound to add one or take one away.");
    _ok->setEnabled(!_marks.empty() && !label().isEmpty());
}

QString SoundMarkersDialog::label() const
{
    return _label->text().trimmed();
}

bool SoundMarkersDialog::replaces() const
{
    return _replace->isChecked();
}

std::vector<SoundMarkersDialog::Marker> SoundMarkersDialog::markers() const
{
    std::vector<Marker> out;
    int number = 0;
    for (size_t i = 0; i < _marks.size(); ++i)
    {
        const int frame = _marks[i];
        out.push_back({frame, _number->isChecked() ? QString("%1 %2").arg(label()).arg(++number) : label()});
        // Where a line stops, so its span is as long as it is.
        for (const auto& [first, last] : _lines)
            if (first == frame && last + 1 < (i + 1 < _marks.size() ? _marks[i + 1] : _frames))
                out.push_back({last + 1, QString()});
    }
    return out;
}

SoundKeysDialog::SoundKeysDialog(std::vector<SoundSource> sources, std::vector<SoundTarget> targets, double fps, int frames,
    int playhead, QWidget* parent)
    : SoundTimingDialog(std::move(sources), fps, frames, playhead, parent)
    , _targets(std::move(targets))
{
    setWindowTitle("Sound to Keys");
    _target = new QComboBox(this);
    for (const SoundTarget& each : _targets)
        _target->addItem(each.name);
    _form->insertRow(0, "Key", _target);

    auto* output = new QWidget(this);
    auto* row = new QHBoxLayout(output);
    row->setContentsMargins(0, 0, 0, 0);
    _low = new QDoubleSpinBox(output);
    _high = new QDoubleSpinBox(output);
    row->addWidget(new QLabel("Silent", output));
    row->addWidget(_low);
    row->addWidget(new QLabel("Loudest", output));
    row->addWidget(_high);
    row->addStretch();
    _low->setAccessibleName("Value when silent");
    _high->setAccessibleName("Value when loudest");
    _form->addRow("Values", output);

    const auto spin = [this](int low, int high, int value, const char* suffix, const char* tip) {
        auto* box = new QSpinBox(this);
        box->setRange(low, high);
        box->setValue(value);
        box->setSuffix(suffix);
        box->setToolTip(tip);
        connect(box, &QSpinBox::valueChanged, this, [this]() { settingsChanged(); });
        return box;
    };
    _attack = spin(0, 240, 0, " frames", "How long it takes to rise from silent to loudest");
    _form->addRow("Rise over", _attack);
    _release = spin(0, 240, 6, " frames", "How long it takes to fall back");
    _form->addRow("Fall over", _release);
    _quiet = spin(0, 95, 20, "%", "Sound under this level counts as silence");
    _form->addRow("Ignore below", _quiet);
    _detail = spin(0, 50, 3, "%", "How far the keys may stray from the sound: more gives fewer keys");
    _form->addRow("Simplify", _detail);

    _found = new QLabel(this);
    _found->setWordWrap(true);
    _layout->addWidget(_found);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    _layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    const auto choose = [this]() {
        const int index = _target->currentIndex();
        if (index < 0)
            return;
        const SoundTarget& to = _targets[static_cast<size_t>(index)];
        for (QDoubleSpinBox* box : {_low, _high})
        {
            const QSignalBlocker block(box);
            box->setRange(to.min, to.max);
            box->setValue(box == _low ? to.low : to.high);
        }
        settingsChanged();
    };
    for (QDoubleSpinBox* box : {_low, _high})
        connect(box, &QDoubleSpinBox::valueChanged, this, [this]() { settingsChanged(); });
    connect(_target, &QComboBox::currentIndexChanged, this, choose);
    begin();
    choose();
}

int SoundKeysDialog::target() const
{
    return _target->currentIndex();
}

std::vector<std::pair<int, double>> SoundKeysDialog::keys() const
{
    return _keys;
}

void SoundKeysDialog::settingsChanged()
{
    _keys.clear();
    const int index = _target->currentIndex();
    if (index < 0)
        return;
    const SoundTarget& to = _targets[static_cast<size_t>(index)];
    const std::vector<double> heard = fla::audio::envelope(sound(), firstBand(), lastBand(), _quiet->value() / 100.0,
        _attack->value(), _release->value());
    std::vector<double> part;
    for (int frame = to.first; frame <= to.last; ++frame)
        part.push_back(frame < static_cast<int>(heard.size()) ? heard[static_cast<size_t>(frame)] : 0.0);
    std::vector<double> drawn(part.size(), 0.0);
    const auto reduced = fla::audio::reduced(part, _detail->value() / 100.0);
    for (size_t i = 0; i < reduced.size(); ++i)
    {
        const auto [frame, level] = reduced[i];
        _keys.emplace_back(to.first + frame, _low->value() + level * (_high->value() - _low->value()));
        // The view shows the line the keys make, not the sound's own.
        const int next = i + 1 < reduced.size() ? reduced[i + 1].first : static_cast<int>(part.size());
        for (int at = frame; at < next; ++at)
            drawn[static_cast<size_t>(at)] = i + 1 < reduced.size() ?
                level + (reduced[i + 1].second - level) * (at - frame) / (next - frame) : level;
    }
    _view->setCurve(drawn, to.first);
    _found->setText(sound().frames ?
        QString("%1 keys on frames %2 to %3.").arg(_keys.size()).arg(to.first + 1).arg(to.last + 1) :
        QString("There is no sound to hear here."));
}
