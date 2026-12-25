#include "video_frames.h"

#include "movie_export.h"
#include "process.h"
#include "../data/video_instance.h"
#include "../edit/video_item.h"

#include <QCache>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QMutex>
#include <QMutexLocker>
#include <QSet>
#include <QTemporaryDir>
#include <QThread>

#include <algorithm>
#include <cstring>
#include <list>
#include <memory>

namespace VideoFrames {

namespace {

/// The decoded frames kept, in kilobytes, and how much of that one run of
/// decoding may fill.
constexpr int kCacheKilobytes = 768 * 1024;
constexpr qint64 kRunBytes = 128ll * 1024 * 1024;
constexpr int kLongestRun = 32;
/// How long one run of decoding may take before it is given up on.
constexpr int kDecodeTimeout = 20000;

/// One video file being decoded: the bytes it is, the copy of them on disk
/// that ffmpeg reads, and the run being decoded ahead of the playhead.
struct Source
{
    std::weak_ptr<const void> token;
    quint32 id = 0;
    QString path;
    int width = 0;
    int height = 0;
    double fps = 24.0;
    int frames = 0;
    /// Runs that could not be decoded, not tried again.
    QSet<int> failed;
    std::unique_ptr<Process> ahead;
    int aheadRun = -1;
};

struct State
{
    QMutex mutex;
    std::unique_ptr<QTemporaryDir> folder;
    std::list<Source> sources;
    quint32 nextId = 1;
    QCache<quint64, QImage> frames{kCacheKilobytes};
};

void shutDown();

State& state()
{
    static State* s = []() {
        // The copies on disk go when Phoenix does.
        qAddPostRoutine(shutDown);
        return new State;
    }();
    return *s;
}

quint64 keyOf(const Source& source, int index)
{
    return (static_cast<quint64>(source.id) << 32) | static_cast<quint32>(index);
}

void stopAhead(Source& source)
{
    if (!source.ahead)
        return;
    source.ahead->kill();
    source.ahead->waitForFinished(2000);
    source.ahead.reset();
    source.aheadRun = -1;
}

void drop(State& s, Source& source)
{
    stopAhead(source);
    for (int index = 0; index < source.frames; ++index)
        s.frames.remove(keyOf(source, index));
    QFile::remove(source.path);
}

/// The source for these bytes, their copy on disk made when first wanted.
Source* sourceFor(State& s, const fla::LazyBytes& data, const fla::Document::VideoInfo& video)
{
    const std::shared_ptr<const void> wanted = data.token().lock();
    Source* found = nullptr;
    for (auto it = s.sources.begin(); it != s.sources.end();)
    {
        const std::shared_ptr<const void> held = it->token.lock();
        if (!held)
        {
            // The document that held the video is gone, or the video is.
            drop(s, *it);
            it = s.sources.erase(it);
            continue;
        }
        if (held == wanted)
            found = &*it;
        ++it;
    }
    if (found)
        return found;

    if (!s.folder)
    {
        s.folder = std::make_unique<QTemporaryDir>(QDir::temp().filePath("phoenix-video-XXXXXX"));
        if (!s.folder->isValid())
        {
            s.folder.reset();
            return nullptr;
        }
    }
    Source source;
    source.token = data.token();
    source.id = s.nextId++;
    source.path = s.folder->filePath(QString("video%1.mp4").arg(source.id));
    source.width = video.width;
    source.height = video.height;
    source.fps = video.fps > 0.0 ? video.fps : 24.0;
    source.frames = video.frames;
    const std::vector<uint8_t>& bytes = data.get();
    QFile file(source.path);
    if (bytes.empty() || !file.open(QIODevice::WriteOnly) ||
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<qint64>(bytes.size())) !=
            static_cast<qint64>(bytes.size()))
    {
        file.close();
        QFile::remove(source.path);
        return nullptr;
    }
    file.close();
    s.sources.push_back(std::move(source));
    return &s.sources.back();
}

/// Cuts what ffmpeg wrote into frames and keeps them, from \a first on.
/// The number of whole frames there were.
int keep(State& s, const Source& source, int first, const QByteArray& raw)
{
    const qint64 frameBytes = static_cast<qint64>(source.width) * source.height * 4;
    if (frameBytes <= 0)
        return 0;
    const int count = static_cast<int>(raw.size() / frameBytes);
    for (int i = 0; i < count; ++i)
    {
        auto* image = new QImage(source.width, source.height, QImage::Format_RGB32);
        if (image->isNull())
        {
            delete image;
            return i;
        }
        std::memcpy(image->bits(), raw.constData() + i * frameBytes, static_cast<size_t>(frameBytes));
        s.frames.insert(keyOf(source, first + i), image, static_cast<int>(frameBytes / 1024) + 1);
    }
    return count;
}

Process* startRun(const QString& ffmpeg, const Source& source, int run, int length)
{
    Process* process = new Process;
    process->setProcessChannelMode(Process::SeparateChannels);
    process->start(ffmpeg, decodeArguments(source.path, source.fps, run * length, length));
    return process;
}

/// Waits for a run's decoding to end and keeps its frames. False when it
/// made none.
bool finishRun(State& s, Source& source, Process& process, int run, int length)
{
    // One decoded ahead may have finished already, its frames waiting.
    if (process.state() == Process::Starting && !process.waitForStarted(10000))
        return false;
    QByteArray raw;
    QElapsedTimer clock;
    clock.start();
    while (process.state() != Process::NotRunning && clock.elapsed() < kDecodeTimeout)
    {
        process.waitForFinished(50);
        raw += process.readAllStandardOutput();
    }
    if (process.state() != Process::NotRunning)
    {
        process.kill();
        process.waitForFinished(2000);
    }
    raw += process.readAllStandardOutput();
    return keep(s, source, run * length, raw) > 0;
}

void shutDown()
{
    clear();
    State& s = state();
    QMutexLocker lock(&s.mutex);
    s.folder.reset();
}

} // namespace

int runLength(int width, int height)
{
    const qint64 frameBytes = std::max<qint64>(1, static_cast<qint64>(width) * height * 4);
    return static_cast<int>(std::clamp<qint64>(kRunBytes / frameBytes, 2, kLongestRun));
}

QStringList decodeArguments(const QString& path, double fps, int first, int count)
{
    QStringList arguments{"-hide_banner", "-nostdin", "-loglevel", "error"};
    // Half a frame before the one wanted, so rounding never skips it; the
    // frames before the seek point are decoded and thrown away by ffmpeg.
    if (first > 0)
        arguments << "-ss" << QString::number((first - 0.5) / (fps > 0.0 ? fps : 24.0), 'f', 6);
    arguments << "-i" << path << "-an" << "-sn" << "-map" << "0:v:0" << "-frames:v" << QString::number(count)
              << "-fps_mode" << "passthrough" << "-f" << "rawvideo" << "-pix_fmt" << "bgra" << "-";
    return arguments;
}

QImage frame(const fla::Document& document, const fla::Document::VideoInfo& video, int index)
{
#ifdef PHOENIX_WEB
    Q_UNUSED(document);
    Q_UNUSED(video);
    Q_UNUSED(index);
    return QImage();
#else
    if (index < 0 || index >= video.frames || video.width <= 0 || video.height <= 0)
        return QImage();
    const fla::LazyBytes* data = fla::video::dataOf(document, video);
    if (!data)
        return QImage();

    State& s = state();
    QMutexLocker lock(&s.mutex);
    Source* source = sourceFor(s, *data, video);
    if (!source)
        return QImage();
    const int length = runLength(source->width, source->height);
    const int run = index / length;
    const QString ffmpeg = MovieExport::ffmpegPath();
    if (ffmpeg.isEmpty())
        return QImage();
    // Past the middle of its run, the playhead will want the next one:
    // it is decoded meanwhile, on the thread the stage draws on.
    const auto decodeAhead = [&]() {
        const bool mainThread =
            QCoreApplication::instance() && QThread::currentThread() == QCoreApplication::instance()->thread();
        const int next = run + 1;
        if (!mainThread || index % length < length / 2 || next * length >= source->frames ||
            (source->ahead && source->aheadRun == next) || source->failed.contains(next) ||
            s.frames.contains(keyOf(*source, next * length)))
            return;
        stopAhead(*source);
        source->ahead.reset(startRun(ffmpeg, *source, next, length));
        source->aheadRun = next;
    };
    if (const QImage* kept = s.frames.object(keyOf(*source, index)))
    {
        const QImage picture = *kept;
        decodeAhead();
        return picture;
    }
    if (source->failed.contains(run))
        return QImage();

    // The run decoding ahead is the one wanted: wait for it. Otherwise it
    // is no use any more.
    bool decoded = false;
    if (source->ahead && source->aheadRun == run)
    {
        std::unique_ptr<Process> process = std::move(source->ahead);
        source->aheadRun = -1;
        decoded = finishRun(s, *source, *process, run, length);
    }
    else
    {
        stopAhead(*source);
        std::unique_ptr<Process> process(startRun(ffmpeg, *source, run, length));
        decoded = finishRun(s, *source, *process, run, length);
    }
    if (!decoded)
    {
        source->failed.insert(run);
        return QImage();
    }

    const QImage* kept = s.frames.object(keyOf(*source, index));
    const QImage picture = kept ? *kept : QImage();
    decodeAhead();
    return picture;
#endif
}

QImage shown(const fla::Document& document, const fla::VideoInstance& instance, int at)
{
    const fla::Document::VideoInfo* video = fla::video::find(document, instance.libraryItemName);
    if (!video)
        return QImage();
    const int index = fla::video::shownFrame(*video, instance, at);
    return index < 0 ? QImage() : frame(document, *video, index);
}

void clear()
{
    State& s = state();
    QMutexLocker lock(&s.mutex);
    for (Source& source : s.sources)
        drop(s, source);
    s.sources.clear();
    s.frames.clear();
}

} // namespace VideoFrames
