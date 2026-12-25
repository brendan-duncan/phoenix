#include "video_import.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include "process.h"
#include <QProgressDialog>
#include <QRegularExpression>
#include <QThread>
#include <algorithm>

namespace VideoImport {

namespace {

const QStringList kVideoSuffixes = {"mp4", "mov", "m4v", "avi", "mkv", "webm", "flv", "wmv", "mpg", "mpeg"};

/// Runs ffmpeg with \a arguments, keeping the dialog up to date from how far
/// into the video it has got. False when it failed or was cancelled.
bool runFfmpeg(const QString& ffmpeg, const QStringList& arguments, QProgressDialog& progress,
    const QString& label, QString& error, QString* start = nullptr, int* frames = nullptr)
{
    progress.setLabelText(label);
    progress.setValue(0);
    Process process;
    process.setProcessChannelMode(Process::SeparateChannels);
    process.start(ffmpeg, arguments);
    if (!process.waitForStarted(10000))
    {
        error = QString("Could not start %1.").arg(QDir::toNativeSeparators(ffmpeg));
        return false;
    }

    // ffmpeg reports the video's length, then how far it has got, on its
    // error output.
    static const QRegularExpression durationPattern("Duration: (\\d+):(\\d+):(\\d+(?:\\.\\d+)?)");
    static const QRegularExpression timePattern("time=(\\d+):(\\d+):(\\d+(?:\\.\\d+)?)");
    const auto seconds = [](const QRegularExpressionMatch& match) {
        return match.captured(1).toDouble() * 3600.0 + match.captured(2).toDouble() * 60.0 + match.captured(3).toDouble();
    };
    double duration = 0.0;
    QString log;
    // What a caller wants of the log: its start, where ffmpeg describes what
    // it reads and writes, and the last count of frames written.
    static const QRegularExpression framePattern("frame=\\s*(\\d+)");
    // A count cut in two by the end of a read is whole with the next one.
    QString carried;
    const auto note = [&](const QString& chunk) {
        if (start && start->size() < 40000)
            *start += chunk;
        if (frames)
        {
            const QString text = carried + chunk;
            QRegularExpressionMatchIterator counts = framePattern.globalMatch(text);
            while (counts.hasNext())
                *frames = counts.next().captured(1).toInt();
            carried = text.right(40);
        }
    };
    while (!process.waitForFinished(100))
    {
        if (process.state() == Process::NotRunning)
            break;
        const QString chunk = QString::fromUtf8(process.readAllStandardError());
        log += chunk;
        note(chunk);
        if (log.size() > 20000)
            log = log.right(20000);
        if (duration <= 0.0)
        {
            const QRegularExpressionMatch match = durationPattern.match(log);
            if (match.hasMatch())
                duration = seconds(match);
        }
        QRegularExpressionMatchIterator times = timePattern.globalMatch(chunk);
        double at = -1.0;
        while (times.hasNext())
            at = seconds(times.next());
        if (duration > 0.0 && at >= 0.0)
            progress.setValue(static_cast<int>(std::min(1.0, at / duration) * 1000.0));
        QApplication::processEvents();
        if (progress.wasCanceled())
        {
            process.kill();
            process.waitForFinished(5000);
            error.clear();
            return false;
        }
    }
    const QString rest = QString::fromUtf8(process.readAllStandardError());
    log += rest;
    note(rest);
    if (process.exitStatus() != Process::NormalExit || process.exitCode() != 0)
    {
        error = QString("ffmpeg could not read the video.\n\n%1").arg(log.right(1500).trimmed());
        return false;
    }
    progress.setValue(1000);
    return true;
}

} // namespace

bool isVideo(const QString& path)
{
    return kVideoSuffixes.contains(QFileInfo(path).suffix().toLower());
}

QString fileFilter()
{
    QStringList patterns;
    for (const QString& suffix : kVideoSuffixes)
        patterns << "*." + suffix;
    return QString("Videos (%1);;All files (*)").arg(patterns.join(' '));
}

bool extract(const QString& ffmpeg, const QString& video, const QString& folder, double frameRate, int maxWidth,
    bool withAudio, QWidget* parent, Result& result, QString& error)
{
    result = Result();
    QProgressDialog progress("Reading the video...", "Cancel", 0, 1000, parent);
    progress.setWindowTitle("Import Video");
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);

    // Stills at the document's rate, shrunk to fit when the video is wider
    // than asked, never grown.
    QString filter = QString("fps=%1").arg(frameRate, 0, 'f', 3);
    if (maxWidth > 0)
        filter += QString(",scale='min(%1,iw)':-2").arg(maxWidth);
    const QString pattern = QDir(folder).filePath("frame%05d.jpg");
    if (!runFfmpeg(ffmpeg, {"-hide_banner", "-y", "-i", video, "-an", "-vf", filter, "-q:v", "3", pattern},
            progress, "Reading the video's frames...", error))
        return false;
    for (const QFileInfo& still : QDir(folder).entryInfoList({"frame*.jpg"}, QDir::Files, QDir::Name))
        result.frames << still.absoluteFilePath();
    if (result.frames.isEmpty())
    {
        error = "ffmpeg found no frames in the video.";
        return false;
    }

    if (withAudio)
    {
        // A video with no sound is not an error; it just has none.
        const QString wav = QDir(folder).filePath("audio.wav");
        QString audioError;
        if (runFfmpeg(ffmpeg, {"-hide_banner", "-y", "-i", video, "-vn", "-ac", "2", "-ar", "44100",
                "-c:a", "pcm_s16le", wav}, progress, "Reading the video's sound...", audioError) &&
            QFileInfo(wav).size() > 44)
            result.audio = wav;
        else if (progress.wasCanceled())
            return false;
    }
    return true;
}

bool encode(const QString& ffmpeg, const QString& video, const QString& folder, double frameRate, int maxWidth,
    bool withAudio, QWidget* parent, Encoded& result, QString& error)
{
    result = Encoded();
    QProgressDialog progress("Reading the video...", "Cancel", 0, 1000, parent);
    progress.setWindowTitle("Import Video");
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);

    // One video at the document's rate, a frame for each of its frames,
    // with even sides as the encoder needs; shrunk to fit when wider than
    // asked, never grown. A key picture twice a second keeps any frame
    // quick to reach.
    QString filter = QString("fps=%1,").arg(frameRate, 0, 'f', 3);
    filter += maxWidth > 0 ? QString("scale='trunc(min(%1,iw)/2)*2':-2").arg(maxWidth)
                           : QString("scale='trunc(iw/2)*2':'trunc(ih/2)*2'");
    const QString path = QDir(folder).filePath("video.mp4");
    QString start;
    int frames = 0;
    if (!runFfmpeg(ffmpeg, {"-hide_banner", "-y", "-i", video, "-an", "-sn", "-map", "0:v:0", "-vf", filter,
                "-c:v", "libx264", "-preset", "medium", "-crf", "18", "-g",
                QString::number(std::max(1, static_cast<int>(frameRate / 2.0 + 0.5))), "-bf", "0", "-pix_fmt", "yuv420p",
                "-movflags", "+faststart", path},
            progress, "Reading the video's frames...", error, &start, &frames))
        return false;
    // Its size, as ffmpeg says of what it wrote.
    static const QRegularExpression sizePattern("Video:[^\\n]*?[ ,](\\d{1,5})x(\\d{1,5})[ ,\\[]");
    const int output = start.indexOf("Output #0");
    const QRegularExpressionMatch size = sizePattern.match(start, std::max(output, 0));
    if (output < 0 || !size.hasMatch() || frames <= 0 || QFileInfo(path).size() <= 0)
    {
        error = "ffmpeg found no frames in the video.";
        return false;
    }
    result.path = path;
    result.width = size.captured(1).toInt();
    result.height = size.captured(2).toInt();
    result.frames = frames;

    if (withAudio)
    {
        // A video with no sound is not an error; it just has none.
        const QString wav = QDir(folder).filePath("audio.wav");
        QString audioError;
        if (runFfmpeg(ffmpeg, {"-hide_banner", "-y", "-i", video, "-vn", "-ac", "2", "-ar", "44100",
                "-c:a", "pcm_s16le", wav}, progress, "Reading the video's sound...", audioError) &&
            QFileInfo(wav).size() > 44)
            result.audio = wav;
        else if (progress.wasCanceled())
            return false;
    }
    return true;
}

} // namespace VideoImport
