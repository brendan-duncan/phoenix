#include "draw_placement.h"

#include "phoenix_view.h"

#include "../data/frame.h"
#include "../data/shape.h"
#include "../edit/command_stack.h"
#include "../edit/drawing_style.h"
#include "../edit/element_commands.h"
#include "../edit/selection.h"
#include "../edit/shape_merge.h"
#include "../edit/property_command.h"

#include <memory>

namespace {

/// Every shape below \a addition that it overlaps, nearest first.
///
/// Only shapes below count. A drawing joins the artwork it was laid over, never
/// something stacked on top of it, so the search starts at the addition's own
/// place in the z-order and works down.
///
/// Bounds come from the view rather than from the shape's own `localBounds`,
/// which is recorded when a shape is built and not kept up to date through a
/// merge. The view computes them from the geometry, in document space, so a
/// shape that has been dragged is measured where it actually sits.
std::vector<fla::Shape*> shapesUnder(PhoenixView& view, fla::Frame& frame,
    fla::Shape& addition)
{
    std::vector<fla::Shape*> found;

    const QRectF additionBounds = view.elementBounds(&addition);
    if (!additionBounds.isValid())
        return found;

    size_t additionIndex = frame.elements.size();
    for (size_t i = 0; i < frame.elements.size(); ++i)
    {
        if (frame.elements[i] == &addition)
        {
            additionIndex = i;
            break;
        }
    }

    for (size_t i = additionIndex; i > 0; --i)
    {
        fla::Element* element = frame.elements[i - 1];
        if (!element || element->elementType() != fla::Element::Type::Shape)
            continue;

        fla::Shape* candidate = static_cast<fla::Shape*>(element);

        // A drawing object never takes part in a merge, in either direction;
        // nor does artwork outside a group being edited.
        if (!fla::isMergeArtwork(*candidate) || view.outsideGroup(candidate))
            continue;

        const QRectF candidateBounds = view.elementBounds(candidate);
        if (candidateBounds.isValid() && candidateBounds.intersects(additionBounds))
            found.push_back(candidate);
    }

    return found;
}

/// Brings a shape's transform down into its points, on the history: cutting
/// and merging read the points as they are.
void bake(fla::CommandStack& commandStack, fla::Shape& shape)
{
    if (fla::BakeTransformCommand::needed(shape))
        commandStack.push(fla::CommandPtr(new fla::BakeTransformCommand(&shape)));
}

} // namespace

void placeDrawnElement(PhoenixView& view, fla::CommandStack& commandStack,
    fla::Selection& selection, fla::Frame* frame, fla::Element* element,
    const QString& gestureName, bool objectDrawing, bool keepStrokes)
{
    fla::MergeOptions options;
    options.keepStrokes = keepStrokes;

    if (!frame || !element)
    {
        delete element;
        return;
    }

    // A gradient or bitmap fill goes over the drawing now it has its shape.
    fla::DrawingStyle::fitFills(*element);

    // Anything still waiting from a previous drawing is committed first, so it
    // merges into the artwork that was under it rather than into the drawing
    // about to be added above it.
    view.settleSelection();

    const std::string name = gestureName.toStdString();

    // Adding the drawing and cutting what it covers are one action to undo, so
    // they go on the history together, along with the keyframe the drawing
    // creates when the playhead is on a plain frame of the span.
    commandStack.beginMacro(name);
    frame = view.keyframeForDrawing(frame);
    if (!frame)
    {
        commandStack.endMacro();
        delete element;
        return;
    }

    // Object Drawing mode keeps the shape to itself, and the file records
    // that on the shape, so loading it back keeps it that way.
    if (objectDrawing && element->elementType() == fla::Element::Type::Shape)
        static_cast<fla::Shape*>(element)->isDrawingObject = true;

    commandStack.push(fla::CommandPtr(new fla::AddElementCommand(
        frame, element, name, &selection)));

    // The element is in the frame now, so it can be measured against what it
    // landed on.
    view.clearCaches();

    fla::Shape* addition = nullptr;
    std::vector<UncutShape> uncut;
    if (element->elementType() == fla::Element::Type::Shape &&
        fla::isMergeArtwork(*static_cast<fla::Shape*>(element)))
    {
        addition = static_cast<fla::Shape*>(element);

        // Drawing over artwork destroys what was under it, there and then. The
        // drawing sits exactly over the hole it just made, so nothing looks
        // different until it is moved -- and then the hole is simply uncovered
        // rather than appearing out of nowhere.
        for (fla::Shape* target : shapesUnder(view, *frame, *addition))
        {
            // Cutting reads raw edge coordinates, so a target that carries its
            // position in a transform has to be brought down into its geometry.
            bake(commandStack, *target);

            // Kept for letting go of the drawing where it was drawn.
            uncut.push_back({target, std::shared_ptr<const fla::Shape>(fla::cloneShape(*target, nullptr))});

            commandStack.push(fla::CommandPtr(new fla::SubtractShapeCommand(
                target, *addition, name, options)));
        }
    }

    commandStack.endMacro();
    commandStack.breakMergeChain();

    // It is still its own object, selected and draggable as one piece, until
    // it is let go. Letting go drops it back into the artwork wherever it now
    // sits. While this edit is still the last on the history, it sits where it
    // was drawn and what it cut is as it left it.
    if (addition)
        view.setPendingMerge(addition, frame, keepStrokes, commandStack.topCommand(), uncut);

    view.clearCaches();
    selection.select(element);
    view.setJustDrawn(element);
    view.update();
}

void PhoenixView::refineBrushShape(fla::Shape& shape, const fla::Shape& replacement)
{
    if (!_commandStack)
        return;
    const char* name = "Refine Brush Stroke";
    _commandStack->beginMacro(name);
    _commandStack->push(fla::CommandPtr(new fla::SetShapeContentsCommand(&shape, replacement, name)));
    if (shape.extraAttributes != replacement.extraAttributes)
        _commandStack->push(fla::CommandPtr(new fla::SetPropertyCommand<decltype(shape.extraAttributes)>(
            shape.extraAttributes, shape.extraAttributes, replacement.extraAttributes, name)));
    clearCaches();

    // Recut from the original artwork, so a narrower stroke restores
    // everything previously covered, even after several refinements.
    for (PendingDrop& drop : _pending)
    {
        if (drop.shape != &shape)
            continue;
        for (const UncutShape& cut : drop.uncut)
            _commandStack->push(fla::CommandPtr(new fla::SetShapeContentsCommand(cut.shape, *cut.before, name)));
        clearCaches();
        fla::MergeOptions options;
        options.keepStrokes = drop.keepStrokes;
        std::vector<UncutShape> uncut;
        for (fla::Shape* target : shapesUnder(*this, *drop.frame, shape))
        {
            bake(*_commandStack, *target);
            uncut.push_back({target, std::shared_ptr<const fla::Shape>(fla::cloneShape(*target, nullptr))});
            _commandStack->push(fla::CommandPtr(new fla::SubtractShapeCommand(target, shape, name, options)));
        }
        drop.uncut = std::move(uncut);
        break;
    }
    _commandStack->endMacro();
    for (PendingDrop& drop : _pending)
        if (drop.shape == &shape)
            drop.placed = _commandStack->topCommand();
    clearCaches();
    update();
}

bool commitPendingMerge(PhoenixView& view, fla::CommandStack& commandStack,
    fla::Selection& selection, fla::Shape* addition, fla::Frame* frame,
    bool keepStrokes, const std::vector<UncutShape>* uncut)
{
    if (!addition || !frame)
        return false;

    fla::MergeOptions options;
    options.keepStrokes = keepStrokes;

    // The drawing may have been undone, or removed some other way, while it was
    // still waiting to merge.
    bool present = false;
    for (const fla::Element* element : frame->elements)
        present = present || element == addition;
    // An operator may have been added since this drop was scheduled.
    if (!present || !fla::isMergeArtwork(*addition))
        return false;

    // Everything it now sits on, nearest first.
    const std::vector<fla::Shape*> below = shapesUnder(view, *frame, *addition);
    if (below.empty())
        return false;

    // One undo step for the whole drop.
    commandStack.beginMacro("Merge Shape");

    // Merging reads raw edge coordinates, so everything involved has to be in
    // the same space first. A shape that was dragged carries the move in its
    // transform, and what it landed on may carry one of its own.
    bake(commandStack, *addition);
    for (fla::Shape* target : below)
        bake(commandStack, *target);

    // What a shape was before the drawing cut it, when the drawing is being
    // let go where it was drawn.
    const auto uncutOf = [uncut](const fla::Shape* target) -> const fla::Shape* {
        if (!uncut)
            return nullptr;
        for (const UncutShape& entry : *uncut)
        {
            if (entry.shape == target)
                return entry.before.get();
        }
        return nullptr;
    };

    // It joins the nearest thing below it, and destroys what it covers of
    // everything further down. Merging already replaces what it lands on, so
    // only the rest need cutting -- and not even those when it is let go
    // where it was drawn, since the hole it cut is already in them.
    commandStack.push(fla::CommandPtr(new fla::MergeShapeCommand(
        below.front(), *addition, "Merge Shape", options, uncutOf(below.front()))));

    for (size_t i = 1; i < below.size(); ++i)
    {
        if (uncutOf(below[i]))
            continue;
        commandStack.push(fla::CommandPtr(new fla::SubtractShapeCommand(
            below[i], *addition, "Merge Shape", options)));
    }

    commandStack.push(fla::CommandPtr(new fla::RemoveElementCommand(
        frame, addition, "Merge Shape", &selection)));
    commandStack.endMacro();
    commandStack.breakMergeChain();

    // The target's geometry was rewritten, so anything cached against it, and
    // against the drawing that is now gone, is stale.
    view.clearCaches();
    view.update();
    return true;
}
