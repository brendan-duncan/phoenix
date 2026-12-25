#include "video_item.h"

#include "library_media.h"
#include "../data/frame.h"
#include "../data/group.h"
#include "../data/layer.h"
#include "../data/video_instance.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>

namespace fla {

namespace video {

const char* const kDataAttribute = "phoenixVideo";
const char* const kFramesAttribute = "phoenixVideoFrames";

namespace {

std::string escaped(const std::string& text)
{
    std::string out;
    for (const char c : text)
    {
        switch (c)
        {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default: out += c; break;
        }
    }
    return out;
}

std::string number(double value)
{
    char buffer[48];
    std::snprintf(buffer, sizeof(buffer), "%.6g", value);
    return buffer;
}

/// Whether \a element is, or as a group holds, an instance of \a name.
bool holds(const Element* element, const std::string& name)
{
    if (!element)
        return false;
    if (element->elementType() == Element::Type::Video)
        return static_cast<const VideoInstance*>(element)->libraryItemName == name;
    if (element->elementType() == Element::Type::Group)
    {
        for (const Element* member : static_cast<const Group*>(element)->members)
            if (holds(member, name))
                return true;
    }
    return false;
}

VideoInstance* instanceIn(Element* element)
{
    if (!element)
        return nullptr;
    if (element->elementType() == Element::Type::Video)
        return static_cast<VideoInstance*>(element);
    if (element->elementType() == Element::Type::Group)
    {
        for (Element* member : static_cast<Group*>(element)->members)
            if (VideoInstance* found = instanceIn(member))
                return found;
    }
    return nullptr;
}

} // namespace

const Document::VideoInfo* find(const Document& document, const std::string& name)
{
    for (const Document::VideoInfo& video : document.videos)
        if (video.name == name)
            return &video;
    return nullptr;
}

const LazyBytes* dataOf(const Document& document, const Document::VideoInfo& video)
{
    if (video.dataPath.empty())
        return nullptr;
    for (const auto& file : document.extraFiles)
        if (file.first == video.dataPath)
            return file.second.empty() ? nullptr : &file.second;
    return nullptr;
}

int frameOf(const VideoInstance& instance, int at)
{
    const Frame* key = instance.findAncestorOfType<Frame>();
    if (!key)
        return std::max(0, at);
    int start = key->index;
    if (const Layer* layer = dynamic_cast<const Layer*>(key->parent))
    {
        // Back over the keyframes that end where this placement starts and
        // hold the same video.
        for (bool found = true; found;)
        {
            found = false;
            for (const Frame* earlier : layer->frames)
            {
                if (!earlier || earlier->index >= start || earlier->index + std::max(earlier->duration, 1) != start)
                    continue;
                if (!std::any_of(earlier->elements.begin(), earlier->elements.end(),
                        [&instance](const Element* element) { return holds(element, instance.libraryItemName); }))
                    continue;
                start = earlier->index;
                found = true;
                break;
            }
        }
    }
    return std::max(0, at - start);
}

int shownFrame(const Document::VideoInfo& video, const VideoInstance& instance, int at)
{
    if (video.frames <= 0)
        return -1;
    return std::min(frameOf(instance, at), video.frames - 1);
}

VideoInstance* newInstance(const Document::VideoInfo& video, Frame* parent)
{
    VideoInstance* instance = new VideoInstance(parent);
    instance->libraryItemName = video.name;
    instance->frameRight = std::max(video.width, 1) * 20;
    instance->frameBottom = std::max(video.height, 1) * 20;
    instance->localBounds = Rect(Point(0.0, 0.0), Point(instance->width(), instance->height()));
    instance->bounds = instance->localBounds;
    return instance;
}

VideoInstance* instanceOn(const Frame& frame)
{
    for (Element* element : frame.elements)
        if (VideoInstance* found = instanceIn(element))
            return found;
    return nullptr;
}

} // namespace video

AddVideoCommand::AddVideoCommand(Document* document, video::Item item, const std::string& name)
    : _document(document)
    , _name(name)
{
    if (!document || item.data.empty())
        return;
    _info.name = media::freeName(*document, item.name);
    _info.width = item.width;
    _info.height = item.height;
    _info.fps = item.fps;
    _info.source = item.sourcePath;
    _info.frames = item.frames;
    // The data name the FLA's own media use, as a video file.
    std::string data = media::newDataName(*document);
    const size_t dot = data.find_last_of('.');
    data = (dot == std::string::npos ? data : data.substr(0, dot)) + ".mp4";
    _info.dataPath = "bin/" + data;
    const double length = item.fps > 0.0 ? item.frames / item.fps : 0.0;
    _xml = "<DOMVideoItem name=\"" + video::escaped(_info.name) + "\" itemID=\"" + media::newItemId() +
        "\" sourceExternalFilepath=\"" + video::escaped(item.sourcePath) + "\" sourceLastImported=\"" +
        std::to_string(static_cast<long long>(std::time(nullptr))) + "\" videoType=\"h264 media\" fps=\"" +
        video::number(item.fps) + "\" width=\"" + std::to_string(item.width) + "\" height=\"" +
        std::to_string(item.height) + "\" length=\"" + video::number(length) + "\" " + video::kDataAttribute + "=\"" +
        video::escaped(data) + "\" " + video::kFramesAttribute + "=\"" + std::to_string(item.frames) + "\"/>";
    _data = LazyBytes(std::move(item.data));
}

void AddVideoCommand::redo()
{
    if (!_document || _xml.empty())
        return;
    _document->extraMedia.push_back(_xml);
    _document->videos.push_back(_info);
    _document->extraFiles.emplace_back(_info.dataPath, _data);
}

void AddVideoCommand::undo()
{
    if (!_document || _xml.empty())
        return;
    auto& media = _document->extraMedia;
    media.erase(std::remove(media.begin(), media.end(), _xml), media.end());
    auto& videos = _document->videos;
    videos.erase(std::remove_if(videos.begin(), videos.end(),
        [this](const Document::VideoInfo& video) { return video.name == _info.name; }), videos.end());
    auto& files = _document->extraFiles;
    files.erase(std::remove_if(files.begin(), files.end(),
        [this](const std::pair<std::string, LazyBytes>& file) { return file.first == _info.dataPath; }), files.end());
}

} // namespace fla
