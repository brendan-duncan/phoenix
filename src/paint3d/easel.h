#pragma once

#include "arrange.h"
#include "painted3d.h"

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

/// Painting on a model by hand, apart from the window that shows it.
namespace painted3d {

/// The eye going round a point, as the mouse turns it.
struct Orbit
{
    Vec3 target;
    double distance = 10.0;
    /// Round the model and up over it, in degrees.
    double turn = 30.0;
    double rise = 20.0;
    double fov = 45.0;

    Camera camera(int width, int height) const;
    void rotate(double across, double up);
    /// Moves what is looked at by pixels of a picture \a height tall.
    void pan(double x, double y, int height);
    /// Nearer (below 1) or farther.
    void zoom(double factor);
    /// Goes ahead and to the right by so many units, eye and target alike.
    void travel(double ahead, double right);
    /// How fast to travel: how far off what is straight ahead is, within
    /// reason for a model of this size.
    double pace(const Model& model) const;
    /// Far enough to see all of \a bounds.
    void fit(const Bounds& bounds);
};

/// The brush in the hand.
struct HandBrush
{
    enum class Kind
    {
        /// Paint with the streaks of bristles in it.
        Bristle,
        Flat,
        /// Strokes that grow off the surface: grass, needles, fur.
        Tuft
    };
    Kind kind = Kind::Bristle;
    Color color{0.75f, 0.30f, 0.20f};
    float opacity = 1.0f;
    /// Its width in the picture, in pixels.
    double size = 28.0;
    /// Each stroke takes the model's own color where it begins, instead of
    /// the one above.
    bool modelColor = false;
    /// Paint on the object the stroke begins on and no other.
    bool keepToObject = true;
    enum class On
    {
        Surface,
        /// So many times its own width above the surface, and past its outline.
        Above,
        /// On a level facing the eye, as far off as the model is where the
        /// stroke begins, or where it comes nearest to there.
        Air
    };
    On on = On::Surface;
    double height = 1.0;
    /// What light its strokes show in, and the drawing they are part of.
    SurfaceStroke::Light light = SurfaceStroke::Light::Any;
    uint32_t drawing = 0;
};

/// The strokes painted on one model, and what was done to undo.
class Painting
{
public:
    explicit Painting(const Model& model, std::vector<SurfaceStroke> strokes = {});
    /// Goes on with \a model, which has the triangles there are paint on
    /// where they were.
    void take(const Model& model);

    const std::vector<SurfaceStroke>& strokes() const { return *_strokes; }
    /// How it is seen where a stroke is looked for at a point.
    RenderSettings seen;
    /// The strokes as they are now, which stay so whatever is painted after.
    /// They share their dabs with those, so that going on costs little.
    std::shared_ptr<const std::vector<SurfaceStroke>> snapshot() const { return _strokes; }

    /// A stroke of the brush, seen from \a view: begin() with the pen's first
    /// sample, extend() with each one after and finish(). While it goes on,
    /// its strokes are the last ones and worked out again with every sample,
    /// from strokeStart() on. False when it doesn't begin on the model.
    bool begin(const Camera& view, const HandBrush& brush, const fla::BrushSample& sample);
    void extend(const fla::BrushSample& sample);
    void finish();
    bool painting() const { return _painting; }
    size_t strokeStart() const { return _start; }

    /// Rubs out the stroke on top at a point, and gives it, or -1. In one
    /// rub, a stroke that comes to light under another is left alone: only
    /// what was on top before is rubbed out.
    void beginErase();
    int erase(const Camera& view, double x, double y);
    /// False when nothing was.
    bool finishErase();

    /// Another step: rubs out strokes, by their place, or has others in place
    /// of them. They give the first that is different.
    size_t eraseAll(std::vector<size_t> strokes);
    size_t replace(std::vector<std::pair<size_t, SurfaceStroke>> strokes);
    /// Another step: puts strokes after the rest.
    size_t add(std::vector<SurfaceStroke> strokes);

    /// The color at a point: the paint's, or the model's own where it is bare.
    bool colorAt(const Camera& view, double x, double y, Color& color) const;

    /// Another step: the model had \a gone taken out, with the paint on it,
    /// and more put after the rest, with \a added on that. The numbers in
    /// \a added are from before anything was taken out. The painting is then
    /// to take() that model, and after an undo the one before. The strokes
    /// \a erased, by their place, are rubbed out; not when things are gone.
    void arrange(std::vector<SurfaceStroke> added, Gone gone, std::vector<size_t> erased = {});

    /// Another step: has \a strokes in place of all there are, on a model
    /// that is to be taken as after arrange().
    void exchange(std::vector<SurfaceStroke> strokes);

    bool canUndo() const { return _done > 0; }
    bool canRedo() const { return _done < _steps.size(); }
    /// Give the first stroke that is different after it, to hand over again.
    size_t undo();
    size_t redo();

    /// Whether it was changed since it was opened or saved.
    bool changed() const { return _done != _savedAt; }
    /// Writes the strokes (those rubbed out are left out for good) with the
    /// model's path, or reads them for the same model.
    bool save(const std::string& path, const std::string& modelPath, std::string& error);
    /// The model a painting is on, as it was written.
    static bool modelOf(const std::string& path, std::string& modelPath, std::string& error);
    bool open(const std::string& path, std::string& error);

private:
    struct Step
    {
        /// Strokes added at the end, or those rubbed out.
        size_t added = 0;
        std::vector<SurfaceStroke> kept;
        std::vector<size_t> erased;
        /// Those put in place of others, or while it is done the others.
        std::vector<std::pair<size_t, SurfaceStroke>> replaced;
        /// What the model lost, the strokes that went with it, and those
        /// that lost only some of their dabs, as they were.
        Gone gone;
        std::vector<std::pair<size_t, SurfaceStroke>> taken;
        std::vector<std::pair<size_t, SurfaceStroke>> cut;
        /// All the strokes there were, or while it is undone will be.
        std::vector<SurfaceStroke> all;
        bool whole = false;
    };
    void takeOut(Step& step);
    void putBack(Step& step);
    void did(Step step);
    size_t swap(Step& step);
    Color colorUnder(const Camera& view, const fla::BrushSample& sample, double size) const;
    void repaint();
    std::vector<SurfaceStroke>& own();

    const Model* _model;
    std::shared_ptr<std::vector<SurfaceStroke>> _strokes;
    std::vector<Step> _steps;
    size_t _done = 0;
    size_t _savedAt = 0;

    bool _painting = false;
    size_t _start = 0;
    Camera _view;
    HandBrush _brush;
    Hit _touched;
    std::vector<fla::BrushSample> _pen;
    std::vector<size_t> _rubbed;
};

/// Pulls a stroke across a view, as it is seen on \a part: the dab nearest to
/// a point of the picture by so many pixels, and those within \a reach pixels
/// along the stroke less the farther they are, or with 0 all of it. What is
/// on the surface goes over that; what is off it stays as far from the eye.
SurfaceStroke pulled(const Model& model, const Camera& view, const SurfaceStroke& stroke, uint32_t part, double x, double y,
    double right, double down, double reach);

/// Where the dabs of a stroke are seen on \a part, leaving out those behind
/// the eye.
std::vector<fla::Point> seenAlong(const Model& model, const Camera& view, const SurfaceStroke& stroke, uint32_t part);

/// Strokes as bytes, those rubbed out left out, and back again for the model
/// they are on; and a model, its points as floats. Its items may be given
/// other \a names than they have.
std::string encodePainting(const std::vector<SurfaceStroke>& strokes, size_t triangles, const std::string& modelPath = {});
bool decodePainting(std::string_view bytes, const Model& model, std::vector<SurfaceStroke>& strokes, std::string& error);
std::string encodeModel(const Model& model, const std::vector<std::string>* names = nullptr);
bool decodeModel(std::string_view bytes, Model& model, std::string& error);

/// Brings a model of any units to a size the brush's allowances suit: ten
/// across when it is under two or over twenty thousand. Left alone otherwise.
void settleSize(Model& model);

} // namespace painted3d
