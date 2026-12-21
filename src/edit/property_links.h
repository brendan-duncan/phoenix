#pragma once

#include "behaviors.h"

namespace fla {
class Timeline;
namespace links {

// The source is a unique layer and either a transform channel or the
// numbered occurrence of a stack entry and its setting. Graph sources
// address a node by its stable id in occurrence.
struct Source
{
    std::string layer, stack, type, property;
    int occurrence = 0;
    double factor = 1, bias = 0;
    int delay = 0;
    std::string encode() const;
    bool decode(const std::string& encoded);
};

const Timeline* timelineOf(const DOMElement& element);
std::vector<Source> sources(const Timeline& timeline, int frame);
bool sample(const Timeline& timeline, const Source& source, int frame, double& value, std::string& error);
std::vector<behaviors::Applied> resolve(const DOMElement& owner, std::vector<behaviors::Applied> list,
    int frame, std::string* problem = nullptr);
} // namespace links
} // namespace fla
