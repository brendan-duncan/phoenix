#include "envelope_dialog.h"

#include <QCheckBox>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace {

constexpr int kFull = 32768;
constexpr int kMaxPoints = 8;
constexpr double kRuler = 26.0;
constexpr double kBand = 24.0;
constexpr double kMargin = 6.0;
constexpr int kScrollSteps = 1000000;
constexpr double kHandle = 4.0;

} // namespace

EnvelopeEditor::EnvelopeEditor(std::shared_ptr<const PcmBuffer> sound, double frameRate, int firstFrame,
    int animationEnd, int streamEnd, QWidget* parent)
    : QWidget(parent)
    , _sound(std::move(sound))
    , _frameRate(frameRate > 0.0 ? frameRate : 24.0)
    , _firstFrame(firstFrame)
    , _animationEnd(animationEnd)
    , _streamEnd(streamEnd)
    , _scroll(new QScrollBar(Qt::Horizontal, this))
{
    setMinimumSize(400, 240);
    setMouseTracking(true);
    _scroll->setAccessibleName("Pan sound");
    connect(_scroll, &QScrollBar::valueChanged, this, [this](int value) {
        _start = value * std::max(0.0, double(length()) - _span) / kScrollSteps;
        update();
    });
    fitSound();
}

size_t EnvelopeEditor::length() const
{
    return _sound ? _sound->frames() : 0;
}

size_t EnvelopeEditor::animationEnd() const
{
    return fla::frame_sound::sampleAtFrame(in, _animationEnd - _firstFrame, _frameRate);
}

size_t EnvelopeEditor::playbackEnd() const
{
    const size_t end = std::min(out ? out : length(), length());
    return _streamEnd ? std::min(end, fla::frame_sound::sampleAtFrame(in, _streamEnd - _firstFrame, _frameRate)) : end;
}

void EnvelopeEditor::resizeEvent(QResizeEvent*)
{
    _scroll->setGeometry(0, int(plotHeight()), width(), _scroll->sizeHint().height());
}

double EnvelopeEditor::plotHeight() const
{
    return height() - _scroll->sizeHint().height();
}

double EnvelopeEditor::samplesPerPixel() const
{
    return _span / (width() - 2 * kMargin);
}

void EnvelopeEditor::setRange(double start, double span)
{
    const double total = std::max(1.0, double(length()));
    _span = std::clamp(span, std::min(total, double(width())), total);
    const double remaining = total - _span;
    _start = std::clamp(start, 0.0, remaining);
    // Normalize the scrollbar so long files never overflow its int range.
    const QSignalBlocker block(_scroll);
    _scroll->setRange(0, remaining > 0 ? kScrollSteps : 0);
    const int page = remaining > 0 ? std::max(1, int(std::min(1e9, kScrollSteps * _span / remaining))) : 1;
    _scroll->setPageStep(page);
    _scroll->setSingleStep(std::max(1, page / 12));
    _scroll->setValue(remaining > 0 ? qRound(_start * kScrollSteps / remaining) : 0);
    update();
}

void EnvelopeEditor::zoom(double factor)
{
    const double span = std::max(double(width()), _span / factor);
    setRange(_start + (_span - span) / 2, span);
}

void EnvelopeEditor::fitSound()
{
    setRange(0, double(length()));
}

void EnvelopeEditor::fitAnimation()
{
    const double duration = double(std::min(length(), animationEnd())) - in;
    const double pad = duration * 0.05;
    setRange(double(in) - pad, duration + 2 * pad);
}

void EnvelopeEditor::copyChannel(int from)
{
    for (auto& point : points)
        point.setLevel(from, point.level(from), true);
    update();
    emit changed();
}

void EnvelopeEditor::setShowFrames(bool frames)
{
    _showFrames = frames;
    update();
}

QRectF EnvelopeEditor::lane(int channel) const
{
    const double half = (plotHeight() - kBand - kRuler) / 2;
    return QRectF(0, kBand + channel * (half + kRuler) + kMargin, width(), half - 2 * kMargin);
}

QRectF EnvelopeEditor::ruler() const
{
    return QRectF(0, lane(0).bottom() + kMargin, width(), kRuler);
}

double EnvelopeEditor::xOf(size_t sample) const
{
    return kMargin + (double(sample) - _start) / samplesPerPixel();
}

size_t EnvelopeEditor::sampleAt(double x) const
{
    return static_cast<size_t>(std::clamp(std::round(_start + (x - kMargin) * samplesPerPixel()), 0.0, double(length())));
}

void EnvelopeEditor::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.fillRect(rect(), palette().color(QPalette::Base));
    QColor wave = palette().color(QPalette::Text);
    wave.setAlpha(140);
    const QColor envelope = palette().color(QPalette::Base).lightness() > 128 ? QColor("#0066b4") : QColor("#40bbff");
    const auto boundedX = [this](size_t sample) { return std::clamp(xOf(sample), 0.0, double(width())); };
    const double startX = boundedX(in);
    const double endX = boundedX(animationEnd());
    const double activeX = boundedX(std::min(playbackEnd(), animationEnd()));
    // This strip follows the animation, even when the file continues for minutes.
    const QColor band("#176d88");
    painter.fillRect(QRectF(startX, 0, endX - startX, kBand), band);
    painter.setPen(Qt::white);
    const QRectF label(startX + 5, 0, endX - startX - 10, kBand);
    if (label.width() > 30)
        painter.drawText(label, Qt::AlignVCenter | Qt::AlignRight, fontMetrics().elidedText(
            QString("Animation   %1 – %2").arg(_firstFrame + 1).arg(_animationEnd), Qt::ElideLeft, int(label.width())));
    if (width() - endX > fontMetrics().horizontalAdvance("After animation") + 20)
    {
        painter.setPen(wave);
        painter.drawText(QRectF(endX + 8, 0, width() - endX - 8, kBand), Qt::AlignVCenter, "After animation");
    }
    for (int channel = 0; channel < 2; ++channel)
    {
        const QRectF area = lane(channel);
        painter.fillRect(area.adjusted(0, 1, 0, -1), palette().color(QPalette::AlternateBase));
        // The waveform: each pixel's peak, about the lane's middle.
        if (_sound)
        {
            painter.setPen(QPen(wave, 1.0));
            const double middle = area.center().y();
            const double reach = area.height() / 2.0 - 2.0;
            for (int x = int(kMargin); x < width() - kMargin; ++x)
            {
                const size_t first = sampleAt(x);
                const size_t last = std::min(length(), sampleAt(x + 1) + 1);
                float peak = 0.0f;
                for (size_t s = first; s < last; s += std::max<size_t>(1, (last - first) / 64))
                    peak = std::max(peak, std::fabs(_sound->samples[s * 2 + static_cast<size_t>(channel)]));
                painter.drawLine(QPointF(x + 0.5, middle - peak * reach), QPointF(x + 0.5, middle + peak * reach));
            }
        }
        const QRectF badge(8, area.center().y() - 10, 20, 20);
        painter.fillRect(badge, palette().color(QPalette::Base));
        painter.setPen(palette().color(QPalette::Text));
        painter.drawText(badge, Qt::AlignCenter, channel == 0 ? "L" : "R");
        painter.fillRect(QRectF(0, area.top(), startX, area.height()), QColor(0, 0, 0, 75));
        painter.fillRect(QRectF(activeX, area.top(), width() - activeX, area.height()), QColor(0, 0, 0, 75));
        // The envelope, full volume at the top of the lane.
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setPen(QPen(envelope, 1.5));
        QPainterPath line;
        const auto yOf = [&area](int level) { return area.bottom() - area.height() * level / static_cast<double>(kFull); };
        const size_t first = sampleAt(0), last = sampleAt(width());
        line.moveTo(xOf(first), yOf(fla::frame_sound::envelopeLevel(points, channel, first)));
        for (const auto& point : points)
            if (point.mark > first && point.mark < last)
                line.lineTo(xOf(point.mark), yOf(point.level(channel)));
        line.lineTo(xOf(last), yOf(fla::frame_sound::envelopeLevel(points, channel, last)));
        painter.drawPath(line);
        painter.setBrush(Qt::white);
        for (const auto& point : points)
            if (point.mark >= first && point.mark <= last)
                painter.drawRect(QRectF(xOf(point.mark) - kHandle, yOf(point.level(channel)) - kHandle,
                    kHandle * 2.0, kHandle * 2.0));
        painter.setRenderHint(QPainter::Antialiasing, false);
        painter.setBrush(Qt::NoBrush);
    }
    // The ruler: seconds or frames, and the trim bars.
    const QRectF bar = ruler();
    painter.fillRect(bar, palette().color(QPalette::Window));
    painter.setPen(palette().color(QPalette::WindowText));
    const double unit = _showFrames ? PcmBuffer::kRate / _frameRate : PcmBuffer::kRate;
    double step = _showFrames ? 1.0 : 0.001;
    while (step * unit / samplesPerPixel() < 66.0)
        step *= 10;
    for (double divisor : {5.0, 2.0})
        if (step * unit / samplesPerPixel() >= 66.0 * divisor && (!_showFrames || step >= divisor))
        {
            step /= divisor;
            break;
        }
    // Frame labels are scene positions. The seconds ruler measures the source.
    const double origin = _showFrames ? double(in) : 0.0;
    const double firstTick = std::max(0.0, std::ceil((_start - origin - 0.5) / (unit * step)));
    for (double tick = firstTick; ; ++tick)
    {
        const double sample = origin + tick * step * unit;
        if (sample > _start + _span || (_showFrames && sample >= animationEnd()))
            break;
        if (sample < 0)
            continue;
        const double x = xOf(size_t(std::round(sample)));
        painter.drawLine(QPointF(x, bar.top()), QPointF(x, bar.top() + 5));
        painter.drawText(QPointF(x + 3, bar.bottom() - 5), _showFrames ?
            QString::number(_firstFrame + qRound(tick * step) + 1) : QString::number(tick * step, 'f', 3) + "s");
    }
    const auto trimBar = [&](size_t sample, const QColor& color) {
        const double x = xOf(sample);
        if (x < 0 || x > width())
            return;
        painter.fillRect(QRectF(x - 2.0, bar.top(), 4.0, bar.height()), color);
        painter.setPen(QPen(color, 1.0, Qt::DashLine));
        painter.drawLine(QPointF(x, 0.0), QPointF(x, height()));
    };
    trimBar(in, QColor(60, 200, 90));
    trimBar(out ? out : length(), QColor(230, 90, 60));
    if (_streamEnd && _streamEnd < _animationEnd)
        trimBar(fla::frame_sound::sampleAtFrame(in, _streamEnd - _firstFrame, _frameRate), QColor("#d58b18"));
    const double boundary = xOf(animationEnd());
    if (boundary >= 0 && boundary <= width())
    {
        painter.setPen(QPen(band, 2));
        painter.drawLine(QPointF(boundary, kBand), QPointF(boundary, plotHeight()));
    }
}

void EnvelopeEditor::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton)
        return;
    const QPointF at = event->position();
    _point = -1;
    _bar = 0;
    _press = at;
    _adding = false;
    if (ruler().contains(at))
    {
        const size_t end = out > 0 ? out : length();
        _bar = std::fabs(at.x() - xOf(in)) <= std::fabs(at.x() - xOf(end)) ? 1 : 2;
        mouseMoveEvent(event);
        return;
    }
    const int channel = lane(0).adjusted(0, -kMargin, 0, kMargin).contains(at) ? 0 :
        lane(1).adjusted(0, -kMargin, 0, kMargin).contains(at) ? 1 : -1;
    if (channel < 0)
        return;
    const QRectF area = lane(channel);
    // A handle under the press, else a new point there.
    for (size_t i = 0; i < points.size(); ++i)
    {
        const int level = channel == 0 ? points[i].left : points[i].right;
        const QPointF handle(xOf(points[i].mark), area.bottom() - area.height() * level / static_cast<double>(kFull));
        if (std::fabs(handle.x() - at.x()) <= kHandle + 2 && std::fabs(handle.y() - at.y()) <= kHandle + 2)
        {
            _point = static_cast<int>(i);
            _channel = channel;
            _original = points[i];
            return;
        }
    }
    if (points.size() >= kMaxPoints)
        return;
    fla::frame_sound::EnvelopePoint point;
    point.mark = sampleAt(at.x());
    point.left = fla::frame_sound::envelopeLevel(points, 0, point.mark);
    point.right = fla::frame_sound::envelopeLevel(points, 1, point.mark);
    const auto place = std::upper_bound(points.begin(), points.end(), point.mark,
        [](size_t mark, const fla::frame_sound::EnvelopePoint& p) { return mark < p.mark; });
    _point = static_cast<int>(place - points.begin());
    points.insert(place, point);
    _channel = channel;
    _adding = true;
    mouseMoveEvent(event);
}

void EnvelopeEditor::mouseMoveEvent(QMouseEvent* event)
{
    const QPointF at = event->position();
    size_t sample = sampleAt(at.x());
    if (!_bar && !(event->modifiers() & Qt::AltModifier))
    {
        double nearest = 4.0;
        for (size_t edge : {in, animationEnd(), playbackEnd()})
        {
            const double distance = std::abs(at.x() - xOf(edge));
            if (edge <= length() && distance <= nearest)
            {
                sample = edge;
                nearest = distance;
            }
        }
    }
    if (_point >= 0 && !_adding && at.x() == _press.x())
        sample = _original.mark;
    const double frame = _firstFrame + (double(sample) - in + 0.5) * _frameRate / PcmBuffer::kRate;
    const QString where = sample == animationEnd() ? "Animation end" :
        sample < in || sample > animationEnd() ? "Outside animation" :
        QString("Frame %1").arg(std::min(_animationEnd, int(std::floor(frame)) + 1));
    emit positionChanged(QString("%1    ·    Source %2 s").arg(where).arg(double(sample) / PcmBuffer::kRate, 0, 'f', 3));
    if (!(event->buttons() & Qt::LeftButton))
        return;
    if (_bar != 0)
    {
        if (_bar == 1)
            in = std::min(sample, (out > 0 ? out : length()) > 0 ? (out > 0 ? out : length()) - 1 : 0);
        else
            out = sample >= length() ? 0 : std::max(sample, in + 1);
        update();
        emit changed();
        return;
    }
    if (_point < 0 || _point >= static_cast<int>(points.size()))
        return;
    auto& point = points[static_cast<size_t>(_point)];
    // Along, between its neighbors; up and down, its channel's level.
    const size_t low = _point > 0 ? points[static_cast<size_t>(_point - 1)].mark : 0;
    const size_t high = _point + 1 < static_cast<int>(points.size()) ? points[static_cast<size_t>(_point + 1)].mark : length();
    point.mark = std::clamp(sample, low, std::max(low, high));
    const QRectF area = lane(_channel);
    const int level = static_cast<int>(std::lround(std::clamp((area.bottom() - at.y()) / area.height(), 0.0, 1.0) * kFull));
    if (!_adding && at.y() == _press.y())
    {
        point.left = _original.left;
        point.right = _original.right;
    }
    else
        point.setLevel(_channel, level, _linked);
    update();
    emit changed();
}

void EnvelopeEditor::mouseReleaseEvent(QMouseEvent* event)
{
    // Dragged well out of its lane, a point goes.
    if (_point >= 0 && _point < static_cast<int>(points.size()))
    {
        const QRectF area = lane(_channel).adjusted(0, -30, 0, 30);
        if (event->position().y() < area.top() || event->position().y() > area.bottom())
        {
            points.erase(points.begin() + _point);
            update();
            emit changed();
        }
    }
    _point = -1;
    _bar = 0;
}

EnvelopeDialog::EnvelopeDialog(std::shared_ptr<const PcmBuffer> sound, double frameRate,
    const std::vector<fla::frame_sound::EnvelopePoint>& points, size_t in, size_t out, int firstFrame,
    int animationEnd, int streamEnd, QWidget* parent)
    : QDialog(parent)
    , _sound(sound)
{
    setWindowTitle("Edit Envelope");
    QVBoxLayout* layout = new QVBoxLayout(this);
    _editor = new EnvelopeEditor(sound, frameRate, firstFrame, animationEnd, streamEnd, this);
    _editor->points = points;
    _editor->in = in;
    _editor->out = out;
    if (fla::frame_sound::sampleAtFrame(0, animationEnd - firstFrame, frameRate) < _editor->length() / 4)
        _editor->fitAnimation();

    auto* status = new QHBoxLayout();
    QString range = QString("Animation frames %1–%2").arg(firstFrame + 1).arg(animationEnd);
    if (streamEnd && streamEnd < animationEnd)
        range += QString("    ·    Stream ends after frame %1").arg(streamEnd);
    status->addWidget(new QLabel(range, this));
    status->addStretch();
    auto* position = new QLabel(this);
    status->addWidget(position);
    connect(_editor, &EnvelopeEditor::positionChanged, position, &QLabel::setText);
    layout->addLayout(status);
    layout->addWidget(_editor, 1);

    auto* channels = new QHBoxLayout();
    auto* linked = new QCheckBox("Sync L/R", this);
    linked->setChecked(true);
    linked->setToolTip("Adjust both levels at the edited point. Timing is always shared.");
    connect(linked, &QCheckBox::toggled, _editor, &EnvelopeEditor::setLinked);
    channels->addWidget(linked);
    for (int from : {0, 1})
    {
        auto* copy = new QPushButton(from == 0 ? "Copy L to R" : "Copy R to L", this);
        copy->setToolTip(from == 0 ? "Replace all right levels with the left levels" :
            "Replace all left levels with the right levels");
        connect(copy, &QPushButton::clicked, this, [this, from]() { _editor->copyChannel(from); });
        channels->addWidget(copy);
    }
    channels->addStretch();
    auto* fitAnimation = new QPushButton("Fit Animation", this);
    auto* fitSound = new QPushButton("Fit Sound", this);
    channels->addWidget(fitAnimation);
    channels->addWidget(fitSound);
    connect(fitAnimation, &QPushButton::clicked, _editor, &EnvelopeEditor::fitAnimation);
    connect(fitSound, &QPushButton::clicked, _editor, &EnvelopeEditor::fitSound);
    layout->addLayout(channels);
    auto* hint = new QLabel("Left above, right below. Click to add a point or drag it out of its lane to remove it. "
        "Points snap to the animation and trim edges. Hold Alt for free movement. Drag the green and red bars to trim.", this);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    QHBoxLayout* controls = new QHBoxLayout();
    QPushButton* play = new QPushButton("Play", this);
    QPushButton* stop = new QPushButton("Stop", this);
    QPushButton* zoomIn = new QPushButton("Zoom In", this);
    QPushButton* zoomOut = new QPushButton("Zoom Out", this);
    QPushButton* units = new QPushButton("Frames", this);
    units->setCheckable(true);
    units->setChecked(true);
    units->setToolTip("Measure the ruler in frames instead of seconds");
    QPushButton* clear = new QPushButton("Clear", this);
    clear->setToolTip("Full volume throughout, untrimmed");
    for (QPushButton* button : {play, stop, zoomIn, zoomOut, units, clear})
        controls->addWidget(button);
    controls->addStretch(1);
    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    controls->addWidget(buttons);
    layout->addLayout(controls);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(zoomIn, &QPushButton::clicked, this, [this]() { _editor->zoom(2.0); });
    connect(zoomOut, &QPushButton::clicked, this, [this]() { _editor->zoom(0.5); });
    connect(units, &QPushButton::toggled, _editor, &EnvelopeEditor::setShowFrames);
    connect(clear, &QPushButton::clicked, this, [this]() {
        _editor->points.clear();
        _editor->in = 0;
        _editor->out = 0;
        _editor->fitSound();
        _editor->update();
    });
    connect(play, &QPushButton::clicked, this, [this]() {
        if (!_sound)
            return;
        if (_voice >= 0)
            AudioEngine::instance().stop(_voice);
        // As the frame will play it: trimmed, through the envelope.
        auto envelope = std::make_shared<AudioEnvelope>();
        for (const auto& point : _editor->points)
            envelope->points.push_back({point.mark, point.left / 32768.0f, point.right / 32768.0f});
        const size_t end = _editor->out > 0 ? _editor->out : _sound->frames();
        _voice = AudioEngine::instance().play(_sound, _editor->in, end, 1, 1.0f,
            envelope->points.empty() ? nullptr : std::shared_ptr<const AudioEnvelope>(envelope));
    });
    connect(stop, &QPushButton::clicked, this, [this]() {
        if (_voice >= 0)
            AudioEngine::instance().stop(_voice);
        _voice = -1;
    });
    resize(860, 490);
}

EnvelopeDialog::~EnvelopeDialog()
{
    if (_voice >= 0)
        AudioEngine::instance().stop(_voice);
}
