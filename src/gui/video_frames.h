#pragma once

#include "../data/document.h"

#include <QImage>
#include <QString>

namespace fla {
class VideoInstance;
}

/// The pictures of library videos' frames, for the stage and for exports.
/// A video is a file inside the document (edit/video_item.h); the ffmpeg
/// that ships with Phoenix decodes it a run of frames at a time, as they
/// are first asked for, and the frames decoded are kept, the least recently
/// shown let go as memory fills. Playing forward, the next run is decoded
/// while the current one shows.
///
/// Where there is no ffmpeg (the web editor, a build that lost its copy), no
/// frame can be had and the stage draws the video as an empty frame.
namespace VideoFrames {

/// Frame \a index, from 0, of \a video in \a document; null when the video
/// is not one Phoenix plays, the frame is past its end, or it could not be
/// decoded.
QImage frame(const fla::Document& document, const fla::Document::VideoInfo& video, int index);

/// The picture \a instance shows at frame \a at of its timeline, from 0;
/// null as frame() is.
QImage shown(const fla::Document& document, const fla::VideoInstance& instance, int at);

/// Lets go of every decoded frame and stops any decoding under way, as
/// when ffmpeg's path changes or memory is wanted back.
void clear();

/// How many frames go in one run of decoding for a video of this size.
int runLength(int width, int height);

/// The arguments ffmpeg decodes frames \a first to \a first + \a count - 1
/// of the video file \a path with, written raw to its output, four bytes a
/// pixel.
QStringList decodeArguments(const QString& path, double fps, int first, int count);

} // namespace VideoFrames
