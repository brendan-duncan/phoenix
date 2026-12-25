#include "session.h"

#include "model.h"

#include "../data/document.h"
#include "../data/fla_document.h"
#include "../data/frame.h"
#include "../data/layer.h"
#include "../edit/command_stack.h"

#include <algorithm>
#include <cmath>

namespace jsfl {

Session::Session(Host& host, std::string undoName)
    : _host(host)
    , _undoName(std::move(undoName))
{
}

Session::~Session()
{
    finish();
    // Also when detached: another session may be made where this one was.
    forgetShapes(*this);
}

void Session::finish()
{
    if (_finished)
        return;
    _finished = true;
    closeSteps();
    showFrameSelections();
    forgetShapes(*this);
    _host.refresh();
}

void Session::settle()
{
    closeSteps();
    showFrameSelections();
    for (auto& [document, state] : _documents)
    {
        state.reachableValid = false;
        state.reachable.clear();
        // The person may pick other frames and layers before the next call.
        state.frames.clear();
        state.layers.clear();
    }
    forgetShapes(*this);
    _host.refresh();
}

fla::Transform Session::placement(fla::FLADocument* document, const fla::Frame* frame) const
{
    const auto* layer = _atPointer && frame ? dynamic_cast<const fla::Layer*>(frame->parent) : nullptr;
    return layer ? _host.layerPlacement(document, layer) : fla::Transform();
}

fla::Transform Session::toLayer(fla::FLADocument* document, const fla::Frame* frame) const
{
    const fla::Transform t = placement(document, frame);
    if (t.m11 == 1.0 && t.m12 == 0.0 && t.m21 == 0.0 && t.m22 == 1.0 && t.tx == 0.0 && t.ty == 0.0)
        return t;
    const double area = t.m11 * t.m22 - t.m12 * t.m21;
    if (!(std::fabs(area) > 1e-12))
        throw Error("The layer is out of sight on this frame. Go to a frame it shows on to draw on it.");
    return fla::Transform(t.m22 / area, -t.m12 / area, -t.m21 / area, t.m11 / area, (t.m21 * t.ty - t.m22 * t.tx) / area,
        (t.m12 * t.tx - t.m11 * t.ty) / area);
}

void Session::showFrameSelections()
{
    for (auto& [document, state] : _documents)
    {
        auto* open = const_cast<fla::FLADocument*>(document);
        if (!isOpen(open))
            continue;
        const auto found = state.frames.find(_host.editedTimeline(open));
        if (found == state.frames.end())
            continue;
        // Only frames the script chose: one it only read stays as it was.
        const std::vector<FrameRange> shown = _host.selectedFrames(open);
        const auto same = [](const FrameRange& a, const FrameRange& b) {
            return a.layer == b.layer && a.first == b.first && a.last == b.last;
        };
        if (!std::equal(shown.begin(), shown.end(), found->second.begin(), found->second.end(), same))
            _host.setSelectedFrames(open, found->second);
    }
}

bool Session::isOpen(const fla::FLADocument* document) const
{
    if (!document)
        return false;
    const std::vector<fla::FLADocument*> open = _host.documents();
    return std::find(open.begin(), open.end(), document) != open.end() && document->document;
}

fla::Document& Session::data(fla::FLADocument* document) const
{
    if (!isOpen(document))
        throw Error("This document has been closed.");
    return *document->document;
}

void Session::beforeSwitch()
{
    closeSteps();
}

void Session::forget(const fla::FLADocument* document)
{
    _documents.erase(document);
}

void Session::closeSteps()
{
    for (auto& [document, state] : _documents)
    {
        if (!state.stepOpen)
            continue;
        state.stepOpen = false;
        auto* open = const_cast<fla::FLADocument*>(document);
        if (!isOpen(open))
            continue;
        fla::CommandStack& history = _host.history(open);
        if (history.isInMacro())
        {
            history.endMacro();
            history.breakMergeChain();
        }
    }
}

Session::DocumentState& Session::state(fla::FLADocument* document)
{
    return _documents[document];
}

void Session::checkWritable(fla::FLADocument* document)
{
    data(document);
    if (_host.readOnly(document))
        throw Error("This document is read-only: it came from a newer Phoenix. Save a copy to change it.");
}

void Session::beginStep(fla::FLADocument* document)
{
    checkWritable(document);
    DocumentState& here = state(document);
    if (!here.stepOpen)
    {
        _host.history(document).beginMacro(_undoName);
        here.stepOpen = true;
    }
}

void Session::push(fla::FLADocument* document, fla::CommandPtr command, bool structural)
{
    beginStep(document);
    _host.history(document).push(std::move(command));
    if (structural)
        state(document).reachableValid = false;
    _host.changed(document);
}

bool Session::alive(fla::FLADocument* document, const fla::DOMElement* object)
{
    if (!object || !isOpen(document))
        return false;
    DocumentState& here = state(document);
    if (!here.reachableValid)
    {
        here.reachable = document->document->reachable();
        here.reachableValid = true;
    }
    return here.reachable.count(object) > 0;
}

void Session::invalidate(fla::FLADocument* document)
{
    state(document).reachableValid = false;
    _host.changed(document);
}

std::vector<std::string>& Session::librarySelection(fla::FLADocument* document)
{
    return state(document).librarySelection;
}

std::vector<FrameRange>& Session::frameSelection(fla::FLADocument* document, const fla::Timeline* timeline)
{
    DocumentState& here = state(document);
    auto found = here.frames.find(timeline);
    if (found == here.frames.end())
    {
        std::vector<FrameRange> initial;
        if (timeline == _host.editedTimeline(document))
            initial = _host.selectedFrames(document);
        found = here.frames.emplace(timeline, initial).first;
    }
    return found->second;
}

std::vector<int>& Session::layerSelection(fla::FLADocument* document, const fla::Timeline* timeline)
{
    DocumentState& here = state(document);
    auto found = here.layers.find(timeline);
    if (found == here.layers.end())
    {
        std::vector<int> initial;
        if (timeline == _host.editedTimeline(document))
            initial.push_back(_host.currentLayer(document));
        found = here.layers.emplace(timeline, initial).first;
    }
    return found->second;
}

} // namespace jsfl
