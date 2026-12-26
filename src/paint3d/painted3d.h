#pragma once

#include "image.h"
#include "rig.h"
#include "vec3.h"

#include "../edit/brush_stroke.h"

#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

/// Painted 3D (TODO/painted-3d.md): brush strokes painted on a 3D model and
/// filmed by a 3D camera, with the strokes drawn and the model not. How a
/// document keeps them is in edit/scene3d.h. Free of Qt.
namespace painted3d {

struct Bounds
{
    Vec3 low{1e30, 1e30, 1e30};
    Vec3 high{-1e30, -1e30, -1e30};
    void add(const Vec3& p);
    /// How far the nearest and the farthest point of the box are from \a p.
    double nearest(const Vec3& p) const;
    double farthest(const Vec3& p) const;
};

struct Material
{
    std::string name;
    Color color;
    /// The picture on it, which its color tints, and how that goes on past
    /// its edges: a place among the model's images, or -1.
    int32_t image = -1;
    Wrap across = Wrap::Repeat;
    Wrap down = Wrap::Repeat;
    /// Where the picture is less solid than this there is nothing, as in
    /// the space around a leaf: it is seen and painted through. 0 for one
    /// that is all there.
    float cutoff = 0.0f;
};

/// One object of the model (a glTF node with a mesh): a range of triangles.
struct Part
{
    std::string name;
    uint32_t firstTriangle = 0;
    uint32_t triangleCount = 0;
    Bounds bounds;
    /// The least and the most of it along each of a fixed set of directions,
    /// to tell whether it runs into another object.
    std::vector<std::pair<double, double>> reach;
    /// The smaller objects it runs into, whose paint always goes over its.
    std::vector<uint32_t> under;
};

struct SurfaceDab;

struct Triangle
{
    uint32_t a = 0;
    uint32_t b = 0;
    uint32_t c = 0;
    uint32_t material = 0;
    uint32_t part = 0;
};

struct Hit
{
    bool found = false;
    uint32_t triangle = 0;
    /// Where on the triangle: a + u (b - a) + v (c - a).
    double u = 0.0;
    double v = 0.0;
    double distance = 0.0;
};

/// Where an item of the scene stands and how its animation plays.
struct Placement
{
    /// Where its own origin is, its turn about the upright, its tilt forward
    /// and its lean to the side in degrees, and its size.
    Vec3 at;
    double turn = 0.0;
    double tilt = 0.0;
    double lean = 0.0;
    double scale = 1.0;
    /// How many times longer than that it is along its own three axes.
    Vec3 stretch{1.0, 1.0, 1.0};
    bool shown = true;
    /// The clip that plays, or -1; the frame it begins on, how fast it goes
    /// (1 as made, under 0 backward) and whether it goes round again.
    int clip = -1;
    double start = 0.0;
    double speed = 1.0;
    bool loop = true;
    /// How many frames it takes to go over from what it played before.
    double blend = 0.0;
    /// Whether its steps fall in with those of what it played before.
    bool inStep = false;
    /// Whether it steps as far as it goes along the ground instead of by the
    /// clock. Its speed is then against that.
    bool byGround = false;

    bool operator==(const Placement& o) const;
    bool operator!=(const Placement& o) const { return !(*this == o); }
};

/// One model brought into the scene: a range of its objects and points.
struct Item
{
    std::string name;
    uint32_t firstPart = 0;
    uint32_t partCount = 0;
    uint32_t firstPosition = 0;
    uint32_t positionCount = 0;
    /// Its size against the file's.
    double unit = 1.0;
    /// Where it stands until it is moved.
    Placement home;
    /// What moves it, or null.
    std::shared_ptr<const Rig> rig;
    /// The item that it is a copy of and shares the paint of, or
    /// -1. It has the same points and objects as that one, which is itself
    /// no such copy. All their paint is kept on that one's triangles.
    int32_t like = -1;
};

/// How an item is at one moment.
struct ItemPose
{
    Placement place;
    /// How far into its clip it is, in seconds.
    double time = 0.0;
    /// What it is still going over from, the oldest first, and how much of
    /// its own clip there is by now.
    std::vector<Rig::Playing> before;
    double share = 1.0;
    /// As Rig::Playing's.
    bool onSpot = false;

    /// The same but for the moment.
    bool alike(const ItemPose& o) const;
    bool operator==(const ItemPose& o) const { return alike(o) && time == o.time && share == o.share && before == o.before; }
};
using Pose = std::vector<ItemPose>;

/// The guide model, in world space, as it stands in its pose.
class Model
{
public:
    std::vector<Vec3> positions;
    std::vector<Triangle> triangles;
    std::vector<Part> parts;
    std::vector<Material> materials;
    /// The pictures on the materials, where each point lies on them (across
    /// and down, 0 to 1), and a color of each point's own (red in the lowest
    /// byte). Either of the last two is empty when no point has any.
    std::vector<std::shared_ptr<const Image>> images;
    std::vector<float> spots;
    std::vector<uint32_t> tints;
    /// A model with none is given one of all there is.
    std::vector<Item> items;

    /// Works out the bounds and the search tree, after the geometry is set,
    /// and takes the pose it has at home. The positions are then those of
    /// the pose, and atRest() those that were set.
    void prepare();
    const std::vector<Vec3>& atRest() const { return _rest; }
    /// Moves the items; those not given stand at home, at the start of
    /// their clips. Nothing is done for those that stay as they are.
    void pose(const Pose& pose);
    /// Goes up when anything moves, and which it was at for each part.
    uint64_t moved() const { return _moved; }
    uint64_t moved(uint32_t part) const { return _movedAt[part]; }
    /// Where an item that nothing bends stands, from its points at rest: false
    /// when it is hidden or has a rig.
    bool standing(size_t item, Matrix& whole) const;
    /// How much larger a triangle is than at rest, as a length: 0 for one
    /// that is hidden.
    double stretch(uint32_t triangle) const;

    /// The box around all of it that is shown.
    Bounds bounds() const;
    Bounds bounds(const Item& item) const;
    /// The item a part belongs to.
    size_t itemOf(uint32_t part) const;
    /// The parts of copies that show the paint on \a part as well, and
    /// whether there are any such copies in the model.
    const std::vector<uint32_t>& copies(uint32_t part) const { return _copies[part]; }
    bool hasCopies() const { return _hasCopies; }
    /// Whether an item's paint is on others too, or theirs on it.
    bool sharesPaint(size_t item) const;
    /// The nearest triangle along a ray between \a least and \a most, on
    /// \a part alone when it is not negative. With \a frontOnly, faces
    /// turned away from the ray are looked through.
    Hit raycast(const Vec3& origin, const Vec3& direction, double least, double most, int part = -1, bool frontOnly = false) const;
    /// The nearest place on the surface to a point no farther than \a most
    /// from it, on \a part alone when it is not negative.
    Hit nearest(const Vec3& point, double most = 1e30, int part = -1) const;
    /// Has \a dab lie at a point by a triangle, which need not be over it.
    void anchor(SurfaceDab& dab, uint32_t triangle, const Vec3& point) const;
    /// Where a dab is now.
    Vec3 at(const SurfaceDab& dab) const;
    Vec3 normal(uint32_t triangle) const;
    /// Which way each corner of a part's triangles faces, three to a
    /// triangle, rounded where triangles share their points.
    void facing(uint32_t part, std::vector<Vec3>& out) const;
    /// The surface's own color at a place on a triangle, as an eye sees it
    /// that has \a pixel units of the surface to a pixel.
    Color colorAt(uint32_t triangle, double u, double v, double pixel = 0.0) const;
    /// Whether there is nothing there after all, its picture being cut out.
    bool cutAt(uint32_t triangle, double u, double v, double pixel = 0.0) const;

private:
    struct Node
    {
        Bounds bounds;
        uint32_t first = 0;
        uint32_t count = 0;
        uint32_t right = 0;
    };
    Color textureAt(uint32_t triangle, double u, double v, double pixel, float& alpha) const;
    uint32_t build(uint32_t from, uint32_t to);
    void refit(uint32_t part);
    void place(const Item& item, const ItemPose& pose, Vec3* out) const;
    void settle(const std::vector<bool>& items);

    std::vector<Vec3> _rest;
    std::vector<Node> _nodes;
    /// Triangles in tree order, and each part's root.
    std::vector<uint32_t> _order;
    std::vector<uint32_t> _roots;
    Pose _pose;
    uint64_t _moved = 1;
    std::vector<uint64_t> _movedAt;
    std::vector<uint32_t> _itemOf;
    std::vector<std::vector<uint32_t>> _copies;
    bool _hasCopies = false;
};

/// \a model with \a added in it as one more item, standing at \a home.
Model joined(const Model& model, const Model& added, const Placement& home);

/// Reads a model from a glTF file, .glb or .gltf (buffers embedded or beside
/// it): the scene's nodes with their transforms, triangle lists, material
/// names and base colors, and skins, shapes and clips when it is animated. False, with \a error said, when it can't.
bool loadGltf(const std::string& path, Model& model, std::string& error);

/// A perspective camera and the size of the picture it makes, in pixels.
struct Camera
{
    Vec3 eye{0.0, 0.0, 5.0};
    Vec3 target;
    Vec3 up{0.0, 1.0, 0.0};
    /// Turn about the view direction, and the vertical view angle, in degrees.
    double roll = 0.0;
    double fov = 45.0;
    /// Nothing nearer than this is seen, or painted on.
    double nearest = 0.15;
    int width = 1280;
    int height = 720;
    /// When this is only a part of a larger picture, how large that is and
    /// where in it this one has its top left corner.
    int wholeWidth = 0;
    int wholeHeight = 0;
    int left = 0;
    int top = 0;

    /// The same picture so many times as large.
    Camera times(int much) const
    {
        Camera one = *this;
        for (int* each : {&one.width, &one.height, &one.wholeWidth, &one.wholeHeight, &one.left, &one.top})
            *each *= much;
        return one;
    }
    /// That part of the picture, which is a whole one now.
    Camera part(int x, int y, int partWidth, int partHeight) const
    {
        Camera one = *this;
        one.wholeWidth = width;
        one.wholeHeight = height;
        one.left = x;
        one.top = y;
        one.width = partWidth;
        one.height = partHeight;
        return one;
    }
};

/// How many pixels something as large as it is far off takes up in a
/// camera's picture, and where in it, or beside it, the camera points.
double focalOf(const Camera& camera);
double middleX(const Camera& camera);
double middleY(const Camera& camera);

/// Which ways right, down and ahead in a camera's picture are.
struct CameraAxes
{
    Vec3 right;
    Vec3 down;
    Vec3 forward;
};
CameraAxes cameraAxes(const Camera& camera);

struct CameraKey
{
    double time = 0.0;
    Vec3 eye;
    Vec3 target;
    double roll = 0.0;
    double fov = 45.0;
};

/// The camera \a time seconds along smooth curves through \a keys.
Camera cameraAt(const std::vector<CameraKey>& keys, double time, int width, int height);

/// One imprint of the brush, kept by where it is on the model rather than on
/// the stage. It follows its triangle however that moves.
struct SurfaceDab
{
    uint32_t triangle = 0;
    float u = 0.0f;
    float v = 0.0f;
    /// How far off the surface, along the normal.
    float lift = 0.0f;
    /// The tip's size in the model's units, and its turn from the
    /// triangle's first edge in radians.
    float width = 0.0f;
    float height = 0.0f;
    float angle = 0.0f;
};

/// A stroke's dabs. Copies share them until one is changed, so that a painting
/// of many strokes can be kept as it was at a moment for next to nothing.
class SurfaceDabs
{
public:
    SurfaceDabs() = default;
    SurfaceDabs(std::vector<SurfaceDab> dabs)
        : _held(std::make_shared<std::vector<SurfaceDab>>(std::move(dabs)))
    {}

    operator const std::vector<SurfaceDab>&() const { return all(); }
    const std::vector<SurfaceDab>& all() const
    {
        static const std::vector<SurfaceDab> none;
        return _held ? *_held : none;
    }
    size_t size() const { return all().size(); }
    bool empty() const { return all().empty(); }
    const SurfaceDab& operator[](size_t i) const { return (*_held)[i]; }
    const SurfaceDab* data() const { return all().data(); }
    const SurfaceDab& front() const { return _held->front(); }
    const SurfaceDab& back() const { return _held->back(); }
    auto begin() const { return all().begin(); }
    auto end() const { return all().end(); }

    /// To change: a copy of them when others have them too.
    std::vector<SurfaceDab>& own()
    {
        if (!_held)
            _held = std::make_shared<std::vector<SurfaceDab>>();
        else if (_held.use_count() > 1)
            _held = std::make_shared<std::vector<SurfaceDab>>(*_held);
        return *_held;
    }
    void push_back(const SurfaceDab& dab) { own().push_back(dab); }

private:
    std::shared_ptr<std::vector<SurfaceDab>> _held;
};

struct SurfaceStroke
{
    SurfaceDabs dabs;
    Color color;
    float opacity = 1.0f;
    uint32_t part = 0;
    /// Fine streaks drawn along the stroke once it is big enough to show
    /// them, and what they vary by.
    int bristles = 0;
    uint32_t seed = 0;
    /// How much lighter and darker than the stroke the streaks are.
    float grain = 0.4f;
    /// How much of the air's haze the stroke takes: none for a painted sky.
    float haze = 1.0f;
    /// The least a tip is foreshortened to, as a share of its width: 0 lies
    /// flat on the surface as a texture would, 1 always faces the camera.
    float facing = 0.35f;
    /// Stands off the surface (grass, needles), so it shows from behind too.
    bool standing = false;
    /// Erased, but kept so that it can come back.
    bool hidden = false;
    enum class Light : uint8_t
    {
        /// There in any light.
        Any,
        /// Only where its surface is turned away from the light, such as
        /// hatching, or only where it is turned to it.
        Shadow,
        Lit
    };
    Light light = Light::Any;
    /// The drawing it is part of, one of several that are shown in turn, or
    /// 0 to be there all the time.
    uint32_t drawing = 0;
};

/// The dabs of a stroke as they lie on a copy that shares its paint, \a part
/// being where the stroke's own part is there. Those that went on to another
/// item are left out.
void dabsOnCopy(const Model& model, const SurfaceStroke& stroke, uint32_t part, std::vector<SurfaceDab>& out);

struct PaintOptions
{
    /// Paint on this part only, as if the rest were hidden.
    int part = -1;
    /// Paint on this material only, as if the rest were masked off.
    int material = -1;
    /// Keep to this part, but don't paint through what is in front of it.
    int within = -1;
    /// Nothing farther than this is painted on.
    double farthest = 1e6;
    /// Paint this far above the surface, as on a skin over it, and so past
    /// its outline too; 0 for on it.
    double above = 0.0;
    /// Paint on a level facing the camera, this far ahead of it, by a
    /// triangle the paint then goes with; 0 for on the model.
    double air = 0.0;
    uint32_t airBy = 0;
    /// How far off the surface the stroke starts and ends.
    double liftStart = 0.0;
    double liftEnd = 0.0;
    /// How far the stroke may run on past the edge of the surface.
    double overshoot = 0.0;
    /// The deepest step the stroke crosses; a deeper one ends it.
    double jump = 1.0;
    /// The same as a share of the distance; the larger of the two counts.
    double jumpShare = 0.0;
};

/// Paints a pen gesture, in \a view's pixels, on the model: the brush's own
/// dabs, each cast onto the surface under it. The gesture comes back in
/// several strokes when it crosses gaps, and in none when it misses. The
/// smoothing and the dabs' spacing are settled here, once, so nothing about
/// a stroke is worked out again as the camera moves.
std::vector<SurfaceStroke> paint(const Model& model, const Camera& view, const std::vector<fla::BrushSample>& pen,
    const fla::BrushSettings& brush, const PaintOptions& options);

/// Where a ray from the camera meets the skin \a above the surface, on
/// \a part alone when it is not negative; or with none, where it comes
/// nearest to the surface. Not found when that is not ahead.
Hit meetsAbove(const Model& model, const Camera& view, const Vec3& ray, double above, int part = -1);

/// The dabs that say something: a stroke is drawn as the brush swept from each
/// to the next, so those along a straight, even run are left out. Some stay
/// all the same, as what hides a stroke is asked at each.
std::vector<SurfaceDab> thinned(const Model& model, const std::vector<SurfaceDab>& dabs);

/// A filled vector shape in the picture: polygons that all wind one way,
/// whose union is painted.
struct PaintedShape
{
    std::vector<float> points;
    std::vector<uint32_t> ends;
    Color color;
    float opacity = 1.0f;
    uint32_t stroke = 0;
    /// The object it is on: the stroke's, or a copy's that shares its paint.
    uint32_t part = 0;
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;
};

struct RenderSettings
{
    /// Far strokes fade toward this color, by half every hazeHalf units.
    Color haze{0.80f, 0.76f, 0.78f};
    double hazeHalf = 0.0;
    /// Hide strokes behind the model.
    bool occlusion = true;
    /// How thick strokes are, of what they were painted.
    double thickness = 1.0;
    /// How far dabs stray from where they were painted, of their size, and
    /// which way: another number is another way.
    double wobble = 0.0;
    uint32_t boil = 0;
    /// How much of the painting is there, 0 to 1, as it would be painted
    /// again, and the share of the whole that each stroke takes to be drawn:
    /// with 1 they are all drawn at once.
    double drawn = 1.0;
    double each = 0.05;
    /// Where the light comes from.
    Vec3 light{0.45, 0.8, 0.4};
    /// Which drawing shows besides the strokes in none, or with \a alone
    /// without those.
    uint32_t drawing = 0;
    bool alone = false;
    /// Only what is nearer than this to the camera, or with 0 all of it.
    double nearer = 0.0;
    /// What is done with each object then, or with none told by how near it
    /// is: all of it is there, or none, though it hides what is behind it.
    enum class Object : uint8_t
    {
        Nearer,
        Whole,
        None
    };
    std::vector<Object> objects;

    Object ofObject(uint32_t part) const { return part < objects.size() ? objects[part] : Object::Nearer; }
    bool leavesOut(uint32_t part) const { return ofObject(part) == Object::None; }
    /// The farthest that something on an object may be, or 0 for any.
    double nearerOn(uint32_t part) const { return ofObject(part) == Object::Whole ? 0.0 : nearer; }
    bool operator==(const RenderSettings&) const = default;
};

struct RenderStats
{
    double depthMs = 0.0;
    double strokesMs = 0.0;
    size_t strokesDrawn = 0;
    size_t shapes = 0;
    size_t points = 0;
};

/// The model's depths as \a camera sees them, 1 / depth for each pixel and 0
/// where there is nothing.
std::vector<float> depthBuffer(const Model& model, const Camera& camera);
/// Which triangle is seen on each pixel, its number and one, or 0 for none,
/// and those depths.
std::vector<uint32_t> facesSeen(const Model& model, const Camera& camera, std::vector<float>& depths);

/// The model's objects in the order to draw their paint for an eye at
/// \a eye: by their farthest points, the farthest first, but two that run
/// into each other always the larger first. By distance alone the ground and
/// the water in it would change places as the eye moves, and their paint
/// would be seen to restack.
std::vector<uint32_t> objectOrder(const Model& model, const Vec3& eye);

/// The strokes as \a camera sees them, in the order to draw them: objects
/// in objectOrder(), and each object's strokes as painted.
std::vector<PaintedShape> render(const Model& model, const std::vector<SurfaceStroke>& strokes, const Camera& camera,
    const RenderSettings& settings, RenderStats* stats = nullptr);

/// The stroke on top at a point of the picture, or -1 where there is none,
/// and the object it is seen on there.
int strokeAt(const Model& model, const std::vector<SurfaceStroke>& strokes, const Camera& camera, double x, double y,
    uint32_t* part = nullptr, const RenderSettings& settings = {});

/// An RGBA picture, with alpha 0 where nothing was painted.
struct Picture
{
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba;
};

/// The shapes drawn smooth-edged over nothing, or over \a paper.
Picture rasterize(const std::vector<PaintedShape>& shapes, int width, int height, const Color* paper = nullptr);
/// How the model itself is drawn, under the paint.
enum class Guide
{
    None,
    /// As clay, in the light of a lamp by the camera.
    Clay,
    /// In its own colors and pictures, in a soft light that stays put, and
    /// in the air's haze.
    Materials
};
/// The model itself, with alpha 0 where there is none of it.
/// With \a wire, the edges of its triangles as well, about so many pixels
/// wide; with no look, those alone.
Picture guidePicture(const Model& model, const Camera& camera, Guide look = Guide::Clay, const RenderSettings& air = {}, double wire = 0.0);
std::string toSvg(const std::vector<PaintedShape>& shapes, int width, int height);
bool savePng(const Picture& picture, const std::string& path);

} // namespace painted3d
