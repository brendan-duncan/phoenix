#pragma once

#include "element.h"
#include <string>

namespace fla {

/// A library video placed on the stage (DOMVideoInstance). It plays in step
/// with its timeline: each frame it stays on shows the video's next frame
/// (see edit/video_item.h). Its frame, the box the picture fills, runs from
/// its origin to frameRight by frameBottom, in twentieths of a pixel.
class VideoInstance : public Element
{
public:
    std::string libraryItemName;
    int frameRight = 0;
    int frameBottom = 0;

    VideoInstance(DOMElement* parent)
        : Element(parent)
    {}

    /// The frame's size in pixels.
    double width() const { return frameRight / 20.0; }
    double height() const { return frameBottom / 20.0; }

    Element::Type elementType() const override { return Element::Type::Video; }

    std::string domTypeName() const override { return "VideoInstance"; }

    DOMType domType() const override { return DOMType::VideoInstance; }

    static DOMType staticDomType() { return DOMType::VideoInstance; }
};

} // namespace fla
