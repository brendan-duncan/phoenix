#pragma once

#include "tool.h"

#include "../data/point.h"
#include "../edit/editable_path.h"
#include "../edit/path_bend.h"

#include <QPointF>
#include <QTransform>

#include <cstddef>
#include <optional>
#include <vector>

namespace fla {
class CommandStack;
class Edge;
class Shape;
}

/// Reshaping artwork by dragging its outline, the way the Selection tool
/// does on merge-drawn shapes.
///
/// Dragging a segment bends it, along with the smooth run of outline either
/// side, keeping the point grabbed under the cursor (see fla::PathBend).
/// Dragging an end point moves the corner, taking every piece of outline that
/// meets there, and ctrl-drag on a segment inserts a new corner there and
/// drags it.
///
/// The fills follow on their own: they are rebuilt from the same edges.
class EdgeBender
{
public:
    enum class Mode { Bend, InsertOnDrag, InsertOnPress };

    enum class Grab
    {
        None,
        /// A segment, which a drag bends.
        Curve,
        /// An end point, which a drag moves.
        Corner,
        Convert,
        InHandle,
        OutHandle
    };

    /// What a press or a hover found under the cursor.
    struct Probe
    {
        Grab grab = Grab::None;
        fla::Shape* shape = nullptr;
        QTransform shapeToDocument;
        fla::Edge* edge = nullptr;
        size_t pathIndex = 0;
        size_t anchorIndex = 0;
        size_t segment = 0;
        double t = 0.0;
        /// The anchor, for a corner, in the shape's own space.
        fla::Point position;
    };

    /// Looks for a corner or a segment of the hit shape within the pick
    /// tolerance of \a documentPos. Corners win over segments, since a segment
    /// always passes through its ends.
    static Probe probe(PhoenixView& view, const HitResult& hit, const QPointF& documentPos);

    bool active() const { return _grab != Grab::None; }

    /// Whether the gesture has traveled past the click threshold.
    bool moved() const { return _moved; }

    /// Selection inserts only on Ctrl-drag. Insert Point also keeps a
    /// split on a stationary click. Both move an existing corner as-is.
    void begin(PhoenixView& view, const Probe& probe, const QPointF& documentPos, Mode mode);

    /// Start a conversion at a corner, including the ends of edges that meet there.
    void beginConversion(PhoenixView& view, fla::Shape& shape, const QTransform& shapeToDocument,
        const fla::Point& position, const QPointF& documentPos);
    bool hasHandles() const;
    void toggleCorner(PhoenixView& view, fla::CommandStack& commandStack);

    void update(PhoenixView& view, const QPointF& documentPos, bool breakTangent = false);

    /// Writes the gesture to the history as one undo step.
    void commit(PhoenixView& view, fla::CommandStack& commandStack);

    /// Puts the geometry back and forgets the gesture.
    void cancel(PhoenixView& view);

private:
    struct Edited
    {
        fla::Edge* edge = nullptr;
        size_t pathIndex = 0;
        fla::EditablePath before;
        fla::EditablePath current;
        /// For a corner drag: which anchor of this path moves.
        size_t anchorIndex = 0;
        /// What the drag works from, when not before: the path with the
        /// corner a Ctrl-drag put in.
        fla::EditablePath start;
        bool started = false;
    };

    /// Gathers every anchor of \a shape sitting at \a position.
    void grabCorner(fla::Shape& shape, const fla::Point& position);

    void applyCurrent(PhoenixView& view);
    void finish(PhoenixView& view, fla::CommandStack& commandStack, const char* gesture);

    Grab _grab = Grab::None;
    fla::Shape* _shape = nullptr;
    QTransform _shapeToDocument;
    /// The bend a segment drag is making.
    std::optional<fla::PathBend> _bend;
    QPointF _startLocal;
    bool _moved = false;
    bool _insertedOnPress = false;
    std::vector<Edited> _edited;
};
