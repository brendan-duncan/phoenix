#pragma once

#include "../edit/behaviors.h"
#include "../edit/adjustments.h"
#include "../edit/node_graph.h"
#include "../edit/templates.h"
#include "../edit/palettes.h"
#include "../edit/three_d.h"
#include "../edit/scene3d.h"
#include "scene3d_picture.h"
#include "../edit/text_animators.h"

#include "../data/color_transform.h"
#include "../data/filter.h"
#include "../data/edge.h"
#include "../data/fla_document.h"
#include "../data/group.h"
#include "../data/rect.h"
#include "../data/shape.h"
#include "../data/symbol.h"
#include "../edit/brush_stroke.h"
#include "../edit/command.h"
#include "../edit/brush_texture.h"
#include "../edit/guide_path.h"
#include "../edit/motion_object.h"
#include "../edit/asset_warp.h"
#include "../edit/deformers.h"
#include "../edit/frame_actions.h"
#include "../edit/onion_shift.h"
#include "draw_placement.h"

#include <deque>
#include <memory>
#include <QCache>
#include <QHash>
#include <QSet>
#include <QList>
#include <QMap>
#include <QLineF>
#include <QRectF>
#include <QGradient>
#include <QPixmap>

#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <QWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPoint>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QImage>

class QTimer;
class ReferenceBoardView;
class RiveCanvas;

#include "tool.h"
#include "../edit/transform_blend.h"

#include <optional>
#include <vector>
#include <QPolygonF>
#include <functional>

#include "paint_recorder.h"

namespace fla {
class Bitmap;
class IKArmature;
namespace corrections {
class Rig;
}
class StaticText;
class SymbolInstance;
class VideoInstance;
class Command;
class CommandStack;
class Selection;
class Snapper;
namespace play {
struct Clip;
class MovieRuntime;
}
namespace display {
class DisplayObject;
}
}

class DisplayPainter;
class Player;

class PhoenixView : public QWidget
{
    Q_OBJECT
public:
    PhoenixView(Player* player, QWidget *parent = nullptr);

    ~PhoenixView();

    void setDocument(const fla::FLADocument* document);

    /// Plays \a movie (Control > Test Movie): the stage draws its clips as
    /// its scripts leave them, buttons show their over and down frames, and
    /// the mouse goes to the movie rather than to a tool. Null goes back to
    /// editing.
    void setMovie(fla::play::MovieRuntime* movie);
    fla::play::MovieRuntime* movie() const { return _movie; }

    void setShowBounds(bool show) { _showBounds = show; update(); }

    bool showBounds() const { return _showBounds; }

    void setDimOutsideDocument(bool dim) { _dimOutsideDocument = dim; update(); }

    bool dimOutsideDocument() const { return _dimOutsideDocument; }

    /// The safe zones and aspect-ratio frames drawn over the stage
    /// (src/edit/safe_zones.h); the tools snap to their edges while shown.
    void setShowSafeZones(bool show);
    bool showSafeZones() const { return _showSafeZones; }
    /// Draws them into exported frames too (renderFrame), for review copies.
    void setExportSafeZones(bool on) { _exportSafeZones = on; }
    bool exportSafeZones() const { return _exportSafeZones; }
    /// The settings changed: redraw, and hand the new edges to the snapper.
    void safeZonesChanged();

    void setHighQualityAntiAliasing(bool on);

    /// What draws the stage: the CPU (QPainter), or the GPU (the Rive
    /// renderer on WebGPU, in builds with PHOENIX_GPU). The GPU is used only
    /// where WebGPU has what it needs; otherwise, or once it fails, the
    /// stage goes back to the CPU and stageRendererChanged says why.
    enum class StageRenderer
    {
        Cpu,
        Gpu
    };
    void setStageRenderer(StageRenderer renderer);
    StageRenderer stageRenderer() const { return _stageRenderer; }
    /// Whether this build can draw the stage on the GPU (PHOENIX_GPU).
    static bool gpuStageBuilt();
    /// Whether it can, and the machine has a GPU for it (looked for the
    /// first time this is asked); why not in \a why.
    static bool gpuStageAvailable(QString* why = nullptr);
    /// A line in the stage's corner saying how long drawing it took.
    void setShowStageTiming(bool on);
    bool showStageTiming() const { return _showStageTiming; }
    /// How long the last paint took to draw the stage, in milliseconds;
    /// with Rive, its parts too.
    struct StageTimes
    {
        double totalMs = 0.0;
        double paintMs = 0.0;
        double flushMs = 0.0;
        double gpuMs = 0.0;
        double readMs = 0.0;
        int paths = 0;
        int pathsMade = 0;
        bool gpu = false;
    };
    const StageTimes& stageTimes() const { return _stageTimes; }

    /// Maps document coordinates to widget coordinates: the pan, the zoom, and
    /// the centering that keeps the stage in the middle of the view.
    ///
    /// The single source of truth for painting, hit-testing and the zoom anchor,
    /// so they cannot drift apart.
    QTransform documentToWidget() const;

    /// Maps the space the tools draw in (an open symbol's) to the stage's,
    /// where the drawing guides and the symmetry axis are.
    QTransform scopeToStage() const { return scopeToDocument(); }

    QPointF mapToDocument(const QPointF& widgetPos) const;

    /// The stage in the space of the timeline being edited: the document's
    /// own, or a symbol's when one is open.
    QRectF stageInScope() const;

    QPointF mapToWidget(const QPointF& documentPos) const;

    /// Finds the topmost thing under \p documentPos, searching in reverse draw
    /// order so the object a user sees on top is the one they get.
    ///
    /// \p tolerance is in document units and widens the target for strokes and
    /// anchors, which are otherwise impossible to hit exactly.
    HitResult hitTest(const QPointF& documentPos, double tolerance) const;

    /// Tolerance matching a few screen pixels at the current zoom, so picking
    /// feels the same however far in or out the view is.
    double pickTolerance() const;

    /// Converts a document-space tolerance into the element's own space, so the
    /// grab distance stays constant on screen however the element is scaled.
    static double toleranceInLocalSpace(const QTransform& elementToDocument, double tolerance);

    /// Screen pixels to a unit of the space the tools work in.
    double zoom() const { return _zoom * _layerScale; }

    /// While one lives, the space the tools work in is that of the layer
    /// drawn on, wherever a parent layer, the camera or a pin has it on the
    /// frame shown, for a \a tool that draws there (Tool::drawsInLayer).
    /// With any other tool or none it is the timeline's, as without one.
    class LayerSpace
    {
    public:
        LayerSpace(PhoenixView& view, const Tool* tool);
        ~LayerSpace();
        LayerSpace(const LayerSpace&) = delete;
        LayerSpace& operator=(const LayerSpace&) = delete;

    private:
        PhoenixView& _view;
        QTransform _placement;
        double _scale;
    };
    /// Maps the space the tools work in to the timeline's: the identity but
    /// in a LayerSpace.
    const QTransform& layerSpace() const { return _layerSpace; }
    /// The direction in the layer's space that looks like \a degrees on the
    /// stage.
    double angleInLayer(double degrees) const;
    /// Maps the timeline's space to that of the layer drawn on, for putting
    /// what was made on the stage on it: the identity where the layer isn't
    /// moved, or is out of sight.
    QTransform stageToLayer();
    QPointF mapToLayer(const QPointF& documentPos) { return stageToLayer().map(documentPos); }
    /// Whether the layer drawn on is anywhere on the frame shown. When it is
    /// behind the camera, or a model hides what it is pinned to, says so.
    bool layerInSight();

    /// A tablet's pen pressure, 0 to 1, while the pen is down; 1 for a mouse.
    /// The brush reads it to vary its width.
    double pressure() const { return _pressure; }

    /// The pen's readings since they were last taken, while a pen is down:
    /// each with its exact position, pressure, tilt and time together. The
    /// mouse events Qt makes from a pen arrive less often and carry no
    /// pressure, so pairing them with the latest pressure mismatches the two.
    std::vector<fla::BrushSample> takeTabletSamples();

    /// Whether a pen is down on the stage: a press that comes from it has
    /// its readings waiting in takeTabletSamples().
    bool penDown() const { return _penDown; }

    /// Zoom steps follow the magnification presets. The view center
    /// stays put.
    void zoomIn();

    void zoomOut();

    /// Sets the zoom about the view center.
    void setZoomLevel(double zoom);

    /// Sets the zoom keeping the document point under \p widgetAnchor where
    /// it is on screen, which is what a wheel or a zoom-tool click wants.
    void zoomTo(double zoom, const QPointF& widgetAnchor);

    /// Fit in Window: the stage fills the view.
    void zoomToFit();

    /// Where the view stands on the stage: its zoom, pan and turn. A
    /// document waiting in a tab keeps it and is shown that way again.
    struct ViewState
    {
        bool valid = false;
        double zoom = 1.0;
        double panX = 0.0;
        double panY = 0.0;
        double rotation = 0.0;
        QPointF pivot;
    };
    ViewState viewState() const;
    void setViewState(const ViewState& state);

    /// The stage's rotation on screen, in degrees clockwise, as the
    /// Rotation tool sets it: a view setting, not an edit. It turns about a
    /// pivot in the stage's coordinates. Changing the pivot leaves the view
    /// where it is.
    double rotation() const { return _rotation; }
    void setRotation(double degrees);
    QPointF rotationPivot() const { return _rotationPivot; }
    void setRotationPivot(const QPointF& stagePos);

    /// Mirror View: the stage shown flipped left to right about its middle,
    /// to check a drawing with fresh eyes. A view setting of the window's,
    /// not an edit; every tool works through it.
    bool mirrored() const { return _mirrored; }
    void setMirrored(bool on);
    /// Grayscale: the stage shown in the brightness of its colors, for a
    /// value check. The tools and the color pickers still work on the real
    /// colors.
    bool grayscale() const { return _grayscale; }
    void setGrayscale(bool on);
    /// The reference board drawn over the stage, never exported; not owned.
    void setReferenceBoard(ReferenceBoardView* board) { _referenceBoard = board; update(); }
    /// Paints the drawing aids (guides, the symmetry axis) over the art and
    /// under the rulers, in widget coordinates, as part of the view's own
    /// frame, so they show whatever draws the stage.
    void setAidsPainter(std::function<void(QPainter&)> paint) { _paintAids = std::move(paint); update(); }
    ReferenceBoardView* referenceBoard() const { return _referenceBoard; }

    /// Between the widget and the stage's own coordinates (the scene's,
    /// whatever symbol is being edited).
    QPointF widgetToStage(const QPointF& widgetPos) const;
    QPointF stageToWidget(const QPointF& stagePos) const;

    /// The playhead's player, for tools that move it.
    Player* player() const { return _player; }

    /// How many frames the timeline being edited runs to.
    int frameCount() const;

    /// Show All: the stage and everything placed on or off it.
    void zoomToShowAll();

    /// Zooms so that \p documentRect fills the view, centered.
    void zoomToRect(const QRectF& documentRect);

    /// Removes everything selected from the document as one undo step.
    void deleteSelection();

    /// Symbol editing, edit in place. Entering an instance makes
    /// its symbol's timeline the one the tools work on: the view's coordinate
    /// space becomes the symbol's, the rest of the document draws dimmed
    /// behind it, and the timeline panel follows. Editing a symbol changes
    /// every instance of it, since they all draw the same timeline.
    bool enterSymbol(fla::SymbolInstance* instance, const QTransform* hitPlacement = nullptr);

    /// Edits a group in place, as double-clicking it does: its
    /// members are drawn on and picked as artwork of their own, everything
    /// else stays as it is, dimmed. Leaving gathers what is there back into
    /// the group. Entering and leaving are one undo step, or none when nothing
    /// changed in between.
    bool enterGroup(fla::Group* group);

    /// Leaves every group being edited, innermost first (before saving).
    void exitGroups();

    /// Whether \a element is out of reach while a group is edited: anything
    /// but the group's own content.
    bool outsideGroup(const fla::Element* element) const;

    /// Whether a symbol is being edited (and not only groups at the scene).
    bool inSymbol() const;

    /// Edit Multiple Frames: every keyframe within the onion skin's range is
    /// drawn in full and can be picked and edited with the current one.
    void setEditMultipleFrames(bool on);

    /// What layer parenting places \a layer's \a frame by on frame \a index:
    /// its parent's object there, and that one's parent's.
    QTransform parentingAt(const fla::Layer* layer, const fla::Frame* frame, int index);

    /// The frame the stage shows.
    int playheadFrame() const { return shownFrame(); }

    /// Camera View: the scene seen through its multiplane camera, when it
    /// has one. On by default; off shows the stage as drawn.
    void setCameraView(bool on);
    bool cameraView() const { return _cameraView; }

    /// The models of painted 3D scenes, as clay under the paint while
    /// editing. Never in an export.
    void setScene3DGuides(bool on);
    bool scene3DGuides() const { return _scene3DGuides; }
    bool editMultipleFrames() const { return _editMultiple; }

    /// Rulers along the top and left of the stage, in stage pixels.
    void setRulersVisible(bool on);
    bool rulersVisible() const { return _showRulers; }

    /// Ruler guides: dragged out of a ruler, moved with the selection tool,
    /// dragged back into a ruler to remove. They are the scene's, in stage
    /// coordinates, saved with the document; each change can be undone.
    void setGuidesVisible(bool on);
    bool guidesVisible() const { return _showGuides; }
    void clearGuides();
    /// Sets the scene's guides as one undoable step named \a name.
    void setGuides(std::vector<double> xs, std::vector<double> ys, const char* name);

    /// A picture of a library item for the library's preview: a symbol's
    /// first frame or a bitmap, fitted into \a size with a margin. With
    /// \a frame, the symbol's frame of that index, framed to fit all of its
    /// frames so that pictures of its frames line up, as the Frame Picker
    /// shows them.
    QImage libraryPreview(const QString& kind, const QString& name, const QSize& size, int frame = -1);

    /// Edits \a symbol on its own, as a double-click in the library does:
    /// the document is put away and the symbol shown at the stage's center.
    bool editSymbol(const fla::Symbol* symbol);

    /// Steps out one level, selecting the instance that was being edited.
    bool exitScope();

    /// Steps out until \p depth levels remain; 0 is the scene.
    void exitToDepth(int depth);

    int scopeDepth() const { return static_cast<int>(_scope.size()); }

    /// The timeline being edited, or null for the scene.
    fla::Timeline* scopeTimeline() const;

    /// The innermost symbol being edited, or null on a scene. Nothing that
    /// contains it can be placed while it is open (fla::symbolContains).
    const fla::Symbol* scopeSymbol() const;

    /// The name of a level of the scope, for a breadcrumb: the scene at 0,
    /// then each symbol entered.
    QString scopeName(int depth) const;

signals:
    /// Something to tell the user in the status bar.
    void notice(const QString& text);
    /// The stage went back to the CPU on its own (\a why): the GPU lacks
    /// what it needs, or failed.
    void stageRendererChanged(PhoenixView::StageRenderer renderer, const QString& why);
    /// The stage was right-clicked at \a documentPos.
    void stageMenuRequested(const QPoint& globalPos, const QPointF& documentPos);
    /// The cursor moved over the stage, to the document point given and the
    /// widget point it is at (for the Info panel).
    void cursorMoved(const QPointF& documentPos, const QPoint& widgetPos);
    void scopeChanged();

    /// The stage was turned with the Rotation tool or set straight.
    void rotationChanged(double degrees);
    /// Mirror View was turned on or off.
    void mirroredChanged(bool on);

    /// The zoom or the turn of the view changed, however it was done; told
    /// as the view next draws.
    void zoomChanged();

    /// The tool that now has the stage.
    void activeToolChanged(Tool* tool);

    /// A library item was dropped at \a position, in the space the tools
    /// work in. \a kind is "symbol" or "bitmap".
    void libraryItemDropped(const QString& kind, const QString& name, const QPointF& position);

    /// The pen was turned over: its eraser end (\a eraser) or its tip is
    /// now the one near the tablet. The eraser end erases.
    void penEndChanged(bool eraser);

public:
    /// \a shape as its operators leave it on frame \a at of its timeline, as
    /// new drawing objects (its fills, then its strokes) in its place, for
    /// Bake to Keyframes. The caller owns them.
    std::vector<fla::Shape*> bakedShape(const fla::Shape& shape, int at);
    /// What \a text's animators do to each of its letters on frame \a at of
    /// its timeline (the frame drawn when -1).
    /// \a owner, when given, is the field \a text stands in for (a template's
    /// words in a copy), for the frame it is on.
    std::vector<fla::textanim::Change> textChanges(const fla::StaticText& text, int at = -1, const fla::StaticText* owner = nullptr);
    /// Where each letter of \a text shows on the frame drawn, in the text's
    /// coordinates, when letter animators move them; empty when it has none
    /// or no letter shows.
    std::vector<QPolygonF> shownLetterBoxes(const fla::StaticText& text);
    /// The motion guide's line \a text's layer is under on the frame shown,
    /// for Text on a Path; null when there is none. \a at takes that frame.
    const fla::GuidePath* textPathOf(const fla::StaticText& text, int* at = nullptr);
    /// \a text as this frame shows it, in \a out: the words a template
    /// gives the field or Source Text keys, in the font a template gives it.
    /// False when it shows as it is.
    bool templatedText(const fla::StaticText& text, fla::StaticText& out);
    /// The words a Source Text or Number Counter animator gives \a text on
    /// frame \a at of its timeline, in \a words; false when it has none.
    static bool sourceText(const fla::StaticText& text, int at, std::string& words);
    /// Where the words \a pin names reach on frame \a at of \a timeline, as
    /// they show then; null when there are none.
    QRectF pinnedReach(const fla::Timeline& timeline, const fla::templates::Pin& pin, int at);
    /// \a transform with the instance moved or stretched as its pin to a
    /// text field says, by how that field shows now against as drawn.
    fla::Transform pinnedTransform(const fla::SymbolInstance& instance, const fla::Transform& transform);
    /// Where a text field's letters reach, in the space it is placed in:
    /// what a part pinned to it keeps beside.
    static QRectF textReach(const fla::StaticText& text);

    /// Onion skinning: \a before and \a after frames either side of the
    /// playhead drawn faded under it, those before tinted blue and those
    /// after green.
    void setOnionSkin(bool on, int before, int after);

    /// Light Table: while drawing, every layer but the one drawn on shows
    /// faded behind it.
    void setLightTable(bool on);

    /// What renders for a compositing pass: everything, only the lines
    /// (strokes), or only the color (fills, text, bitmaps).
    enum class RenderPass
    {
        All,
        Lines,
        Color
    };
    void setRenderPass(RenderPass pass);
    bool lightTable() const { return _lightTable; }

    /// How the onion skin draws: frames as outlines, only keyframes, how
    /// strongly, and the colors of the frames before and after.
    void setOnionStyle(bool outline, bool keyframesOnly, double opacity, const QColor& before, const QColor& after,
        int mark = -1);

    /// The frame of its symbol an instance in \a frame shows at the playhead,
    /// as the stage draws it: a graphic by its loop setting, counted from
    /// its keyframe; a movie clip or a button at its first frame.
    int symbolFrameShown(const fla::SymbolInstance& instance, const fla::Frame& frame);
    bool onionSkin() const { return _onionSkin; }
    /// How many frames the onion skin reaches before and after the playhead.
    int onionBefore() const { return _onionBefore; }
    int onionAfter() const { return _onionAfter; }

    /// Shift and Trace: while on, dragging on the stage moves the onion skin
    /// ghost under the pointer (the nearest earlier one elsewhere), Shift+drag
    /// turns it and Alt+drag scales it, to trace over; the frames themselves
    /// do not change. The shifts last until reset or another document opens.
    void setShiftTrace(bool on);
    bool shiftTrace() const { return _shiftTrace; }
    void resetShiftTrace();
    bool shiftTraceMoved() const { return !_onionShifts.empty(); }

public:

    /// Selects a region of merge-drawn artwork with the arrow:
    /// the fill or the stroke under the cursor, not the whole shape. The
    /// region is lifted out as a shape of its own, which floats selected
    /// exactly where it was; let go untouched it goes straight back. With
    /// \p extended, a fill takes its surrounding strokes and a stroke takes
    /// the strokes joined to it, as a double-click does. Returns false when
    /// nothing under the cursor is region-selectable.
    bool selectRegionAt(const HitResult& hit, const QPointF& documentPos,
        bool extended, bool additive);

    /// Whether \p element is a region lifted out of another shape.
    bool isFloatingRegion(const fla::Element* element) const;

    /// Selects what a marquee or a lasso sweeps out: an
    /// object the area touches is selected whole, while merge-drawn artwork
    /// the area only partly covers is divided along the area's outline and
    /// the fills and strokes inside it are lifted out as the selection.
    /// Returns false when the area reached nothing.
    /// With \a only, nothing but that element is considered.
    bool selectRegionsIn(const QPainterPath& area, bool additive, const fla::Element* only = nullptr);

    /// Document-space bounds of an element, cached. Tools use this to place
    /// handles around what is selected.
    /// The element's art as drawn, edge to edge: a fill's outline, a
    /// stroke's outer edge. What snapping, the transform box and the
    /// Properties panel measure. (Culling uses bounds padded a little for
    /// antialiasing.)
    QRectF elementBounds(const fla::Element* element);
    /// The upright box round \a element seen through \a placed: of the art
    /// itself, so it stays close when \a placed turns it.
    QRectF boundsThrough(const fla::Element* element, const QTransform& placed);

    /// The transform \a element shows with now: past the start of an object
    /// motion tween, where the motion has it; otherwise its own. Tools
    /// measure and drag this.
    /// Where \a element is drawn on the frame shown, its behaviors moving it too.
    fla::Transform drawnTransformOf(const fla::Element* element);
    fla::Transform shownTransformOf(const fla::Element* element);

    /// Where  element's layer is placed by the layers it is parented to
    /// (a peg, a parent layer), and by the camera: the identity for a layer
    /// placed by nothing.
    QTransform layerPlacementOf(const fla::Element* element);
    /// The element's art's bounds with its layer's placement, unlike
    /// elementBounds(), which are in the layer's own space.
    QRectF placedBounds(const fla::Element* element);
    /// Maps  element's own coordinates to the document's: its shown
    /// transform, then its layer's placement. A tool that edits a shape's
    /// points in the shape's space draws and picks them through this, so
    /// they sit on the shape as it is drawn.
    QTransform elementToDocumentOf(const fla::Element* element);

    /// The element's bounds where it shows now, in document space.
    QRectF shownBoundsOf(const fla::Element* element);
    /// A symbol's art's bounds in its own space.
    QRectF symbolBounds(const fla::Symbol* symbol) { return calculateSymbolLocalBounds(symbol); }

    /// The transform to store on \a element for it to show as \a shown now,
    /// the inverse of shownTransformOf.
    fla::Transform storedTransformFor(const fla::Element* element, const fla::Transform& shown);

    /// The command for changing \a element's stored transform from \a before
    /// to \a after. Past the start of an object motion tween, a property
    /// keyframe here holding what \a after shows instead;
    /// at its start, the start moves and the tween's later positions stay.
    fla::CommandPtr transformCommand(fla::Element* element, const fla::Transform& before,
        const fla::Transform& after, const std::string& name);

    /// The command for changing \a instance's color effect from \a before to
    /// \a after: past the start of an object motion tween, keyframes of the
    /// color properties that changed instead.
    fla::CommandPtr colorCommand(fla::SymbolInstance* instance, const fla::ColorTransform& before,
        const fla::ColorTransform& after, const std::string& name);

    /// The same for \a instance's filters: past the start of an object motion
    /// tween, a change of a filter's numbers keys them there. Adding,
    /// removing or reordering filters changes them for the whole span.
    fla::CommandPtr filtersCommand(fla::SymbolInstance* instance, const std::vector<fla::Filter>& before,
        const std::vector<fla::Filter>& after, const std::string& name);

    /// The motion paths of the selected object motion tweens, as drawn.
    struct MotionPath
    {
        fla::Element* element = nullptr;
        fla::Frame* frame = nullptr;
        /// Where the transformation point is on each frame of the span.
        std::vector<QPointF> points;
        struct Handle { QPointF origin, point; size_t index; int side; };
        std::vector<Handle> handles;
        /// The frames with keyframes, and the one shown.
        std::vector<int> keys;
        int current = -1;
        QColor color;
    };
    std::vector<MotionPath> motionPaths();

    /// Dragging a motion path, as the Selection tool does: a keyframe moves,
    /// the path between keyframes bends, the start moves the object. Begin
    /// is false when \a documentPos is not on a path; end with \a commit
    /// false puts it back.
    bool beginMotionPathDrag(const QPointF& documentPos);
    void dragMotionPath(const QPointF& documentPos);
    void endMotionPathDrag(bool commit);
    bool motionPathDragging() const { return _pathDrag.element != nullptr; }

    /// The shape tween whose hints show on the frame shown: its first
    /// keyframe, and whether that is the frame shown (its hints' starts) or
    /// its end is (their ends). Null when the playhead is on neither.
    fla::Frame* shapeHintTween(bool& start);

    /// Dragging a shape hint with the Selection tool; dropped off the stage
    /// it goes. Begin is false when no hint is under \a documentPos.
    bool beginHintDrag(const QPointF& documentPos);
    void dragHint(const QPointF& documentPos);
    void endHintDrag(bool commit);
    bool hintDragging() const { return _hintDrag.tween != nullptr; }

    /// The shape's filled regions as the stage stitches them, one path per
    /// fill style index, in the shape's own space.
    std::map<int, QPainterPath> fillRegions(const fla::Shape& shape);

    /// Top-level elements of the visible frames whose bounds meet
    /// \p documentRect. Does not descend into groups or symbols: a marquee
    /// picks whole objects at the level being edited.
    std::vector<fla::Element*> elementsIn(const QRectF& documentRect);

    /// The tool receiving stage input. Null routes everything to panning.
    void setActiveTool(Tool* tool);

    Tool* activeTool() const { return _activeTool; }

    /// The selection shown on the stage. Borrowed, not owned.
    void setSelection(fla::Selection* selection);

    /// The tool that takes over while ctrl is held.
    ///
    /// Holding ctrl reaches for the selection tool whatever is active, so
    /// something can be moved without putting the drawing tool down.
    void setModifierTool(Tool* tool) { _modifierTool = tool; }

    /// The Phone and Artist layouts' stage: a left press a tool declines
    /// marquees with the arrow rather than panning (the hand tool, the
    /// middle button and space still pan), and a drawing tool pressed past
    /// the end of its layer gets a blank keyframe at the frame shown first.
    void setForgivingStage(bool on) { _forgivingStage = on; }
    bool forgivingStage() const { return _forgivingStage; }

    /// The command stack edits go through. Borrowed, and needed because the
    /// view itself commits a waiting merge when the selection moves on.
    void setCommandStack(fla::CommandStack* commandStack) { _commandStack = commandStack; }

    /// Remembers a drawing that has been placed but not yet merged into the
    /// artwork under it. Deselecting it is what commits it.
    ///
    /// A drawing tool passes the edit that placed the drawing and cut its
    /// hole, \a placed, and the shapes it cut as they were before: let go
    /// while that edit is still the last on the history, the drawing merges
    /// into those instead.
    void setPendingMerge(fla::Shape* shape, fla::Frame* frame, bool keepStrokes = false,
        const fla::Command* placed = nullptr, const std::vector<UncutShape>& uncut = {});
    /// Replace the last brush outline and recut any paint below it.
    void refineBrushShape(fla::Shape& shape, const fla::Shape& replacement);
    /// What a drawing tool has just drawn, selected only for that: the
    /// Selection tool still bends its outline rather than moving it. Only
    /// compared, never followed.
    void setJustDrawn(const fla::Element* element) { _justDrawn = element; }
    const fla::Element* justDrawn() const { return _justDrawn; }

    /// Remembers a shape that has just been moved or reshaped.
    ///
    /// A shape that has been picked up and put down somewhere else belongs to
    /// the artwork it now sits on, exactly as a freshly drawn one does, so
    /// deselecting it commits it the same way. Finds the shape's own frame, so
    /// a tool need not know it.
    void markShapeEdited(fla::Shape* shape);

    /// Forgets any waiting drawing without merging it. For when the document it
    /// belongs to is going away.
    void clearPendingMerge();

    /// After an undo or redo: lets go of everything the view holds that the
    /// document no longer does (an undone edit owns what it took out, and
    /// frees it when the next edit is made). Steps out of edit scopes whose
    /// symbol, instance or frame is gone, forgets waiting drawings and lifted
    /// regions that went, and the highlighted outliner element.
    void pruneToDocument();

    /// Commits a waiting drawing now, whether or not it is still selected.
    ///
    /// Starting another drawing does this, so the waiting one merges into what
    /// was under it rather than into the drawing about to be laid on top.
    void flushPendingMerge();

    /// flushPendingMerge for when the selection need not survive: a fill or
    /// line selected but not touched goes back into its shape as if it had
    /// never been picked, rather than being merged over its own outline.
    /// Elements taken from the selection before this may be gone after it.
    void settleSelection();

    /// Commits a waiting drawing if the selection has moved off it.
    ///
    /// Called when the selection changes, which is the moment that counts: a
    /// drawing stays its own object while it is selected, and becomes part of
    /// the artwork when it is let go.
    void selectionChanged();

    fla::Selection* selection() const { return _selection; }

    /// The snapping settings tools should obey. Borrowed, not owned.
    void setSnapper(fla::Snapper* snapper);

    fla::Snapper* snapper() const { return _snapper; }

    /// Loads \p snapper with the edges and centers of everything on stage apart
    /// from \p exclude, so a drag can line up with its neighbors but not with
    /// itself, and with the vertices and outline pieces of their artwork, which
    /// scale handles land on.
    void gatherSnapCandidates(fla::Snapper& snapper,
        const std::vector<fla::Element*>& exclude);

    /// The frame a new object would be drawn into: the currently showing frame
    /// of the layer being edited. Null when there is nowhere to draw.
    fla::Frame* activeFrame();

    /// The layer activeFrame() draws on, whether or not it has a frame at
    /// the frame shown; null when nothing can be drawn on.
    const fla::Layer* activeLayer() const;

    /// How much the camera enlarges art drawn on \a frame's layer: 1 with
    /// no camera, or with the camera view off.
    double cameraScaleFor(const fla::Frame* frame);

    /// The ruler guides in the space the tools work in: the vertical ones'
    /// x and the horizontal ones' y; none while they are hidden, or inside
    /// a symbol turned on the stage.
    void toolGuides(std::vector<double>& xs, std::vector<double>& ys);

    /// The keyframe at the frame being shown on \a frame's layer, which a
    /// drawing goes into. When the playhead sits inside \a frame's span
    /// rather than on its keyframe, a keyframe is inserted there first,
    /// through the command stack. Returns \a frame itself when it already is that keyframe.
    fla::Frame* keyframeForDrawing(fla::Frame* frame);

    void setShowGrid(bool show) { _showGrid = show; update(); }
    /// View > Hide Edges: the selection's highlight not drawn.
    void setHideEdges(bool hide) { _hideEdges = hide; update(); }
    /// View > Show Shape Hints.
    void setShowShapeHints(bool show) { _showShapeHints = show; update(); }
    /// The grid over the art rather than under it.
    void setGridOver(bool over) { _gridOver = over; update(); }
    bool gridOver() const { return _gridOver; }
    /// Clip Content Outside Stage: what lies off the stage is not shown.
    void setClipOutsideStage(bool clip) { _clipOutsideStage = clip; update(); }
    bool clipOutsideStage() const { return _clipOutsideStage; }
    /// The pasteboard round the stage, and what is on it; off, only the
    /// stage shows.
    void setShowPasteboard(bool show) { _showPasteboard = show; update(); }
    bool showPasteboard() const { return _showPasteboard; }
    /// Simple frame actions: on, an exported movie's movie clips stop and
    /// jump as the stop(), play() and goto calls in their frame scripts say.
    void setFrameActions(bool on) { _frameActions = on; }
    bool frameActions() const { return _frameActions; }
    /// Guides that cannot be dragged.
    void setGuidesLocked(bool locked) { _guidesLocked = locked; }
    bool guidesLocked() const { return _guidesLocked; }
    /// Brings the stage to the middle of the view at the zoom it has.
    void centerStage();

    bool showGrid() const { return _showGrid; }

    bool highQualityAntiAliasing() const { return _highQualityAntiAliasing; }

    void clearCaches();
    /// Counts up whenever the caches are cleared: something may have changed.
    unsigned revision() const { return _revision; }
    /// Draws \a container without its bone corrections (null for all
    /// with theirs), while its correction is being drawn in place.
    void pauseCorrections(const fla::SymbolInstance* container);
    /// The next click on the stage picks a symbol instance for \a picked
    /// (null when it misses or Esc is pressed), instead of going to the tool.
    void pickInstance(std::function<void(fla::SymbolInstance*)> picked);
    /// The next click on the stage goes to \a picked, in the space of the
    /// timeline being edited; null when Esc is pressed.
    void pickPoint(std::function<void(const QPointF*)> picked);
    /// What places \a layer on the stage on the frame shown, its camera and
    /// what it follows and is pinned to.
    QTransform placementOf(const fla::Layer* layer);
    /// What layer parenting alone places it by, before a pin in a 3D scene.
    QTransform riggingOf(const fla::Layer* layer);
    /// Motion Sketch: the next press on the stage plays the movie and
    /// records where the pointer is on each frame until the button comes
    /// up; \a started plays the movie when the press comes, and then
    /// \a done has each frame and the place (in the document).
    void beginMotionSketch(std::function<void()> started, std::function<void(const std::vector<std::pair<int, QPointF>>&)> done);
    /// Lets go of a Motion Sketch or an instance pick waiting for the stage:
    /// they point at what was there when they began.
    void cancelStagePicks();
    /// Values for template fields everywhere in the document, over what
    /// instances give them: a row of data being rendered. Empty for none.
    void setTemplateValues(const fla::templates::Values& values);
    const fla::templates::Values& templateValues() const { return _documentTemplateValues; }

    /// Forgets what is cached for one shape (its paths and the brushes in
    /// them, its bounds), for a tool changing it live.
    void forgetShape(const fla::Shape* shape);

    /// The pose frames of IK armatures the editable timelines show at the
    /// playhead, on visible layers, with how far into each pose span it is.
    std::vector<std::pair<fla::Frame*, int>> armatureFrames() const;

    /// A bone under the cursor, for dragging an armature into a new pose.
    struct IKBoneHit
    {
        fla::Frame* frame = nullptr;
        /// Which of the frame's extraChildren holds the IKTree.
        size_t child = 0;
        /// The joint at the bone's tail, as IKArmature numbers them.
        int joint = -1;
        /// Frames into the pose span.
        int into = 0;
        /// Where the tail joint is shown.
        QPointF tail;
        bool locked = false;

        explicit operator bool() const { return frame != nullptr; }
    };

    /// The bone of a shown armature nearest \a documentPos, within a few
    /// screen pixels.
    IKBoneHit ikBoneAt(const QPointF& documentPos) const;

    /// Drops just the cached bounds. Transforming an element changes where it
    /// sits but not its path geometry, so the expensive path cache survives a
    /// drag.
    void invalidateBounds();

    // Export the currently displayed frame to an SVG file (no animation).
    // Renders in document space using the same traversal as on-screen drawing.
    bool exportToSvg(const QString& filePath);

    /// SVG of one frame: the stage, or \a area of the document when it is
    /// valid; hidden layers drawn when \a hidden; images linked as files
    /// beside it rather than embedded when \a linked, each written once
    /// whatever frames use it (\a written keeps which, across a sequence).
    bool exportFrameSvg(const QString& filePath, int frame, bool transparent, bool hidden, bool linked,
        const QRectF& area, QStringList* written = nullptr);

    /// The frames' artwork's bounds, stage included: what Everything
    /// exports.
    QRectF framesBounds(int first, int last);

    /// While on, hidden layers are drawn too, as an export that includes
    /// them asks.
    void setDrawHidden(bool hidden) { _drawHidden = hidden; }

    /// The document at frame \a frame, drawn into an image of \a size as a
    /// published movie shows it: every layer but guides, locked ones too,
    /// and movie clips playing their own timelines. The stage color fills
    /// it unless \a transparent.
    QImage renderFrame(int frame, const QSize& size, bool transparent);
    /// The button, or movie clip listening for the mouse, at \a at on the
    /// stage in the movie last drawn, or null.
    fla::play::Clip* movieButtonAtStage(const QPointF& at);
    /// The same of \a area of the document, rather than the stage.
    QImage renderFrame(int frame, const QSize& size, bool transparent, const QRectF& area);

    /// The same as vectors: what frame \a frame paints at \a size, the
    /// stage at the origin, as fills and images (no stage color), masks as
    /// clips. What SWF export writes. With \a keepStrokes, outlines are kept
    /// as strokes rather than the areas they cover (see PaintRecorder).
    std::vector<struct RecordedItem> recordFrame(int frame, const QSize& size, bool keepStrokes = false);
    /// What \a element draws, recorded as vectors in its own space (its own
    /// transform taken off; a group's members keep theirs, as it draws
    /// them), its outlines kept as strokes and its text as text where they
    /// can be. What HTML5 publishing writes for a timeline's art.
    std::vector<struct RecordedItem> recordElement(const fla::Element* element);
private:
    /// While recordElement records: a stroke whose width does not scale
    /// (scale mode None) is drawn with a cosmetic pen of its weight, so the
    /// recording keeps it as one.
    bool _strokeScaleModes = false;
public:

    /// One element of a layer's frame as an SWF with its structure has it:
    /// its art as recorded (in the timeline's own space), or a movie clip,
    /// button or text field it places and how that shows on the frame (a
    /// tween's in-between), left for the movie to draw. A group with clips
    /// in it gives a piece for each part, in drawing order.
    struct CapturedPiece
    {
        int element = -1;
        std::vector<RecordedItem> art;
        const fla::SymbolInstance* instance = nullptr;
        const fla::StaticText* text = nullptr;
        QTransform matrix;
        fla::ColorTransform color;
        std::vector<fla::Filter> filters;
        /// A graphic with clips in it: the frame of its own it shows.
        int graphicFrame = -1;
        /// Or a video Phoenix plays, placed by \a matrix at its own size in
        /// pixels, and the frame of it shown.
        const fla::VideoInstance* video = nullptr;
        int videoFrame = -1;
    };
    /// What \a layer shows on frame \a frame (from 0) of its timeline, as
    /// pieces: the movie clips and buttons on it, the graphics with those
    /// in them, and dynamic text with a name or a variable and input text,
    /// apart from the art.
    std::vector<CapturedPiece> captureLayerFrame(const fla::Layer* layer, int frame);

    /// While set, renderFrame draws nothing of the scene but \a layer (its
    /// mask still masking it), for exporting a sequence per layer.
    void setOnlyLayer(const fla::Layer* layer) { _onlyLayer = layer; }

    /// Shows node \a node of \a timeline's node graph on the stage in place
    /// of the graph's output (0 for the output), while the graph is worked
    /// on.
    void setGraphView(const fla::Timeline* timeline, int node);
    /// The pictures of \a graph's nodes on the frame shown, as \a timeline
    /// would make them, each the stage fitted into \a size; \a problems gets
    /// what is wrong with a node, by its id.
    QMap<int, QImage> nodePictures(const fla::Timeline* timeline, const fla::nodegraph::Graph& graph, const QSize& size,
        QMap<int, QString>* problems = nullptr);

    /// The document shown, or null.
    const fla::FLADocument* flaDocument() const { return _flaDocument; }

    /// Whether the movie as last drawn showed a video playing by itself (in
    /// a button the pointer is over), and so draws anew each frame. Asking
    /// starts the count again.
    bool takeVideoRolled()
    {
        const bool rolled = _videoRolled;
        _videoRolled = false;
        return rolled;
    }

    /// Elements of the timeline being edited drawn on their own, on a
    /// transparent image fitted to them at \a scale pixels per pixel: what
    /// Copy offers other applications.
    /// The same as vectors, as an SVG document, for other applications to
    /// paste; empty when nothing is drawn.
    QByteArray svgOfElements(const std::vector<const fla::Element*>& elements);

    QImage renderElements(const std::vector<const fla::Element*>& elements, double scale);

    /// A library symbol's frame \a frame drawn on its own, \a area of its
    /// space at \a scale pixels per pixel on a clear image: what a sprite
    /// sheet of the symbol holds.
    QImage renderSymbolFrame(const fla::Symbol* symbol, int frame, const QRectF& area, double scale);
    /// The same for any timeline, a scene's too: its frame \a frame on its
    /// own, \a area of its space at \a scale, on a clear image.
    QImage renderTimelineFrame(const fla::Timeline* timeline, int frame, const QRectF& area, double scale);
    /// What the symbol draws over frames \a first to \a last, in its space.
    QRectF symbolFramesBounds(const fla::Symbol* symbol, int first, int last);
    /// The art of one frame alone, without the margin for antialiasing.
    QRectF symbolArtBounds(const fla::Symbol* symbol, int frame);

    /// Layers \a from to \a to - 1 of \a timeline (a scene's or a
    /// symbol's) on frame \a frame, drawn as exports draw them, \a area of
    /// its space at \a scale pixels per pixel on a clear image; with
    /// \a element, only that element of its layer. What Export FLA for
    /// Other Apps bakes into bitmaps where an effect has no filter there.
    QImage renderTimelinePart(const fla::Timeline* timeline, int from, int to, const fla::Element* element, int frame,
        const QRectF& area, double scale);

public slots:
    void onPlayerFrameChanged(int frame);

    void onElementSelected(const fla::DOMElement* element);

protected:
    void paintEvent(QPaintEvent *event) override;
    void hideEvent(QHideEvent* event) override;
    /// The pixels per point the stage is drawn at: the screen's, or fewer
    /// where the web editor's page asks for it.
    qreal stagePixelRatio() const;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;

    void mousePressEvent(QMouseEvent *event) override;
    /// The mouse over a movie being played: its buttons.
    void movieMouse(QMouseEvent* event);
    /// The button, or movie clip listening for the mouse, under
    /// \a widgetPos in the movie last drawn, or null.
    fla::play::Clip* movieButtonAt(const QPointF& widgetPos);
    /// Whether \a timeline's art on \a frame, drawn through \a toStage, is
    /// at \a at on the stage.
    bool movieArtAt(const fla::Timeline& timeline, int frame, const QTransform& toStage, const QPointF& at);
    /// The movie's scene, with the display objects scripts put on the
    /// stage itself under and over it.
    void drawScene(QPainter& painter, const fla::Timeline* scene);
    /// The stage's children under the main timeline (\a below) or over it.
    void drawStageChildren(QPainter& painter, bool below);
    /// A movie clip's timeline is being drawn: what of its display list
    /// does not draw in the timeline's own order (added by scripts, or
    /// moved) is drawn in turn as the timeline's own are met.
    void beginDisplayDraw(QPainter& painter, fla::play::Clip* clip);
    void endDisplayDraw(QPainter& painter);
    /// Draws what of the display list goes under \a element, a timeline
    /// object of the clip being drawn; false when the element is not to be
    /// drawn here (a script took it off or moved it).
    bool displayBefore(QPainter& painter, const fla::Element* element);
    void drawDisplayChild(QPainter& painter, const fla::display::DisplayObject& child);
    /// What a timeline placed, for the display painter: timeline art, a
    /// button's state frame, or a movie clip's frame, in its own space.
    void drawDisplayTimeline(QPainter& painter, const fla::display::DisplayObject& object);
    /// Whether a clip's display object needs the display painter: effects
    /// a script gave it, or a button showing another object as a state.
    bool displayPainted(const fla::display::DisplayObject& object) const;

    void mouseMoveEvent(QMouseEvent *event) override;

    void mouseReleaseEvent(QMouseEvent *event) override;

    void wheelEvent(QWheelEvent *event) override;

    bool event(QEvent* event) override;

    void tabletEvent(QTabletEvent* event) override;

    void keyPressEvent(QKeyEvent* event) override;
    void inputMethodEvent(QInputMethodEvent* event) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;

    void keyReleaseEvent(QKeyEvent *event) override;

    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    const fla::FLADocument* _flaDocument;
    Player* _player;

    bool _highQualityAntiAliasing;
    StageRenderer _stageRenderer = StageRenderer::Cpu;
    /// The GPU found wanting: back to the CPU, after this paint, and why.
    void fallBackToCpu(const QString& why);
    bool _showStageTiming = false;
    /// The last paint's time to draw the stage, and as the corner shows it.
    StageTimes _stageTimes;
    QString _stageTiming;
    /// Painting into a GPU device that draws everything itself (the
    /// browser's stage): no pictures to speed it up, masks as clip paths.
    bool _onGpuDevice = false;
    /// The view's painting, onto the widget or another device.
    void paintView(QPainter& painter);
#if defined(PHOENIX_GPU) && !defined(__EMSCRIPTEN__)
    std::unique_ptr<RiveCanvas> _riveCanvas;
    bool _riveFailed = false;
    /// Draws the stage with Rive, and the tools over it; false when there
    /// is no GPU for it (the stage is then drawn by QPainter).
    bool drawStageOnGpu(QPainter& painter, const fla::Document* document, const QColor& background);
#endif
#if defined(PHOENIX_GPU) && defined(__EMSCRIPTEN__)
    std::unique_ptr<class WebStage> _webStage;
#endif

    /// Whether the view is mid-gesture, and so should render for speed rather
    /// than for looks.
    ///
    /// High quality rendering supersamples the whole stage into an offscreen
    /// image, which at a full-screen window means tens of megabytes allocated,
    /// filled and scaled down for every frame. That is affordable for a view
    /// being looked at and ruinous for one being dragged, so it is dropped while
    /// a gesture runs and the refined frame is drawn once it ends.
    bool _interacting = false;

    /// Restores quality rendering shortly after the last wheel event, which has
    /// no natural end the way a press and release do.
    QTimer* _settleTimer = nullptr;

    // Keep the last 2x timing across preview frames so quality doesn't
    // oscillate when drawing at native resolution meets the frame budget.
    double _supersampleMs = 0;
    bool _nativePreview = false;
    QTimer* _scrubTimer = nullptr;
    bool _scrubbing = false;

public:
    /// Marks the start of a gesture, and returns to quality rendering after it.
    void beginInteraction();
    void endInteraction();

private:

    // Pan and zoom state
    double _zoom;
    double _panX;
    double _panY;
    double _minZoom = 0.05;
    double _maxZoom = 100.0;
    bool _isDragging;
    QPoint _lastMousePos;

    /// Space held turns any tool into the hand.
    bool _spaceHeld = false;

    /// Document-space bounds of everything on stage, united with the stage.
    QRectF contentBounds();

    /// A level of symbol editing: the instance entered and the timeline it
    /// draws.
    struct EditScope
    {
        /// The instance entered, or null when the symbol is edited on its
        /// own (from the library), centered on the stage with nothing else.
        fla::SymbolInstance* instance = nullptr;
        fla::Timeline* timeline = nullptr;
        const fla::Symbol* symbol = nullptr;
        /// Freeze the enclosing timeline and the displayed placement on entry.
        /// Scrubbing the child must not move its surroundings.
        QTransform toDocument;
        int parentFrame = 0;
        /// A group edited in place: its frame, where its members are while it
        /// is; what else the frame held, out of reach; the command that took
        /// the group apart; and the group's own attributes, for the group it
        /// becomes again. Null for a symbol.
        fla::Group* group = nullptr;
        fla::Frame* frame = nullptr;
        std::set<const fla::Element*> outside;
        const fla::Command* entered = nullptr;
        std::vector<std::pair<std::string, std::string>> groupAttributes;
    };
    std::vector<EditScope> _scope;
    /// Set only while painting the dimmed parent of this instance.
    const EditScope* _editBackdrop = nullptr;

    /// Maps the scope's own space to the document: the instance transforms
    /// of every level, innermost first.
    QTransform scopeToDocument() const;

    /// The pan, zoom and centering alone, without the scope.
    QTransform rootToWidget() const;

    /// The timelines the tools act on: the scoped one, or the scene's.
    std::vector<const fla::Timeline*> editableTimelines() const;

    /// Draws the stage: background, grid, the document, and over it the
    /// symbol being edited at full strength when there is one. The painter
    /// arrives mapped for document space.
    void drawStageContents(QPainter& painter, const fla::Document* document);
    QTransform viewTransform;

    /// The transform of the element being drawn, relative to the stage:
    /// the product of its own matrix and its parents', without the zoom.
    QTransform _elementTransform;

    /// True while a mask layer is being rendered: every fill and stroke is
    /// drawn opaque, since a mask is coverage and its colors and alpha
    /// mean nothing.
    bool _maskPass = false;
    /// Motion blur: the frame a picture is taken at (-1 for the frame
    /// shown) and how far on from it toward the next, 0 to 1; and whether a
    /// blurred layer is being drawn, so it is not blurred again inside.
    int _sampleFrame = -1;
    double _subframe = 0.0;
    bool _blurring = false;
    /// The frame motion blur is drawing, its samples taken about it; -1
    /// when it is not.
    int _blurBase = -1;
    /// Motion-blurred layers already worked out, by layer and frame, as the
    /// part of the picture they cover: echoes of earlier frames and frames
    /// played again reuse them.
    struct BlurredLayer
    {
        const fla::Layer* layer = nullptr;
        int frame = 0;
        QTransform transform;
        QSize size;
        unsigned revision = 0;
        double shutter = 0.0;
        int samples = 0;
        QImage image;
        QPoint at;
    };
    std::deque<BlurredLayer> _blurCache;
    bool _timing = false;
    /// \a layer drawn with its time effects (Echo, Posterize Time), when it
    /// has any and is on the scene shown; false, drawing nothing, otherwise.
    bool drawTimedLayer(QPainter& painter, const fla::Layer* layer, fla::LoopType loopType, int firstFrame,
        const QPixmap* maskPixmap);
    /// \a layer drawn by its layer mode (Stencil, Silhouette, Preserve
    /// Transparency) onto what is already drawn; false, drawing nothing,
    /// when the painter is not drawing on a picture it can work on.
    bool drawLayerMode(QPainter& painter, const fla::Layer* layer, fla::compositing::LayerMode mode, fla::LoopType loopType,
        int firstFrame);
    /// \a layer drawn with motion blur, when it has it on and is on the
    /// scene shown; false, drawing nothing, otherwise.
    bool drawBlurredLayer(QPainter& painter, const fla::Layer* layer, fla::LoopType loopType, int firstFrame,
        const QPixmap* maskPixmap);

    static constexpr int kRulerSize = 20;
    bool _showRulers = false;
    bool _showGuides = true;
    /// The guides are the scene's, kept on its timeline in stage
    /// coordinates and saved with it; with no document there are none.
    fla::Timeline* guideTimeline() const;
    std::vector<double>& guidesX();
    std::vector<double>& guidesY();
    std::vector<double> _noGuidesX;
    std::vector<double> _noGuidesY;

    /// A guide being dragged: 1 vertical, 2 horizontal, 0 none; the index
    /// of the guide moved, or -1 for one coming out of a ruler.
    int _guideDrag = 0;
    int _guideIndex = -1;
    double _guideValue = 0.0;

    /// Starts dragging a guide if \a widgetPos is on a ruler or a guide.
    bool beginGuideDrag(const QPointF& widgetPos);
    /// The 9-slice guides of the symbol being edited, when it has 9-slice
    /// scaling on: drawn dashed, dragged with the Selection tool, each move
    /// one step to undo.
    fla::Symbol* sliceSymbol() const;
    QTransform sliceToWidget() const;
    bool beginSliceDrag(const QPointF& widgetPos);
    void drawSliceGuides(QPainter& painter);
    /// The guide being dragged (1 left, 2 right, 3 top, 4 bottom; 0 none)
    /// and where it is, in the symbol's space.
    /// The slice guide being dragged: 1 and up across, kSliceDown + 1 and
    /// up down; 0 for none.
    static constexpr int kSliceDown = 1000;
    int _sliceDrag = 0;
    double _sliceValue = 0.0;
    void drawRulersAndGuides(QPainter& painter);
    /// Draws the safe zones and aspect-ratio frames, mapped to the device by
    /// \a toDevice from the stage's space.
    void drawSafeZones(QPainter& painter, const QTransform& toDevice, const fla::Document* document);
    /// Hands the guides to the snapper in the space the tools work in.
    void pushGuidesToSnapper();

    /// How deep the drawing is inside instances with the Layer blend mode,
    /// whose offscreen is what alpha and erase instances cut into.
    int _layerGroupDepth = 0;

    /// The frame to draw instead of the playhead's, while an onion frame is
    /// drawn; -1 otherwise.
    int _frameOverride = -1;

    /// The movie being played, the clips of what is being drawn (the
    /// root's at the bottom), and its buttons' hit areas as last drawn.
    fla::play::MovieRuntime* _movie = nullptr;
    std::vector<fla::play::Clip*> _movieClips;
    /// Draws the movie's display objects, and is the display engine's
    /// renderer while a movie plays here.
    std::unique_ptr<DisplayPainter> _displayPainter;
    /// The timelines of clips being drawn, and what of their display lists
    /// is drawn among their own objects.
    struct DisplayDraw
    {
        fla::play::Clip* clip = nullptr;
        /// The timeline's objects still in its order, and each object's
        /// place in the display list.
        std::unordered_set<const fla::display::DisplayObject*> inPlace;
        std::unordered_map<const fla::Element*, const fla::display::DisplayObject*> objects;
        std::unordered_map<const fla::display::DisplayObject*, int> index;
        /// The display list is the timeline's, as it has it: nothing to do.
        bool plain = false;
        int next = 0;
    };
    // A deque: drawing a child within one adds another, and the one being
    // drawn stays where it is.
    std::deque<DisplayDraw> _displayDraws;
    /// An element drawElement draws as it is, not where the display list
    /// puts it (the display list is drawing it).
    const fla::Element* _displayDirect = nullptr;
    struct ButtonArea
    {
        QPolygonF area;
        fla::play::Clip* clip;
        /// What it is found by: its art on a frame, drawn through toDocument.
        const fla::Timeline* timeline = nullptr;
        int frame = 0;
        QTransform toDocument;
    };
    std::vector<ButtonArea> _buttonAreas;
    /// Each clip's art as last drawn, for the movie's exact hit tests.
    struct MovieArt
    {
        const fla::Timeline* timeline = nullptr;
        int frame = 0;
        QTransform toStage;
    };
    std::map<const fla::play::Clip*, MovieArt> _movieArt;
    /// The input text fields as last drawn, on the stage, for clicks.
    struct TextArea
    {
        QPolygonF area;
        fla::play::Clip* clip = nullptr;
        const fla::StaticText* field = nullptr;
    };
    std::vector<TextArea> _textAreas;
    /// Drawing for export (renderFrame): locked layers show and movie clips
    /// play.
    bool _exporting = false;
    int shownFrame() const;

    const fla::Layer* _onlyLayer = nullptr;
    /// While set, only this element of its keyframe is drawn
    /// (renderTimelinePart).
    const fla::Element* _onlyElement = nullptr;
    bool _onionSkin = false;
    bool _lightTable = false;
    RenderPass _renderPass = RenderPass::All;
    /// Pegs (instances of a peg symbol) drawn as their crosshairs.
    void drawPegs(QPainter& painter);

    /// Deformers: the handles of each selected instance with one, on its
    /// keyframe, while the Selection tool is out; dragged to bend the art.
    struct DeformerTarget
    {
        fla::SymbolInstance* instance = nullptr;
        /// The instance's own space to the stage's.
        QTransform placed;
        fla::deform::Deformer deformer;
        bool locked = false;
    };
    std::vector<DeformerTarget> deformerTargets();
    void drawDeformers(QPainter& painter);
    bool beginDeformerDrag(const QPointF& widgetPos);
    struct DeformerDrag
    {
        fla::SymbolInstance* instance = nullptr;
        QTransform toLocal;
        size_t index = 0;
        QPointF grab;
        fla::deform::Deformer start;
        std::vector<std::pair<std::string, std::string>> before;
    };
    DeformerDrag _deformerDrag;
    /// An effect layer (tone, highlight, glow): its art blurred, colored and
    /// composited over \a target, clipped to it unless it glows outside.
    void drawEffectLayer(QPainter& painter, const fla::Layer* layer, const fla::Layer* target,
        fla::LoopType loopType, int firstFrame, bool editing);
    int _onionBefore = 2;
    int _onionAfter = 2;
    bool _onionOutline = false;
    bool _onionKeyframesOnly = false;
    int _onionMark = -1;
    double _onionOpacity = 0.45;
    QColor _onionBeforeColor = QColor(0, 102, 255);
    QColor _onionAfterColor = QColor(0, 170, 60);
    /// While an onion frame draws in outline mode, the color its art is
    /// outlined in.
    QColor _forcedOutline;

    /// Draws the edited timeline (or the document) at frame \a frame,
    /// faded and tinted, for onion skinning.
    void drawOnionFrame(QPainter& painter, const fla::Document* document, int frame, const QColor& tint, double opacity);

    /// Shift and Trace (setShiftTrace). The timeline the onion skin shows,
    /// which keys its shifts.
    const void* onionTimeline() const;
    bool _shiftTrace = false;
    fla::onion::Shifts _onionShifts;
    /// The ghosts as last drawn, nearest the playhead first: each frame's
    /// coverage, a pixel for 4 by 4 of the device, and the map from the
    /// stage to the device it was drawn on.
    struct Ghost
    {
        int frame = 0;
        QImage coverage;
    };
    std::vector<Ghost> _ghosts;
    QTransform _ghostToDevice;
    struct ShiftDrag
    {
        int frame = -1;
        /// 0 moves, 1 turns, 2 scales.
        int mode = 0;
        QPointF start;
        QPointF center;
        fla::onion::Shift was;
    };
    ShiftDrag _shiftDrag;
    bool beginShiftDrag(QMouseEvent* event);
    void drawShiftTrace(QPainter& painter);

    /// While a layer in outline view is being drawn, its color: every fill
    /// and stroke is drawn as a thin line in it and nothing is filled.
    /// Invalid when drawing normally.
    QColor _outlineColor;

    /// Counts every edit that changes what the stage shows, so cached
    /// renderings can tell when they are stale.
    unsigned _revision = 0;

    /// While a gesture moves part of the stage, everything else is rendered
    /// once and reused for every frame of the gesture: what stacks below
    /// the moving elements in one image, what stacks above them in another,
    /// and only the moving elements (and anything stacked between them)
    /// drawn each time. The key says what the images were rendered for.
    struct StaticKey
    {
        double zoom = 0.0;
        double panX = 0.0;
        double panY = 0.0;
        QSize size;
        int frame = -1;
        unsigned revision = 0;
        size_t scopeDepth = 0;
        bool grid = false;
        double rotation = 0.0;
        QPointF pivot;
        bool mirrored = false;
        std::vector<const fla::Element*> moving;

        bool operator==(const StaticKey& other) const
        {
            return zoom == other.zoom && panX == other.panX && panY == other.panY &&
                rotation == other.rotation && pivot == other.pivot && mirrored == other.mirrored &&
                size == other.size && frame == other.frame && revision == other.revision &&
                scopeDepth == other.scopeDepth && grid == other.grid && moving == other.moving;
        }
    };
    QImage _belowImage;
    QImage _aboveImage;
    StaticKey _staticKey;
    bool _staticValid = false;
    /// The view as drawn, without moving elements: what the caches are
    /// keyed on.
    StaticKey stageKey() const;
    /// The stage kept while a tool holds it still (Tool::holdsStageStill):
    /// drawn once, with the tool's overlay going over it at each move.
    QImage _heldImage;
    StaticKey _heldKey;
    bool _heldValid = false;
    bool _heldGray = false;

    /// The top-level elements a gesture is moving: the selection's, and any
    /// drawing still floating.
    std::vector<const fla::Element*> movingElements() const;

    /// Which top-level elements drawFrame draws. Every visible element of
    /// the edited timeline's own frames is numbered in drawing order; a
    /// Scan pass draws nothing and notes where the moving elements fall,
    /// then Below draws what comes before the first of them, Live the
    /// first through the last, and Above what follows. The insides of
    /// symbols and mask coverage always draw whole.
    enum class DrawPhase { All, Scan, Below, Live, Above };
    DrawPhase _drawPhase = DrawPhase::All;
    const std::vector<const fla::Element*>* _moving = nullptr;
    int _drawOrdinal = 0;
    int _firstMoving = -1;
    int _lastMoving = -1;
    int _frameDepth = 0;

    /// How deep the walks into symbols (drawing, bounds, hit testing) go at
    /// most. Loading and editing never let a symbol contain itself
    /// (fla::symbolContains), so this only stops a loop that got past them
    /// from overflowing the stack.
    static constexpr int kMaxNesting = 64;
    mutable int _nesting = 0;
    struct NestingGuard
    {
        int& depth;
        bool ok;
        explicit NestingGuard(int& counter)
            : depth(counter)
            , ok(++counter <= kMaxNesting)
        {}
        ~NestingGuard() { --depth; }
    };

    /// Whether an element, or anything inside it, blends with what is
    /// drawn beneath it. Such an element cannot be rendered ahead into the
    /// image above the moving elements, since what it blends with moves.
    bool needsBackdrop(const fla::Element* element, int depth = 0);
    QMap<const fla::Element*, bool> _backdropCache;

    /// A filtered or color-transformed instance's rendering, kept between
    /// paints: reused while the instance's placement, apart from a shift,
    /// and the document are unchanged, and moved with a pan.
    struct FilteredImage
    {
        QTransform full;
        int frame = -1;
        /// The frame of its own symbol the instance showed: inside a graphic
        /// placed twice at different first frames, the same instance shows
        /// different frames under one playhead.
        int inner = -1;
        unsigned revision = 0;
        bool clipped = false;
        QImage image;
        QPoint origin;
    };
    QMap<const fla::SymbolInstance*, FilteredImage> _filterCache;
    /// Masks drawn as vectors: the areas worked out from what a mask layer
    /// drew (its fills united, grown, turned inside out), by a fingerprint
    /// of what it drew, so a mask that draws the same as on an earlier
    /// paint is not worked out again. Path operations are slow.
    QHash<quint64, QPainterPath> _maskAreas;
    /// \a items' covered area (coveredArea), remembered by their fingerprint.
    QPainterPath maskAreaOf(const std::vector<struct RecordedItem>& items);

    /// How the classic tween of the frame being drawn turns, from its
    /// keyframe, for interpolateTransform.
    fla::TweenRotation _tweenRotation = fla::TweenRotation::Auto;
    int _tweenTurns = 0;

    /// A stroke weight in the element's own units for its scaleMode, so
    /// that a "none" stroke stays its weight on the stage however the
    /// element is scaled, and horizontal/vertical ones follow one axis.
    double scaledStrokeWeight(double weight, const std::string& scaleMode) const;

    // Visible rect in document coordinates (for culling)
    QRectF _visibleRect;

    // Debug: show bounding boxes
    bool _showBounds;

    // Dim area outside document
    bool _dimOutsideDocument = false;
    bool _showSafeZones = false;
    bool _exportSafeZones = false;

    bool _disableStaticText = false;

    double _radius = 1.0;
    QPen _overlayPen;
    QBrush _overlayBrush;

    // Selected element for overlay
    const fla::DOMElement* _selectedElement = nullptr;

    Tool* _activeTool = nullptr;
    fla::Selection* _selection = nullptr;

    /// Borrowed. Used for a gesture started with ctrl held.
    Tool* _modifierTool = nullptr;
    bool _forgivingStage = false;

    double _pressure = 1.0;
    double _rotation = 0.0;
    QPointF _rotationPivot;
    bool _mirrored = false;
    bool _grayscale = false;
    /// The picture a grayscale view draws the stage into first.
    QImage* _grayPass = nullptr;
    ReferenceBoardView* _referenceBoard = nullptr;
    std::function<void(QPainter&)> _paintAids;
    /// The zoom and turn zoomChanged last told of.
    double _toldZoom = -1.0;
    double _toldRotation = 0.0;
    /// Whether the pen's eraser end is the one in use.
    bool _penEraser = false;
    bool _penDown = false;
    std::vector<fla::BrushSample> _tabletSamples;

    /// The tool handling the gesture in progress, which is the active one unless
    /// ctrl took over at the press. A gesture finishes with the tool that began
    /// it, whatever happens to the modifier part way through.
    Tool* _gestureTool = nullptr;
    QTransform _layerSpace;
    double _layerScale = 1.0;

    /// The tool a mouse gesture should go to.
    Tool* gestureTool() const { return _gestureTool ? _gestureTool : _activeTool; }
    fla::CommandStack* _commandStack = nullptr;

    /// A shape waiting to be dropped into the artwork under it, and the frame
    /// holding it. Borrowed, never owned.
    struct PendingDrop
    {
        fla::Shape* shape = nullptr;
        fla::Frame* frame = nullptr;
        /// Whether the drop paints under the artwork's strokes (the brush's
        /// fills-only modes) rather than burying them.
        bool keepStrokes = false;
        /// The edit that placed it and cut its hole, and what it cut as it
        /// was before. Only compared, never followed.
        const fla::Command* placed = nullptr;
        std::vector<UncutShape> uncut;
        /// For a region a selection lifted out: where it came from.
        std::optional<fla::Transform> home = std::nullopt;
    };

    /// Commits one waiting drop, merging into what it cut as it was before
    /// when nothing has been done since it was placed.
    void commitDrop(const PendingDrop& pending);

    /// Everything waiting. A drag can move several things at once, and each is
    /// dropped where it now sits.
    std::vector<PendingDrop> _pending;

    /// A region lifted out of a shape by selecting it. While its split is
    /// still the last thing on the history, letting go of it untouched
    /// discards the split and the source is whole again; once anything has
    /// been done to it, it is dropped back in like any moved shape.
    struct FloatingRegion
    {
        fla::Shape* source = nullptr;
        fla::Shape* piece = nullptr;
        fla::Frame* frame = nullptr;
        const fla::Command* split = nullptr;
    };
    std::vector<FloatingRegion> _floating;

    /// Puts back every floating region that is no longer selected and was
    /// never touched, and forgets the ones that were.
    void settleFloating(bool evenSelected = false);

    const FloatingRegion* floatingFor(const fla::Element* element) const;

    /// Guards against the merge's own selection changes re-entering the commit.
    bool _committingMerge = false;
    fla::Snapper* _snapper = nullptr;
    bool _showGrid = false;
    bool _hideEdges = false;
    bool _showShapeHints = true;
    bool _drawHidden = false;
    /// Masks clip what they mask to their area as a path, for exports that
    /// write vectors, rather than compositing pixels.
    bool _vectorMasks = false;
    /// While captureLayerFrame draws: what it records, the element of the
    /// layer's frame being drawn, and where its art not yet taken starts.
    struct Capture
    {
        PaintRecorder* recorder = nullptr;
        std::vector<CapturedPiece> pieces;
        int element = -1;
        size_t mark = 0;
        /// Whether each graphic met holds clips (swfmovie::holdsClips).
        std::map<const fla::Symbol*, bool> holdsClips;
    };
    Capture* _capture = nullptr;
    /// While a button's over state is drawn with the pointer over the
    /// button: the frames since it came over, which a video there has played
    /// on by; -1 otherwise. And whether the last picture drawn had such a
    /// video in it, which is another picture on the movie's next frame.
    int _videoRoll = -1;
    bool _videoRolled = false;
    /// The art recorded since the mark, as a piece of the element drawn.
    void takeCapturedArt();
    /// For an SVG export: a soft mask (feathered) is written as an SVG
    /// mask with a blur rather than a hard clip. What it masks is drawn into
    /// an SVG of its own, and a marker drawn in its place stands for it
    /// until the file is finished: each marker's color, and what it is
    /// replaced with.
    bool _svgSoftMasks = false;
    QRectF _svgArea;
    QMap<QString, QString> _svgSoftMaskParts;
    /// \a svg with every soft mask marker in it replaced.
    QString resolveSoftMasks(const QString& svg) const;
    /// A mask as an export that writes vectors has it: the areas it covers
    /// on the device, a part for each feather its objects have (the
    /// feather, like the expand, in device pixels), and whether it is
    /// turned inside out.
    struct VectorMask
    {
        std::vector<std::pair<QPainterPath, double>> parts;
        double expand = 0.0;
        bool invert = false;
    };
    /// \a layer masked softly by \a own and \a others, for an SVG export:
    /// drawn into an SVG of its own, a marker left in its place.
    void drawSoftMasked(QPainter& painter, const fla::Layer* layer, const VectorMask& own,
        const std::vector<std::pair<fla::compositing::MaskCombine, const VectorMask*>>& others, fla::LoopType loopType,
        int firstFrame);
    /// A mask layer drawn one part at a time, for a feather that differs
    /// from object to object: the frame whose objects are picked, and
    /// which of them are drawn.
    const fla::Frame* _maskPartFrame = nullptr;
    std::vector<bool> _maskPartKeep;
    bool _gridOver = false;
    bool _clipOutsideStage = false;
    bool _showPasteboard = true;
    bool _guidesLocked = false;

    struct PathCacheEntry
    {
        QBrush fillBrush;
        QPen pen;
        QPainterPath painterPath;

        /// The stroke the pen came from, for widths that depend on where
        /// the shape is drawn (scaleMode); null for a fill entry.
        const fla::StrokeStyle* strokeStyle = nullptr;

        /// The fill style index a fill entry paints, or -1 for a stroke.
        int fillIndex = -1;

        /// For a ragged, stipple or hatched stroke, the area its marks
        /// cover, filled with the pen's color in place of stroking.
        QPainterPath effectPath;

        /// A textured fill whose grain keeps its size in the frame: the
        /// art's own scale is taken out of it when it is painted.
        bool fixedGrain = false;

        /// For a fill entry, the edges it shares with a fill drawn after it,
        /// stroked a pixel wide in its own paint so no line of what is
        /// behind shows between the two.
        QPainterPath seamPath;

        /// A stroke entry's outline, filled in place of stroking it again
        /// on every paint, and the pen width it was made for. Qt's outline
        /// keeps its curves, so it serves at any zoom; a width that depends
        /// on where the shape is drawn (scaleMode) makes it again.
        mutable QPainterPath strokeOutline;
        mutable double strokeOutlineWidth = -1.0;

        /// For a stroke drawn with one of the document's paint brushes,
        /// the brush's art laid along it: areas, each filled in its own
        /// color, bottom first. Made once with the entry.
        std::shared_ptr<const std::vector<std::pair<QPainterPath, QColor>>> paintBrushArt;

        /// How far its edge fades out, in the shape's pixels; 0 for a
        /// hard edge.
        double feather = 0.0;
    };

    /// \a centerline drawn with \a stroke's paint brush, as
    /// PathCacheEntry::paintBrushArt holds it; null when the stroke has no
    /// paint brush the document defines.
    std::shared_ptr<const std::vector<std::pair<QPainterPath, QColor>>> layPaintBrushStroke(
        const QPainterPath& centerline, const fla::StrokeStyle& stroke, const QPen& pen) const;

    /// Paints one cached entry: its fill and stroke, or its procedural
    /// marks, or in outline view its outline.
    void paintEntry(QPainter& painter, const PathCacheEntry& entry);
    /// A rectangle or oval primitive's \a path painted with \a brush and
    /// \a pen, each softened by its style's feather.
    void drawPrimitive(QPainter& painter, const QPainterPath& path, const QBrush& brush, const QPen& pen,
        const fla::FillStyle* fill, const fla::StrokeStyle* stroke);
    /// \a entry as the shape's operators (Trim Paths, Wiggle Path...) leave
    /// it on frame \a at of its timeline.
    PathCacheEntry operatedEntry(const fla::Shape& shape, const PathCacheEntry& entry, int at) const;
    /// An adjustment layer: its effects on what the painter's image holds,
    /// where its art covers (everywhere with none).
    void drawAdjustmentLayer(QPainter& painter, const fla::Layer* layer, fla::LoopType loopType, int firstFrame);
    /// \a layer shown through \a source (the layer above it) as \a matte says.
    void drawMattedLayer(QPainter& painter, const fla::Layer* layer, const fla::Layer* source,
        fla::compositing::Matte matte, fla::LoopType loopType, int firstFrame);
    bool editingTrackMattes(bool editing) const;
    /// The timelines being drawn on a canvas of their own for their
    /// adjustment layers.
    QSet<const fla::Timeline*> _compositing;
    /// Whether \a timeline has anything that works on pixels: a node graph,
    /// an adjustment layer, a layer mode.
    static bool hasEffects(const fla::Timeline* timeline);
    /// In the view, \a timeline drawn as a picture of the stage alone, as an
    /// export makes it, so its effects go by the stage's edges rather than
    /// the window's; what shows off the stage is drawn without them. False
    /// when there is no room for the picture.
    bool drawStageEffects(QPainter& painter, const fla::Timeline* timeline, fla::LoopType loopType, int firstFrame);
    /// The device the view's stage is being drawn on, while it is.
    const QPaintDevice* _viewDevice = nullptr;
    /// While what is off the stage is drawn: effects left out.
    bool _effectsOff = false;
    /// \a timeline composited through its node graph onto the painter's
    /// device.
    void drawNodeGraph(QPainter& painter, const fla::Timeline* timeline, const fla::nodegraph::Graph& graph,
        fla::LoopType loopType, int firstFrame);
    /// What a graph's evaluation draws from: \a timeline's layers through
    /// \a transform (stage to the device's logical pixels) at \a ratio,
    /// \a size device pixels.
    fla::nodegraph::Context graphContext(const QTransform& transform, qreal ratio, const QSize& size,
        const fla::Timeline* timeline, fla::LoopType loopType, int firstFrame, QPainter::RenderHints hints);
    /// The frame \a timeline is on, drawn as asked.
    int timelineFrame(const fla::Timeline* timeline, fla::LoopType loopType, int firstFrame);
    /// While a graph draws some of a timeline's layers: the timeline, the
    /// layers, and whether they are the ones drawn or the ones left out.
    const fla::Timeline* _graphTimeline = nullptr;
    QSet<const fla::Layer*> _graphLayers;
    bool _graphKeep = false;
    /// The node shown on the stage in place of a graph's output.
    const fla::Timeline* _graphViewTimeline = nullptr;
    int _graphViewNode = 0;
    std::function<void(fla::SymbolInstance*)> _pickInstance;
    std::function<void(const QPointF*)> _pickPoint;
    std::function<void()> _sketchStarted;
    std::function<void(const std::vector<std::pair<int, QPointF>>&)> _sketchDone;
    std::vector<std::pair<int, QPointF>> _sketch;
    bool _sketching = false;
    QPointF _sketchAt;
    /// The instance named \a name on the timeline being edited, as shown now.
    const fla::SymbolInstance* namedInstanceShown(const std::string& name);
    /// Template values: the document's, then those of the instances being
    /// drawn, outermost first; the first to name a field wins.
    fla::templates::Values _documentTemplateValues;
    std::vector<fla::templates::Values> _templateStack;
    const fla::palettes::Palette* _instancePalette = nullptr;
    QColor instanceColor(const fla::FillStyle& style, QColor color) const;
    /// A template's image field: the file drawn in place of the bitmap
    /// of the clip being drawn, empty when none.
    QString _templateImage;
    const fla::Element* _justDrawn = nullptr;
    QHash<QString, QPixmap> _templateImages;
    QPixmap templateImage(const QString& path);
    const std::string* templateValue(const std::string& name) const;
    typedef QList<PathCacheEntry> PathCacheList;
    /// \a shape's Chart operator drawn in the box its art fills on frame
    /// \a at: an area for each bar, line and label. What the shape draws in
    /// place of \a paths; \a paths when it has no Chart.
    PathCacheList chartedEntries(const fla::Shape& shape, const PathCacheList& paths, int at) const;

    /// A cached stroke entry's pen with its width set for the element being drawn.
    QPen penForHere(const PathCacheEntry& entry) const;
    QMap<const fla::Shape*, PathCacheList> _pathCache;

    /// Decoded library bitmaps, by name, with the bytes each was made from
    /// (a bitmap brush, or undoing one, gives a bitmap others). Kept within
    /// a budget, the least recently shown going first: a document with many
    /// large bitmaps does not hold them all decoded.
    struct CachedBitmap
    {
        QPixmap pixmap;
        std::weak_ptr<const void> source;
    };
    static constexpr int kBitmapCacheKilobytes = 512 * 1024;
    QCache<QString, CachedBitmap> _bitmapCache{kBitmapCacheKilobytes};
    /// The library's bitmaps by name, rebuilt when a lookup misses.
    QHash<QString, const fla::Bitmap*> _bitmapsByName;
    const fla::Bitmap* findBitmap(const QString& name);

public:
    /// The library bitmap of that name, decoded once and kept.
    QPixmap libraryBitmap(const QString& name);

    /// Reuse freshly painted pixels without encoding and decoding them first.
    void cachePaintedBitmap(const fla::Bitmap& bitmap, QImage image);

    /// Drops a library bitmap from the view's cache, after its pixels change.
    void forgetBitmap(const QString& name) { _bitmapCache.remove(name); }

    /// A texture's tile of coverage, built in or from the library, and a
    /// brush of \a color taking on its grain.
    QImage textureTile(const std::string& name);
    QBrush texturedBrush(const QColor& color, const fla::texture::Spec& spec);

private:

    /// Qt's spread for a gradient's spreadMethod attribute.
    static QGradient::Spread gradientSpread(const std::string& method);


    // Bounds cache for culling
    /// Keyed by element and how far into its keyframe it is measured (-1
    /// for an element that looks the same on every frame): an animated
    /// symbol's instance is as big as the frame it shows.
    using BoundsKey = QPair<const fla::Element*, int>;
    QHash<BoundsKey, QRectF> _boundsCache;
    /// Behaviors worked out, by instance and frame, for _behaviorRevision.
    QHash<QPair<const void*, int>, fla::behaviors::Copies> _behaviorCache;
    /// The copy of an instance being drawn, while drawElement draws each of
    /// the copies its behaviors make.
    const fla::Element* _copyElement = nullptr;
    const fla::behaviors::Delta* _copyDelta = nullptr;
    /// Many copies of an instance that needs a picture of its own (a
    /// filter, a blend, a color effect): each picture made while they are
    /// drawn, kept for the copies that look the same. Those are on the same
    /// frame of the symbol, with the same color, turn and size, and the
    /// same part of a pixel across and down, so one is the other moved by
    /// whole pixels and drawing it there is exact.
    struct CopyPicture
    {
        int frame = 0;
        fla::LoopType loop = fla::LoopType::SingleFrame;
        fla::ColorTransform color;
        QTransform full;
        QImage image;
        QPoint origin;
    };
    const fla::SymbolInstance* _copyPicturesOf = nullptr;
    std::vector<CopyPicture> _copyPictures;
    unsigned _behaviorRevision = ~0u;
    /// Each symbol's bounds over all its frames: its visible layers'
    /// (culling, 9-slice) and all its art's (the offscreen a filtered or
    /// blended instance draws into). Walking every frame recursively is
    /// costly, and an isolated instance needs it on every paint. Cleared
    /// with the other caches on any edit.
    QHash<const fla::Symbol*, QRectF> _symbolBoundsCache;
    /// Everything inside the symbol of the instance selected in the
    /// Outliner, worked out once per selection and edit rather than for
    /// every shape painted.
    mutable std::unordered_set<const fla::DOMElement*> _insideSelected;
    mutable bool _insideSelectedValid = false;

    /// The 2x buffer the stage is drawn into for supersampling, kept.
    QImage _supersample;
    /// Clipped bitmap fills grown by their edge pixels, by bitmap and
    /// padding, within a budget.
    QCache<QString, QPixmap> _paddedFills{256 * 1024};
    QHash<const fla::Symbol*, QRectF> _symbolReachCache;
    QRectF symbolReach(const fla::Symbol* symbol);
    /// Only these layers of this timeline are drawn (from, up to but not
    /// including to), for an export that writes vectors: the layers an
    /// adjustment layer works on go as a picture, those above as vectors.
    const fla::Timeline* _rangeTimeline = nullptr;
    int _rangeFrom = 0;
    int _rangeTo = 0;
    /// Many copies of one instance drawn from a picture of it: the symbol
    /// drawn once for each frame of it the copies show, at the size the
    /// largest copy is seen, and each copy stamped from that picture with its
    /// own place, turn, size and fade. False, drawing nothing, when the
    /// instance needs more than that (filters, blends, color effects, 3D,
    /// 9-slice, a movie clip in a movie playing, a mask or outline pass);
    /// the copies are then drawn one by one, sharing pictures where they
    /// look the same (_copyPictures).
    bool stampCopies(QPainter& painter, const fla::SymbolInstance& instance, const fla::Element* tweenElement,
        double tweenProgress, const fla::Transform& keyed, const fla::behaviors::Copies& copies);
    /// An element's bounds in the space of what holds it, over every frame
    /// of a symbol it places: for symbol bounds, culling and offscreens.
    QRectF memberReach(const fla::Element* element);
    QHash<BoundsKey, QRectF> _artBoundsCache;
    /// How deep bounds are being worked out inside a symbol's frame, where
    /// _elapsed is that frame's playhead.
    int _boundsDepth = 0;
    /// Whether an element can look different from frame to frame: an
    /// instance of a symbol longer than a frame, or a group holding one.
    bool animates(const fla::Element* element, int depth = 0);
    /// How far into its keyframe \a element is measured: the frame being
    /// drawn or measured inside a symbol, else the playhead's distance into
    /// the keyframe that holds it. -1 when it never changes.
    int boundsElapsed(const fla::Element* element);
    /// True while art bounds are being worked out: no antialiasing margin,
    /// and the padded cache is neither read nor filled.
    bool _tightBounds = false;

    /// The stage's elements for snapping, kept between drags and dropped
    /// with the bounds cache: each one's bounds, and its artwork's vertices
    /// and outline (curves as short straight pieces) in document space.
    struct SnapEntry
    {
        fla::Element* element = nullptr;
        QRectF bounds;
        std::vector<QPointF> vertices;
        std::vector<QLineF> outline;
    };
    std::vector<SnapEntry> _snapBounds;

    /// Adds the vertices and outline of \p element's shapes to \p entry.
    void gatherSnapOutline(const fla::Element* element, SnapEntry& entry);
    bool _snapBoundsValid = false;

    /// The pen for a stroke. The width follows the stroke's scaleMode for
    /// the element being drawn unless told not to, which a cached pen is,
    /// since it is drawn under many transforms.
    QPen getPen(const fla::StrokeStyle* strokeStyle, bool scaleForElement = true);

    QBrush getFillBrush(const fla::FillStyle* fillStyle, const fla::Rect& bounds);

    void drawDocument(QPainter& painter, const fla::Document* document);

    void drawTimeline(QPainter& painter, const fla::Timeline* timeline, fla::LoopType loopType = fla::LoopType::PlayOnce, int firstFrame = 0);

    void drawLayer(QPainter& painter, const fla::Layer* layer, fla::LoopType loopType, int firstFrame, const QPixmap* maskPixmap = nullptr);

    void drawFrame(QPainter& painter, const fla::Frame* frame, const fla::Frame* tweenFrame = nullptr, double tweenProgress = 0.0);

    void drawElement(QPainter& painter, const fla::Element* element, const fla::Element* tweenElement, double tweenProgress);

    /// Which way and how often  frame's classic tween turns.
    static void tweenTurnOf(const fla::Frame& frame, fla::TweenRotation& rotation, int& turns);
    fla::Transform interpolateTransform(const fla::Transform& a, const fla::Transform& b, double t);

    int calculateLayerDuration(const fla::Layer* layer);

    /// The frames a symbol's timeline runs to: the end of its longest layer.
    static int symbolLength(const fla::Symbol* symbol);

    /// The frame of its symbol an instance shows, _elapsed frames into its
    /// keyframe. A graphic runs from its first frame by its loop setting,
    /// wrapping round the symbol (loop), stopping at its end (play once) or
    /// holding (single frame). On the editing stage a movie clip or a button
    /// shows its first frame; an exported movie plays its movie clips round
    /// and round from when they appear, or, with frame actions, as their
    /// frame scripts' stops and gotos lead.
    int symbolFrame(const fla::SymbolInstance& instance) const;
    bool _frameActions = false;
    /// Each movie clip's frames with frame actions, worked out once a
    /// drawing of the document.
    mutable std::map<const fla::Symbol*, fla::frameactions::TimelineActions::Sequence> _clipSequences;

    /// Which frame of a layer is showing right now, and how far a tween on it
    /// has progressed. Shared by drawing and hit-testing so the two cannot
    /// disagree about what is on screen.
    struct LayerFrame
    {
        const fla::Frame* frame = nullptr;
        const fla::Frame* tweenFrame = nullptr;
        double tweenProgress = 0.0;
        /// How many frames into the keyframe's span the shown frame is.
        int offset = 0;
    };

    LayerFrame resolveLayerFrame(const fla::Layer* layer, fla::LoopType loopType, int firstFrame);

    /// The transform an element of a resolved frame shows with: an object
    /// motion tween's (read from the frame's motionObjectXML), a classic
    /// tween's in-between, or its own.
    /// Without \a behaviors, as keyed and tweened, before behaviors move it.
    fla::Transform shownTransform(const LayerFrame& state, size_t elementIndex, bool behaviors = true);
    /// What \a instance's behaviors make of it on frame \a at of its
    /// timeline, given its keyed transform there: a Delta for each copy
    /// drawn (one for an instance without behaviors). Kept for each
    /// instance and frame until the document changes.
    fla::behaviors::Copies behaviorCopies(const fla::SymbolInstance& instance, const fla::Transform& keyed, int at);

    /// The parsed motion of a frame with an object motion tween, kept per
    /// frame; null when it has none.
    const fla::MotionObject* motionOf(const fla::Frame* frame);
    /// Each frame's object motion, parsed once: the XML it came from, and
    /// the view's revision when it was last checked against the frame (no
    /// edit since, no need to compare the XML again).
    struct CachedMotion
    {
        std::string xml;
        std::shared_ptr<fla::MotionObject> motion;
        unsigned revision = 0;
    };
    std::map<const fla::Frame*, CachedMotion> _motionCache;
    /// The 3D turn and depth an object motion tween in 3D last placed each
    /// element with (shownTransform), for threeDTransform to draw it in
    /// perspective; and how far behind the clip it turns about.
    struct Motion3D
    {
        fla::MotionState state;
        double pivotZ = 0.0;
    };
    std::unordered_map<const fla::Element*, Motion3D> _motion3D;
    /// Moves on with any edit that may touch a frame's motion (clearCaches,
    /// invalidateBounds), so the XML is looked at again.
    unsigned _motionRevision = 0;

    /// The armature of symbols a pose frame keeps, parsed once, with the
    /// joint each instance follows by its referenceID; null when the frame
    /// has none, or its span is a single frame, so its instances stay put.
    struct CachedArmature
    {
        std::string xml;
        std::shared_ptr<fla::IKArmature> armature;
        std::map<std::string, int> joints;
        unsigned revision = 0;
        bool parsed = false;
    };
    const CachedArmature* symbolArmatureOf(const fla::Frame* frame);
    std::map<const fla::Frame*, CachedArmature> _armatureCache;
    /// Where an instance of an armature of symbols shows \a offset frames
    /// into its pose span; false when it is not in one that moves.
    bool armatureTransform(const fla::Frame* frame, const fla::Element* element, int offset, fla::Transform& shown);
    /// The same for \a element at the playhead, on the timeline shown.
    bool armatureHere(const fla::Element* element, fla::Transform& shown);
    /// The shapes a boned shape on springs draws in place of its own, by
    /// the shape each stands for: its container's shapes on one frame,
    /// bent again where the springs swing the bones.
    using ShapeSwap = std::map<const fla::Shape*, std::unique_ptr<fla::Shape>>;
    /// Those for \a container (on the pose frame \a pose) showing frame
    /// \a frameOffset of its symbol; null when no spring moves it. Kept
    /// until the document changes.
    const ShapeSwap* sprungShapes(const fla::Frame& pose, const fla::SymbolInstance& container, int frameOffset);
    struct SprungShapes
    {
        std::string xml;
        std::shared_ptr<fla::IKArmature> armature;
        std::map<int, ShapeSwap> frames;
    };
    std::map<const fla::Frame*, SprungShapes> _sprungShapes;
    unsigned _sprungRevision = 0;
    /// While a boned shape's container draws, the shapes it draws instead.
    const ShapeSwap* _shapeSwap = nullptr;

    /// Bone corrections (bone_corrections.h): the armatures driving them,
    /// read once until the document changes.
    fla::corrections::Rig& correctionRig();
    /// The shapes \a container (on the pose frame \a pose) draws at frame
    /// \a frameOffset of its symbol, moved by its shape corrections, over
    /// \a under (the springs' swap, or null); \a under itself when it has
    /// none. Kept until the document changes.
    const ShapeSwap* correctedShapes(const fla::Frame& pose, const fla::SymbolInstance& container, int frameOffset,
        const ShapeSwap* under);
    std::unique_ptr<fla::corrections::Rig> _correctionRig;
    std::map<std::pair<const fla::Frame*, int>, ShapeSwap> _correctedShapes;
    unsigned _correctionRevision = 0;
    /// The instance whose corrections are left out while one is drawn.
    const fla::SymbolInstance* _correctionsPaused = nullptr;

    /// The path of the motion guide a frame's layer is guided by, from the
    /// guide layer's strokes as shown at frame \a at of its timeline; null
    /// when it has none. Good until the next call.
    const fla::GuidePath* guidePathOf(const fla::Frame* frame, double at);
    std::map<std::pair<const fla::Layer*, double>, std::pair<std::vector<const fla::Element*>, std::shared_ptr<fla::GuidePath>>>
        _guideCache;

    /// A classic tween's \a tweened transform, carried along the motion
    /// guide of its layer, when it has one, from \a start's place to \a end's
    /// (and turned with it when it orients to the path).
    fla::Transform guidedTransform(const LayerFrame& state, const fla::Element& start, const fla::Element& end,
        const fla::Transform& tweened);

    /// Where an element of an object motion tween is now: its span, how
    /// far in (frames, and TimeScale units), and the motion's state at the
    /// start and now.
    struct MotionHere
    {
        fla::Frame* frame = nullptr;
        int offset = 0;
        double time = 0.0;
        fla::MotionState start;
        fla::MotionState now;
    };
    /// False when \a element is not the object of a motion tween shown now.
    bool motionHere(const fla::Element* element, MotionHere& here);

    struct PathDrag
    {
        fla::Element* element = nullptr;
        fla::Frame* frame = nullptr;
        int index = 0;
        bool key = false;
        int spatial = -1;
        int side = 0;
        QPointF grab;
        std::vector<std::string> children;
        fla::Transform transform;
    };
    PathDrag _pathDrag;

    struct HintDrag
    {
        fla::Frame* tween = nullptr;
        bool start = true;
        int index = -1;
        std::vector<std::pair<std::string, std::string>> before;
    };
    HintDrag _hintDrag;

    /// Brush texture tiles by name, within a budget like the bitmaps'.
    QCache<QString, QImage> _textureTiles{64 * 1024};
    // Share the path cache's implicitly shared brushes across edits. Keys
    // describe the paint, never pointers into the undo history. Cost in KiB.
    QCache<QByteArray, QBrush> _materialBrushes{256 * 1024};

    bool _editMultiple = false;
    /// While the other keyframes of Edit Multiple Frames draw: only layers
    /// with a keyframe at the frame drawn, and not their current one.
    bool _multiKeysOnly = false;
    /// The keyframes of \a layer that Edit Multiple Frames adds, nearest first.
    std::vector<fla::Frame*> multipleFrames(const fla::Layer* layer) const;

    /// While drawing an instance a motion tween colors or filters: the color
    /// effect and filters it has there.
    const fla::Element* _overrideStyleElement = nullptr;
    fla::ColorTransform _overrideColor;
    std::vector<fla::Filter> _overrideFilters;

    /// Layer parenting: the transform a layer's content is placed by, its
    /// parent layer's element as shown, through its own parent in turn.
    /// Identity for a layer with no parent. A frame names its parent by the
    /// parent layer's layerRiggingIndex. The layer's parent propagation
    /// settings leave out the parent's scale, skew or flip. Drawing, hit
    /// testing and the tools all place parented content by this.
    QTransform parentTransform(const fla::Layer* layer, const fla::Frame* frame, fla::LoopType loopType,
        int firstFrame, int depth = 0);
    /// How much of a layer shows for being pinned in a 3D scene, or for
    /// following a layer that is: 1 for any other.
    double pinShows(const fla::Layer* layer, const fla::Frame* frame, fla::LoopType loopType, int firstFrame);
    /// The layer whose camera \a layer is seen by: the 3D scene's that it, or
    /// one it follows, is pinned in, or itself.
    const fla::Layer* filmedWith(const fla::Layer* layer, const fla::Frame* frame, fla::LoopType loopType, int firstFrame);
    /// The frame of its timeline a layer is on, with the part of one a
    /// blurred layer is drawn at.
    double timelineFrameOf(const fla::Layer* layer, const fla::Frame* frame, fla::LoopType loopType, int firstFrame);
    /// The layer a frame follows by layer parenting, or null.
    static const fla::Layer* rigParentOf(const fla::Layer* layer, const fla::Frame* frame);
    /// The parenting chain alone, without a pin of the layer's own.
    QTransform riggedTransform(const fla::Layer* layer, const fla::Frame* frame, fla::LoopType loopType,
        int firstFrame, int depth);
    /// The parenting chain and pins in 3D scenes, without the camera.
    QTransform rigTransform(const fla::Layer* layer, const fla::Frame* frame, fla::LoopType loopType,
        int firstFrame, int depth);
    /// How the scene's multiplane camera shows a layer of the scene, for its
    /// depth, on the frame shown; identity with no camera or the view off.
    QTransform cameraTransform(const fla::Layer* layer);
    /// The camera's color effect on the frame shown, when the scene is seen
    /// through a camera; the identity otherwise.
    fla::ColorTransform cameraColor();
    bool _cameraView = true;

    /// A painted 3D scene as its layer's camera sees it on the frame
    /// shown, over the stage's area.
    void drawScene3D(QPainter& painter, const fla::Layer& layer, const LayerFrame& state);
    /// That picture as it goes on \a painter's device, and where on the stage
    /// it does, from those kept or drawn anew; null when none of it shows.
    struct Scene3DPicture;
    const Scene3DPicture* pictureOfScene3D(QPainter& painter, const fla::Layer& layer, const fla::scene3d::ScenePtr& scene, double at,
        const painted3d::RenderSettings& settings, painted3d::Guide guide, bool onCard, bool skinned, QRectF& place);
    /// What of a painted 3D scene is before a layer that is pinned in it and
    /// cut along that: null when there is nothing, and the scene's layer.
    const Scene3DPicture* beforePinned(QPainter& painter, const fla::Layer* layer, const fla::Frame* frame, fla::LoopType loopType,
        int firstFrame, QRectF& place, QTransform& placed);
    bool _scene3DGuides = true;
    /// While frames are recorded as vectors for an SWF, which has no 3D scenes.
    bool _withoutScene3D = false;
    struct Scene3DPicture
    {
        std::weak_ptr<fla::scene3d::Scene> scene;
        quint64 revision = 0;
        fla::scene3d::Shot shot;
        painted3d::Pose pose;
        QSize size;
        /// The part of it that was drawn.
        QRect part;
        QString how;
        painted3d::RenderSettings settings;
        fla::scene3d::LineStyle style;
        scene3d_picture::Shown shown;
        scene3d_picture::Lines lines;
        /// The drawings before and after, while onion skins show.
        std::vector<scene3d_picture::Shown> skins;
        /// Nothing at all is on it.
        bool empty = false;
    };
    /// The last few drawn, newest first.
    std::vector<Scene3DPicture> _scene3DPictures;

    /// An element drawn with a transform other than its own (an object
    /// motion tween's), set while that element is drawn.
    const fla::Element* _overrideElement = nullptr;
    fla::Transform _overrideTransform;
    /// The resolved frame drawFrame is drawing, for its motion.
    const LayerFrame* _drawnState = nullptr;

    /// How many frames the playhead of the timeline being drawn (or picked
    /// in, or measured) is into the keyframe whose elements are being
    /// visited: a graphic among them is that many frames on from its first
    /// frame.
    int _elapsed = 0;

    /// Sets _elapsed for a frame's elements, and puts it back after.
    struct ElapsedScope
    {
        int& slot;
        int saved;
        ElapsedScope(int& elapsed, int now)
            : slot(elapsed)
            , saved(elapsed)
        {
            slot = now;
        }
        ~ElapsedScope() { slot = saved; }
    };

    /// Asset Warp and deformers: while a puppet or a deformed instance draws
    /// its art, where the warp takes each point of its own space, and the
    /// painter's mapping of that space, so each shape drawn inside can be
    /// taken there, warped and drawn.
    bool _warping = false;
    std::function<fla::Point(const fla::Point&)> _warpMap;
    QTransform _warpBase;
    QTransform _warpBaseInverse;
    /// \a path, in a shape's space, taken by \a toPuppet into the puppet's
    /// space, flattened finely and warped by the pins.
    QPainterPath warpedPath(const QPainterPath& path, const QTransform& toPuppet) const;
    /// Draws a bitmap through the warp, a piece of mesh at a time.
    void drawWarpedPixmap(QPainter& painter, const QPixmap& pixmap) const;
    /// The graphic symbol a stroke is drawn with as a brush, or null.
    const fla::Symbol* brushOf(const fla::StrokeStyle& stroke) const;
    /// A stroke drawn with a brush: the symbol bent along its centerline,
    /// stretched end to end or repeated.
    void drawBrushStroke(QPainter& painter, const PathCacheEntry& entry, const fla::Symbol& brush);

public:
    /// A movie clip's 3D turn and depth, in perspective, as a map in the
    /// space it is placed in, to follow its 2D transform \a placed; the
    /// identity for a flat clip. Part way to \a tweenElement's at
    /// \a progress.
    /// \a depth pushes it back along its own facing: where its extruded
    /// back is (an extruded clip has one even when flat).
    QTransform threeDTransform(const fla::Element* element, const QTransform& placed,
        const fla::Element* tweenElement = nullptr, double progress = 0.0, double depth = 0.0) const;
    /// A corner pin's perspective, as a map in the instance's own space, to
    /// go before its placement; the identity for anything else. Part way to
    ///  tweenElement's pin at  progress.
    QTransform cornerPinTransform(const fla::Element* element, const fla::Element* tweenElement = nullptr,
        double progress = 0.0) const;

private:
    /// A movie clip a timeline shows now, which can cast a shadow on a
    /// turned clip behind it: how far into the stage it is (its Z), what it
    /// tweens to, and its layer's parent transform in the timeline's space.
    struct ShadowCaster
    {
        const fla::SymbolInstance* instance = nullptr;
        const fla::Element* tween = nullptr;
        double progress = 0.0;
        int offset = 0;
        double z = 0.0;
        QTransform layerParent;
    };
    /// The casters of each timeline being drawn, innermost last, gathered
    /// as a timeline starts to draw when the document has lights and
    /// shadows; false when there are none to gather.
    std::vector<std::vector<ShadowCaster>> _shadowCasters;
    bool gatherShadowCasters(const fla::Timeline* timeline, fla::LoopType loopType, int firstFrame);
    /// Those in front of \a receiver, at depth \a z, on its timeline.
    std::vector<const ShadowCaster*> shadowCasters(const fla::SymbolInstance* receiver, double z) const;
    /// \a picture of \a receiver (its device pixels from \a origin, the
    /// receiver's parent space mapped there by \a parentToDevice) darkened
    /// by each caster's shadow from each light.
    void castShadows(QImage& picture, const QPoint& origin, const fla::SymbolInstance* receiver,
        const QTransform& parentToDevice, const std::vector<const ShadowCaster*>& casters,
        const std::vector<fla::threed::Light>& lights, double z);
    /// While a caster is drawn for its shadow: no lights, shadows or
    /// extrusion of its own.
    bool _castingShadow = false;
    /// An extruded clip's edges: the clip drawn again at depths behind its
    /// face, back to front, shaded for its sides by the lights. \a placed
    /// is its 2D transform in its parent's space.
    void drawExtrusion(QPainter& painter, const fla::SymbolInstance& instance, const fla::Element* tween, double progress,
        const QTransform& parentToDevice, const QTransform& placed, const fla::threed::Pose& pose, double depth, int frame,
        fla::LoopType loop);

public:

    /// A shape's strokes as drawn: each run of joined edges of one stroke
    /// style, its centerline in the shape's own space, from its start.
    std::vector<std::pair<QPainterPath, const fla::StrokeStyle*>> strokeRuns(const fla::Shape* shape);

private:

    /// Draws a shape, or, part way through a shape tween to \a tweenShape,
    /// the morph between them. \a ownTransform is the element's transform
    /// as drawn (interpolated during a tween), which the painter already
    /// carries; the morph is built on the stage and brought back through it.
    void drawShape(QPainter& painter, const fla::Shape* shape, const fla::Shape* tweenShape,
        double tweenProgress, const QTransform& ownTransform = QTransform());

    /// Builds a shape's fill and stroke paths without a painter, so drawing and
    /// hit-testing work from the same geometry.
    void buildShapePaths(const fla::Shape* shape, PathCacheList& cacheEntries, bool fillsOnly = false);

    /// The shape's paths in its own coordinate space, building and caching them
    /// on first use.
    const PathCacheList& shapePaths(const fla::Shape* shape);

    // Hit-testing, mirroring the draw traversal so what is pickable matches what
    // is visible.
    void hitTestTimeline(const fla::Timeline& timeline, fla::LoopType loopType,
        int firstFrame, const QTransform& toDocument, const QPointF& documentPos,
        double tolerance, HitResult& result);

    void hitTestElement(fla::Element& element, fla::Frame* frame, fla::LoopType loopType,
        const QTransform& toDocument, const QPointF& documentPos, double tolerance,
        HitResult& result, const fla::Transform* shownTransform = nullptr);

    /// Where an element shows at the playhead, in the space of the timeline
    /// being edited: its content as shown now (a graphic's current frame, not
    /// its first) through the transform it shows with and its layer's
    /// parent. Falls back to its cached bounds when it is not on a frame
    /// that shows.
    struct ElementBox
    {
        QRectF local;
        QTransform placement;
    };
    ElementBox shownElementBox(const fla::Element* element);
    QTransform drawnPlacementOf(const fla::Element* element);
    /// The bounds of what a symbol shows, in its own space, playing as
    /// \a loopType from \a firstFrame.
    QRectF shownSymbolBounds(const fla::Symbol* symbol, fla::LoopType loopType, int firstFrame, int depth);
    /// The bounds of an element in its own space, as it shows now.
    QRectF shownLocalBounds(const fla::Element* element, int depth);

    static bool isNearAnchor(const fla::Shape& shape, const QPointF& localPos, double tolerance);

    // Bounds calculation
    QRectF calculateElementBounds(const fla::Element* element);

    QRectF calculateShapeBounds(const fla::Shape* shape);

    QRectF getElementBounds(const fla::Element* element);

    // Helper methods
    void resetView();

    void drawDocumentBounds(QPainter& painter, const fla::Document* document);

    void drawTimelineBounds(QPainter& painter, const fla::Timeline* timeline);

    void drawElementBounds(QPainter& painter, const fla::Element* element);

    void applyColorTransform(QImage& image, const fla::ColorTransform& colorTransform);

    QRectF calculateSymbolLocalBounds(const fla::Symbol* symbol);

    QRectF calculateElementLocalBounds(const fla::Element* element);

    bool isElementSelected(const fla::DOMElement* element) const;

    bool isElementInsideSymbol(const fla::DOMElement* element, const fla::Symbol* symbol) const;

    bool isElementInsideGroup(const fla::DOMElement* element, const fla::Group* group) const;

    void drawOverlayPoints(QPainter& painter, const fla::Shape* shape);

    /// The dot screen over a selected merge-drawn shape: the fills and
    /// the strokes it is made of, screened in the highlight color.
    void drawShapeHighlight(QPainter& painter, const fla::Shape* shape, const QColor& color);

    /// The bones of the armature on a pose frame, read from the IKTree the
    /// frame keeps, drawn while its art is selected.
    void drawIKBones(QPainter& painter, const fla::Frame& frame, double scale);
    /// Marks the armature's locked bones, and what its bones reach for, \a
    /// into frames into its span.
    void drawBoneGoals(QPainter& painter, const fla::Frame& frame, int into, double scale);

    /// Draws the marks that show what is selected, plus whatever the active tool
    /// wants on top. Runs in document coordinates after the stage is drawn.
    void drawToolOverlay(QPainter& painter);

    /// Draws the document's grid under the artwork, using the spacing and color
    /// the file specifies.
    void drawGrid(QPainter& painter, const fla::Document* document);
};
