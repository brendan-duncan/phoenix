#pragma once

#include "command.h"

#include "../data/document.h"

#include <cstdint>
#include <string>
#include <vector>

namespace fla {

class Element;
class Frame;
class VideoInstance;

/// Library videos Phoenix plays. One is a DOMVideoItem as FLA files keep
/// them, with two attributes of Phoenix's own: phoenixVideo names the video
/// file under bin (an MP4 made on import, at a steady frame rate), and
/// phoenixVideoFrames says how many frames it has. Another FLA editor shows
/// the item and its placements without the pictures. Nothing here decodes
/// video; the stage asks for a frame's picture by its number.
namespace video {

/// The attributes that mark a video Phoenix plays.
extern const char* const kDataAttribute;
extern const char* const kFramesAttribute;

/// A video for the library, already encoded.
struct Item
{
    std::string name;
    std::string sourcePath;
    int width = 0;
    int height = 0;
    double fps = 24.0;
    int frames = 0;
    /// The video file's bytes.
    std::vector<uint8_t> data;
};

/// The library video called \a name, or null.
const Document::VideoInfo* find(const Document& document, const std::string& name);

/// The video file's bytes, or null when the item is not one Phoenix plays
/// or its file is gone.
const LazyBytes* dataOf(const Document& document, const Document::VideoInfo& video);

/// The frame of its video \a instance shows at frame \a at of its
/// timeline, counting both from 0. A video plays from where it was placed:
/// keyframes that follow one another on its layer, each holding the same
/// video, are one placement, so adding a keyframe part way does not start
/// the video again. Not held to the video's length.
int frameOf(const VideoInstance& instance, int at);

/// The same, held to the frames \a video has: past its end it shows its
/// last frame. -1 when the video has no frames to show.
int shownFrame(const Document::VideoInfo& video, const VideoInstance& instance, int at);

/// A new instance of \a video for \a parent, its frame the video's size.
VideoInstance* newInstance(const Document::VideoInfo& video, Frame* parent);

/// The first video instance among \a frame's elements, or null.
VideoInstance* instanceOn(const Frame& frame);

} // namespace video

/// Adds a video to the library: its item and its file under bin.
class AddVideoCommand : public Command
{
public:
    AddVideoCommand(Document* document, video::Item item, const std::string& name);
    void redo() override;
    void undo() override;
    std::string name() const override { return _name; }

    /// The library item as it goes in; its name is the one free in the
    /// library.
    const Document::VideoInfo& video() const { return _info; }

private:
    Document* _document;
    std::string _name;
    std::string _xml;
    Document::VideoInfo _info;
    LazyBytes _data;
};

} // namespace fla
