#pragma once

#include "tool.h"

#include "../data/point.h"
#include "../edit/brush_stroke.h"
#include "../edit/brush_texture.h"
#include "../edit/region_split.h"

#include <QBrush>
#include <QImage>
#include <QPainterPath>
#include <QPointF>
#include <QPolygonF>
#include <QRect>
#include <QTransform>

#include <memory>
#include <vector>

namespace fla {
class Command;
class CommandStack;
class DrawingStyle;
class Frame;
class RegionSplitter;
class Selection;
class Shape;
}

/// The outline a round brush of \a width leaves along \a points, as a shape
/// filled with \a fill (which the shape takes ownership of). The outline is
/// resolved so it has no self-crossings, and each loop is written with the
/// fill on the correct side for the merge.
fla::Shape* brushOutlineShape(const std::vector<fla::Point>& points, double width,
    bool smooth, fla::Frame* parent, const fla::DrawingStyle& style, bool asFill);

/// The area a brush stroke paints: its tip swept from dab to dab, the hulls
/// gathered with the winding rule, overlapping as they are.
QPainterPath sweptOutline(const std::vector<fla::BrushDab>& dabs, double zoom);

/// A stroke under way, drawn as it grows. Filling the whole sweep again
/// with each move costs as much as the stroke is long (in the web editor
/// a long stroke's thousands of hulls took most of every paint), so on
/// the CPU the dabs that will not change any more are painted once into
/// an image the size of the view, and a paint adds only the tail of the
/// stroke, which still moves with the pen. A dab counts as settled once
/// two paints in a row build it the same; should a settled dab change
/// after all (a taper reaching back, a long stroke resampled) the image
/// starts over. On the GPU the whole sweep is drawn as it is, which is
/// cheap there.
class SweepPreview
{
public:
    /// The next paint starts the stroke over, and the image goes.
    void reset();

    fla::BrushStroke::FilterCache filters;

    /// Fills the sweep of \a dabs, and its \a copies, with the painter's
    /// brush, as one area: where the stroke crosses itself or a copy the
    /// paint does not build up. A textured brush is laid over the finished
    /// area, so its grain costs no more on a long stroke. \a loop is a
    /// closed stroke's inside, filled too; empty for none.
    /// Dabs within \a reach of the pen (settleReach) are never kept, so a
    /// pen pausing does not keep what will change when it goes on.
    void paint(QPainter& painter, const std::vector<fla::BrushDab>& dabs, double zoom,
        const std::vector<QTransform>& copies, double reach, const QPolygonF& loop = {});

private:
    /// Makes the image fit the painter, the copies and the color, starting
    /// over when any changed; false when the painter cannot use one.
    bool prepare(QPainter& painter, const std::vector<QTransform>& copies, const QColor& color);
    /// An area to fill, in the image's pixels: polygons filled together
    /// with the winding rule, and the pixels they can touch.
    struct Piece
    {
        std::vector<QPolygonF> polygons;
        std::vector<QRectF> bounds;
        QRect area;
        Qt::FillRule rule = Qt::WindingFill;
    };
    /// The sweep of \a dabs and its copies, cut into short pieces.
    std::vector<Piece> pieces(const std::vector<fla::BrushDab>& dabs, double zoom) const;
    /// The image pixels \a pieces can touch.
    QRect area(const std::vector<Piece>& pieces) const;
    /// Fills \a pieces into the image, its rows shared out across cores.
    void fill(const std::vector<Piece>& pieces);
    /// Puts back what the last paint's tail was drawn over.
    void restoreTail();

    QImage _image;
    QTransform _transform;
    QSize _pixels;
    qreal _ratio = 1.0;
    QRgb _color = 0;
    std::vector<QTransform> _copies;
    /// The dabs painted into the image for good.
    std::vector<fla::BrushDab> _baked;
    /// The dabs of the last paint, to tell which have settled.
    std::vector<fla::BrushDab> _previous;
    /// The image pixels painted so far.
    QRect _painted;
    /// Where the last tail went, and the pixels under it.
    QRect _tailRect;
    QImage _tailSaved;
    /// The image with a textured brush laid over it, for those that have
    /// one, and what the brush was.
    QImage _shown;
    QBrush _shownBrush;
};

/// A bitmap brush's stroke under way, kept as SweepPreview keeps a vector
/// one: stamps that have settled are pressed once into an image the size of
/// the view, and a paint presses only those near the pen.
class StampPreview
{
public:
    /// The next paint starts the stroke over, and the image goes.
    void reset();

    /// Paints the stroke's \a dabs and \a copies onto a view \a view big, with
    /// the painter's opacity and blend. \a paper is the grain it is seen
    /// through, if any; \a loop and \a reach are as SweepPreview's.
    void paint(QPainter& painter, const QSizeF& view, const fla::DrawingStyle& style,
        const std::vector<fla::BrushDab>& dabs, const std::vector<QTransform>& copies, const QPolygonF& loop,
        const QImage& tip, const QBrush& paper, double reach);

private:
    QImage _image;
    QTransform _toPixels;
    std::vector<QTransform> _copies;
    qint64 _tip = 0;
    /// The stamps in the image for good, and those of the last paint.
    std::vector<fla::BrushDab> _baked;
    std::vector<fla::BrushDab> _previous;
    QRect _painted;
    /// Where the last tail went, and the pixels under it.
    QRect _tailRect;
    QImage _tailSaved;
    /// The image through the paper's grain, and the grain it was.
    QImage _shown;
    QBrush _paper;
};

/// How far behind the pen a stroke's dabs can still change as it goes on,
/// in document units at \a zoom: the smoothing windows reach back some
/// screen pixels, and an end taper as far as it is long. Infinite for a
/// taper in percent, which stretches with the stroke, so nothing settles.
double settleReach(const fla::BrushSettings& settings, double zoom);

/// The brushes: paint a fill along the drag. The stroke is a shape with a
/// fill and no outline, and merges like any other drawing, so passes of one
/// color run together without seams.
///
/// - **Brush**: width from pressure and
///   speed, tapered ends, smoothing, and an elliptical tip with roundness
///   and angle.
/// - **Nib Brush**: a shaped nib,
///   with Use Pressure and Use Tilt, which turns the nib.
/// - **Ink Brush**, Phoenix's own: a stabilizer for steady lines, a
///   pressure response curve, and tilt that broadens the line.
///
/// With a pen the stroke is built from the pen's own readings, position,
/// pressure and tilt together, filtered and evenly spaced, and the tip is
/// swept between them, so the edge stays clean however the readings jitter.
/// The preview is the stroke that will land.
///
/// The brush modes decide where the stroke lands: everywhere (Normal), under
/// the lines (Fills), only on empty stage (Behind), only within the selected
/// fills (Selection) or only within the fill it began in (Inside). The last
/// three cut the stroke down to that area before it is placed.
class BrushTool : public Tool
{
public:
    enum class Kind
    {
        Fluid,
        Classic,
        Ink
    };

    BrushTool(Kind kind, fla::Selection& selection, fla::CommandStack& commandStack,
        const fla::DrawingStyle& style)
        : _kind(kind)
        , _selection(selection)
        , _commandStack(commandStack)
        , _style(style)
    {}

    QString name() const override;
    bool drawsOnStage() const override { return true; }
    bool drawsInLayer() const override { return true; }

    Kind kind() const { return _kind; }

    bool canRefine(PhoenixView& view) const;
    void refineLast(PhoenixView& view);

    /// Draw in timeline coordinates, independent of the active tool and zoom.
    /// Returns an error to the caller instead of opening a dialog.
    QString paintSamples(PhoenixView& view, fla::Frame& frame, const std::vector<fla::BrushSample>& samples);

    QCursor cursor() const override { return Qt::BlankCursor; }

    bool mousePress(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos) override;

    bool mouseMove(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos) override;

    bool mouseRelease(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos) override;

    bool keyPress(PhoenixView& view, QKeyEvent* event) override;

    void paintOverlay(PhoenixView& view, QPainter& painter, double scale) override;

    bool showsSelectionBounds() const override { return false; }

    bool holdsStageStill() const override { return _drawing; }

    void deactivate(PhoenixView& view) override;

private:
    void finish(PhoenixView& view);

    /// The bitmap brush: paints \a dabs into the frame's paint canvas,
    /// making one if the frame has none, growing it to take the stroke.
    struct Stroke;
    void paintBitmap(PhoenixView& view, Stroke& stroke, const std::vector<fla::BrushDab>& dabs, bool refining,
        QString* error = nullptr);
    void previewBitmap(PhoenixView& view, QPainter& painter, const std::vector<fla::BrushDab>& dabs,
        const std::vector<QTransform>& copies, const fla::BrushSettings& brush);
    /// The grain a bitmap stroke is seen through, none without a texture.
    /// \a dabs include the copies', \a count to each.
    QBrush bitmapPaper(PhoenixView& view, const std::vector<fla::BrushDab>& dabs, size_t count, bool filled) const;
    static fla::Shape* vectorShape(const Stroke& stroke, const std::vector<fla::BrushDab>& dabs);

    std::shared_ptr<Stroke> _lastStroke;
    QImage _previewTip;
    QBrush _previewGrain;
    StampPreview _stamps;

    /// The settings of this brush.
    const fla::BrushSettings& settings() const;

    /// The settings as a stroke on \a view uses them: with the size taken
    /// down under a camera zoom when the brush keeps its size on screen.
    fla::BrushSettings effective(PhoenixView& view) const;

    /// Keeps a sample to the ruler guide the stroke began on, if any.
    void addSample(fla::BrushSample sample, bool shift, double zoom, const QTransform& toStage);

    /// The texture the style gives a stroke.
    fla::texture::Spec textureSpec() const;

    /// The bitmap brush's tip: its coverage of \a color, 128 pixels
    /// square, from the soft round tip, a library bitmap or the tip's
    /// outline, with the tip texture on it.
    QImage bitmapTip(PhoenixView& view, const QColor& color, const fla::BrushDab& dab) const;

    /// Adds the pen's readings since the last, or, from a mouse, the
    /// cursor's position at full pressure.
    void takeSamples(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos);

    struct PaintTiles;
    std::weak_ptr<const PaintTiles> _lastTiles;
    std::weak_ptr<const void> _lastPixels;

    Kind _kind;
    fla::Selection& _selection;
    fla::CommandStack& _commandStack;
    const fla::DrawingStyle& _style;

    std::vector<fla::BrushSample> _samples;
    SweepPreview _preview;
    /// With shift held, the stroke keeps to one direction: 1 across, 2 down.
    int _axis = 0;
    /// The ruler guide the stroke began on: 1 a vertical one at _guideAt,
    /// 2 a horizontal one, 0 none.
    int _guideAxis = 0;
    double _guideAt = 0.0;
    /// Whether the stroke under way comes from a pen.
    bool _pen = false;
    bool _drawing = false;
    QPointF _hover;
    bool _hoverValid = false;

    /// For Paint Inside: the shape and the face of its arrangement the
    /// stroke began in, held from the press to the release.
    fla::Shape* _insideShape = nullptr;
    int _insideFace = -1;
    std::unique_ptr<fla::RegionSplitter> _insideRegions;
    /// From that shape's space to the tool's.
    QTransform _insidePlaced;
};

/// The eraser: takes artwork away along the drag, as wide as the
/// eraser size, from merge-drawn shapes. Its modes decide what goes: lines
/// and fills (Normal), fills only (Fills), lines only (Lines), the selected
/// fills only (Selected Fills) or the fill the pass began in (Inside). With
/// the faucet on, a click removes a whole fill or stroke instead.
class EraserTool : public Tool
{
public:
    EraserTool(fla::Selection& selection, fla::CommandStack& commandStack,
        const fla::DrawingStyle& style)
        : _selection(selection)
        , _commandStack(commandStack)
        , _style(style)
    {}

    QString name() const override { return "Eraser"; }
    bool drawsOnStage() const override { return true; }

    QCursor cursor() const override;

    bool mousePress(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos) override;

    bool mouseMove(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos) override;

    bool mouseRelease(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos) override;

    bool keyPress(PhoenixView& view, QKeyEvent* event) override;

    void paintOverlay(PhoenixView& view, QPainter& painter, double scale) override;

    bool holdsStageStill() const override { return _erasing; }

    void deactivate(PhoenixView& view) override;

private:
    void finish(PhoenixView& view);

    /// The faucet's click: the fill or the stroke under it goes.
    void faucet(PhoenixView& view, const QPointF& documentPos);

    fla::Selection& _selection;
    fla::CommandStack& _commandStack;
    const fla::DrawingStyle& _style;

    std::vector<fla::Point> _points;
    /// The pass as the pen gave it, with pressure and tilt.
    std::vector<fla::BrushSample> _samples;
    SweepPreview _preview;
    bool _pen = false;
    void takeSamples(PhoenixView& view, QMouseEvent* event, const QPointF& documentPos);
    /// The eraser's nib, its own or the Nib Brush's.
    fla::BrushSettings nib() const;
    bool _erasing = false;
    QPointF _hover;
    bool _hoverValid = false;

    /// For Erase Inside: where the pass began, as for the brush.
    fla::Shape* _insideShape = nullptr;
    int _insideFace = -1;
    std::unique_ptr<fla::RegionSplitter> _insideRegions;
    /// From that shape's space to the tool's.
    QTransform _insidePlaced;
};
