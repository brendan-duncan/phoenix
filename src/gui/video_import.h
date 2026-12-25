#pragma once

#include <QString>
#include <QStringList>

class QWidget;

/// Bringing a video in, to animate over or as part of the movie: ffmpeg
/// turns it into one video at the document's frame rate, which goes in the
/// library and plays on a layer (edit/video_item.h), and its sound into a
/// WAV. Or, as a still for each frame, for a keyframe apiece.
namespace VideoImport {

/// Whether a file is a video Import Video takes, by its extension.
bool isVideo(const QString& path);

/// The file filter for the Open dialog.
QString fileFilter();

struct Result
{
    /// The stills, in order, one per frame.
    QStringList frames;
    /// The sound as 16-bit WAV, or empty when there is none or it was not
    /// asked for.
    QString audio;
};

/// Runs \a ffmpeg on \a video into \a folder: JPEG stills at \a frameRate,
/// no wider than \a maxWidth (0 for the video's own size), and with
/// \a withAudio its sound. Shows progress over \a parent and can be
/// cancelled; false with \a error empty when it was.
bool extract(const QString& ffmpeg, const QString& video, const QString& folder, double frameRate, int maxWidth,
    bool withAudio, QWidget* parent, Result& result, QString& error);

struct Encoded
{
    /// The video file made, an MP4 with a frame for each document frame.
    QString path;
    int width = 0;
    int height = 0;
    int frames = 0;
    /// The sound as 16-bit WAV, or empty when there is none or it was not
    /// asked for.
    QString audio;
};

/// Runs \a ffmpeg on \a video into \a folder: one video at \a frameRate, no
/// wider than \a maxWidth (0 for the video's own size), and with
/// \a withAudio its sound. Shows progress over \a parent and can be
/// cancelled; false with \a error empty when it was.
bool encode(const QString& ffmpeg, const QString& video, const QString& folder, double frameRate, int maxWidth,
    bool withAudio, QWidget* parent, Encoded& result, QString& error);

} // namespace VideoImport
