#pragma once

#include "command.h"
#include "paint_brushes.h"

#include "../data/lazy_bytes.h"
#include "../data/point.h"
#include "../data/transform.h"
#include "../paint3d/arrange.h"
#include "../paint3d/easel.h"
#include "../paint3d/edges.h"
#include "../paint3d/painter.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace fla {

class CommandStack;
class Document;
class Frame;
class Layer;
class Timeline;

/// Painted 3D scenes in a document. A scene is a model and the strokes
/// painted on it, kept as two files of the document's; a layer shows it. The
/// layer's keyframes are empty, and hold a 3D camera each: where it is, tweened
/// from one to the next, is what the layer shows on a frame. Two layers may
/// show one scene, each through a camera of its own. Only Phoenix documents
/// (.phx) keep scenes; FLA and XFL files leave them out. Free of Qt.
namespace scene3d {

using Attributes = std::vector<std::pair<std::string, std::string>>;

/// Where the 3D camera is: the point it looks at and where it stands from
/// there, in the model's units and in degrees. Turn may go past 360, for a
/// tween that goes round more than once.
struct Shot
{
    painted3d::Vec3 target;
    double distance = 10.0;
    double turn = 30.0;
    double rise = 20.0;
    double roll = 0.0;
    /// The vertical view angle.
    double fov = 45.0;
    /// Which way and how fast, in units a frame, the camera goes through
    /// this keyframe when its path was shaped by hand there. With none it
    /// goes smoothly from the one before to the one after.
    std::optional<painted3d::Vec3> way;

    painted3d::Camera camera(int width, int height) const;
    painted3d::Orbit orbit() const;
    /// Where \a orbit looks from, with this one's roll, turned the way
    /// nearest to this one's turn.
    Shot from(const painted3d::Orbit& orbit) const;
    /// Gone ahead and to the right, looking the same way.
    Shot traveled(double ahead, double right) const;
    /// Turned where it stands, by degrees to the left and down.
    Shot looking(double left, double down) const;
    bool operator==(const Shot& other) const;
    bool operator!=(const Shot& other) const { return !(*this == other); }
};

/// Whether \a layer shows a 3D scene, and the name of the scene.
bool isScene(const Layer& layer);
std::string nameOf(const Layer& layer);

/// Whether a keyframe holds a camera, the camera it holds, and setting it.
bool keyed(const Frame& frame);
Shot shotOf(const Frame& frame);
void setShot(Attributes& attributes, const Shot& shot);

/// The camera on \a frame of a scene's layer: along a smooth path through
/// the keyframes that are tweened, still where they are not. Keyframes that
/// hold no camera, only where models stand, are passed over.
Shot shotAt(const Layer& layer, double frame);
/// The same as a keyframe put in on \a frame holds it, which leaves a path
/// that was shaped by hand as it is.
Shot shotToKey(const Layer& layer, double frame);

/// A keyframe on the path of a camera or a model, to shape the path by.
struct Knot
{
    int frame = 0;
    painted3d::Vec3 at;
    /// Which way and how fast it goes through there, in units a frame, and
    /// whether that was set by hand.
    painted3d::Vec3 way;
    bool bent = false;
    /// How many frames it comes from the keyframe before and goes on to the
    /// next: 0 where it doesn't move.
    int before = 0;
    int after = 0;
};
/// The camera's, where it stands and not what it looks at.
std::vector<Knot> cameraKnots(const Layer& layer);
std::vector<Knot> modelKnots(const Layer& layer, size_t item);
/// Moves the camera or a model on a keyframe by so much, the camera still
/// looking at the same point; or that point; or has the path go through as
/// \a way says, and with none by itself again.
void moveCameraKnot(Attributes& attributes, const painted3d::Vec3& by);
void moveCameraTarget(Attributes& attributes, const painted3d::Vec3& by);
void bendCameraKnot(Attributes& attributes, const std::optional<painted3d::Vec3>& way);
void moveModelKnot(Frame& frame, size_t item, const painted3d::Vec3& by);
void bendModelKnot(Frame& frame, size_t item, const std::optional<painted3d::Vec3>& way);

/// Puts the camera at \a shot on \a frame, as one step: on the keyframe
/// there, or on a new one the span before is tweened to.
void key(CommandStack& commands, Layer& layer, int frame, const Shot& shot);
/// The keyframe on \a frame, holding the camera as it is there: made, or
/// given a camera, when it isn't or has none, and then the camera's keyframe
/// before is tweened to it. Whether it had to be is said in \a made.
Frame* cameraKeyframe(CommandStack& commands, Layer& layer, int frame, bool& made);
/// A keyframe just put in at a frame goes on as the camera did there, which
/// a keyframe that holds only models may stand before.
void goOnAs(const Layer& layer, Frame& frame);

/// The layer whose camera \a layer is seen through: itself, or another
/// scene's layer of its timeline that it follows by name, so that several
/// scenes are filmed as one. What it names has to be there and not lead
/// back to it.
const Layer& cameraLayer(const Layer& layer);
Layer& cameraLayer(Layer& layer);
/// The name followed, or none, and setting it; an empty one stops that.
std::string followedBy(const Layer& layer);
void setFollowed(Attributes& attributes, const std::string& name);
/// Those \a layer could follow.
std::vector<const Layer*> followable(const Layer& layer);

/// The air of a layer's scene: the color far things fade toward, by half
/// every so many units (0 for clear air).
painted3d::RenderSettings airOf(const Layer& layer);
void setAir(Attributes& attributes, const painted3d::RenderSettings& air);

/// How the strokes on a layer look, apart from how they were painted. Its
/// keyframes hold it, and it goes over from one to the next by itself,
/// whatever the camera does there.
struct StrokeLook
{
    /// How thick they are, of what they were painted, and how far they stray
    /// from there, of their width.
    double thickness = 1.0;
    double wobble = 0.0;
    /// How much of the painting is drawn, 0 to 1.
    double drawn = 1.0;
    /// Where the light comes from: round the scene and up over it, in degrees.
    double turn = 48.0;
    double rise = 53.0;
    /// Goes over to the next keyframe's bit by bit, or stays until then.
    bool moves = true;

    bool operator==(const StrokeLook&) const = default;
};
bool strokesKeyed(const Frame& frame);
StrokeLook strokeLookOf(const Frame& frame);
/// The one everything starts with is not written.
void setStrokeLook(Attributes& attributes, const StrokeLook& look);
StrokeLook strokeLookAt(const Layer& layer, double frame);

/// Has the keyframe on \a frame hold it, one made there when there is none.
void keyStrokes(CommandStack& commands, Layer& layer, int frame, const StrokeLook& look);

/// What goes on by itself on a whole layer.
struct StrokeMotion
{
    /// Strokes stray another way every so many frames, or 0 to keep still.
    int boil = 0;
    /// Strokes are drawn all at once, and not one after another.
    bool together = false;
};
StrokeMotion strokeMotionOf(const Layer& layer);
void setStrokeMotion(Attributes& attributes, const StrokeMotion& motion);

/// Drawings, one shown in place of another as on any layer: a keyframe says
/// by its number which shows from there on, 0 for none, and strokes which one
/// they are in. -1 when it says nothing.
int drawingOf(const Frame& frame);
void setDrawing(Attributes& attributes, int drawing);
uint32_t drawingAt(const Layer& layer, double frame);
/// The one shown last before that, and first after it, or 0.
uint32_t drawingBefore(const Layer& layer, double frame);
uint32_t drawingAfter(const Layer& layer, double frame);
/// A number no drawing has yet, and showing one from \a frame on.
int freshDrawing(const Layer& layer, const std::vector<painted3d::SurfaceStroke>& strokes);
void keyDrawing(CommandStack& commands, Layer& layer, int frame, int drawing, const char* name);

/// All of that, and the air, as the scene is drawn with on \a frame.
painted3d::RenderSettings settingsAt(const Layer& layer, double frame);

/// The lines drawn along the edges of a layer's models, over the paint.
struct LineStyle
{
    /// Round their outlines, and where their faces meet at an angle.
    bool outlines = false;
    bool creases = false;
    painted3d::Color color{0.13f, 0.10f, 0.09f};
    /// In the stage's pixels.
    double width = 3.0;
    /// The brush's guid, one of Phoenix's own or the document's, or none for
    /// a plain pen.
    std::string brush;
    /// The models that have none, which each is told by itself.
    std::vector<size_t> without;

    bool any() const { return outlines || creases; }
    bool operator==(const LineStyle&) const = default;
};
LineStyle lineStyleOf(const Layer& layer);
bool modelLined(const Layer& layer, size_t item);
void setModelLined(Attributes& attributes, size_t item, bool on);
void setLineStyle(Attributes& attributes, const LineStyle& style);
/// Those lines as \a camera sees them, in its picture's pixels, the ones on
/// top last. \a document has the brushes that aren't Phoenix's own. The
/// scene's model has to stand as it does then.
std::vector<PaintBrushArt::Piece> drawLines(const Document& document, class Scene& scene, const painted3d::Camera& camera,
    const LineStyle& style, const painted3d::RenderSettings& settings);

/// What shows of a layer's models themselves, apart from the paint.
enum class ModelLook
{
    /// Plain clay while working, and nothing in the movie.
    Plain,
    /// Their own materials while working, and nothing in the movie.
    Materials,
    /// Their materials, under the paint, in the movie too.
    Drawn
};
ModelLook lookOf(const Layer& layer);
void setLook(Attributes& attributes, ModelLook look);

/// Where a model of the scene stands on \a layer, and how it plays, but for
/// its keyframes: as the layer says, or as it came in.
painted3d::Placement placementOf(const Layer& layer, const painted3d::Model& model, size_t item);
void setPlacement(Attributes& attributes, size_t item, const painted3d::Placement& placement);
/// A model may be keyframed. A keyframe of the layer then holds where it
/// stands there, whether it moves on from there to its next or stays until
/// then, and how that is eased (as a tween's, -100 to 100). Its path is its
/// own: the camera's keyframes and other models' don't touch it.
struct ModelKey
{
    painted3d::Placement place;
    bool moves = true;
    double ease = 0.0;
    /// As a Shot's.
    std::optional<painted3d::Vec3> way;
};
bool modelKeyed(const Layer& layer, size_t item);
bool modelKeyOf(const Frame& frame, size_t item, ModelKey& key);
/// The keyframe \a item goes from on \a frame: its last until then, or null.
const Frame* modelKeyBefore(const Layer& layer, size_t item, double frame);
/// Whether \a item begins to play something else on a keyframe.
bool clipSwitched(const Frame& frame, size_t item);
/// Whether the steps of what \a item plays on \a frame can fall in with
/// those of what it played before: both go round, the same way, and are alike
/// enough, as a walk and a run are and a walk and a stand are not. When it is
/// also asked to (Placement::inStep), what it plays begins at the step the
/// other is at, whatever its start, and while one goes over into the other
/// the two keep step, at a pace that goes over as well.
bool canKeepStep(const Layer& layer, const painted3d::Model& model, size_t item, double frame);
/// Whether what \a item plays on \a frame can go by the ground the model
/// covers (Placement::byGround): it is keyframed to move, and plays round
/// and round something that walks on the spot. Its feet then stay where they
/// come down, however the way there is eased, and it stands while the model
/// does. A model is given that with its first keyframe.
bool canGoByGround(const Layer& layer, const painted3d::Model& model, size_t item, double frame);
/// The keyframe since which it plays what it does on \a frame, or null when
/// that is what the layer says.
const Frame* clipSwitchBefore(const Layer& layer, size_t item, double frame);
/// A keyframed model may turn to face the way it goes, its own turn then
/// counted from there; a model faces forward along z. How far that turns it
/// on \a frame, in degrees: 0 for one that doesn't. poseAt() adds it.
bool facesItsWay(const Layer& layer, size_t item);
void setFacesItsWay(Attributes& attributes, size_t item, bool on);
/// A model may be locked, so that nothing picks it up while the scene is
/// laid out: the ground, say.
bool modelLocked(const Layer& layer, size_t item);
void setModelLocked(Attributes& attributes, size_t item, bool on);
double headingAt(const Layer& layer, size_t item, double frame);
/// A model may stay on the ground another one is, however its path goes:
/// the middle of its foot is then on the highest of that one there. Which
/// that is, or -1; and whether \a ground can be one: no clip bends it.
int groundOf(const Layer& layer, size_t item);
void setGround(Attributes& attributes, size_t item, int ground);
bool canBeGround(const painted3d::Model& model, size_t ground);
/// Where a model stands on \a frame, but for facing its way, and what it
/// plays then.
painted3d::Placement placementAt(const Layer& layer, const painted3d::Model& model, size_t item, double frame);

/// Each one step to undo. Puts a model at \a to on \a frame: on a keyframe
/// there when it is keyframed, or else for the whole layer. What it plays
/// changes from where it last began to play something.
void place(CommandStack& commands, Layer& layer, const painted3d::Model& model, size_t item, int frame, const painted3d::Placement& to,
    const char* name = "Place 3D Model");
/// The same for several, as one step.
using Placements = std::vector<std::pair<size_t, painted3d::Placement>>;
void place(CommandStack& commands, Layer& layer, const painted3d::Model& model, int frame, const Placements& to, const char* name = "Place 3D Models");
/// Keyframes a model as it stands on \a frame, or takes that away again;
/// with its last keyframe gone it stands where it was on that.
void keyModel(CommandStack& commands, Layer& layer, const painted3d::Model& model, size_t item, int frame);
void unkeyModel(CommandStack& commands, Layer& layer, const painted3d::Model& model, size_t item, int frame);
/// Takes all of them away: it stands as it did on \a frame.
void unkeyModelWholly(CommandStack& commands, Layer& layer, const painted3d::Model& model, size_t item, int frame);
/// How it goes on from its keyframe on \a frame.
void setModelWay(CommandStack& commands, Layer& layer, size_t item, int frame, bool moves, double ease);
/// Has what a model plays be chosen anew from \a frame on, or not. It goes
/// over from what it played before in a few frames, both playing meanwhile.
constexpr double kBlend = 6.0;
void switchClip(CommandStack& commands, Layer& layer, const painted3d::Model& model, size_t item, int frame, bool on);

/// A model while a hand or a field moves it, before that is a step.
struct HeldModel
{
    const Layer* layer = nullptr;
    size_t item = 0;
    painted3d::Placement place;
};
/// Where a model stands on \a frame with all of that: turned its way and
/// on its ground. \a place is as placementAt() has it.
painted3d::Placement standingAt(const Layer& layer, const painted3d::Model& model, size_t item, double frame, painted3d::Placement place);
/// How all of them are on \a frame.
painted3d::Pose poseAt(const Layer& layer, const painted3d::Model& model, double frame, double frameRate, const HeldModel* held = nullptr);

/// A layer of 2D art may be pinned to a place in a 3D scene of its timeline:
/// it then goes where the place goes on the stage, larger as that comes
/// nearer and turned as the camera rolls. What is on the layer is kept as it
/// was drawn; this is over all of it, as a layer's parent is.
struct Pin
{
    /// The scene's layer, by name.
    std::string layer;
    /// The place: on a triangle of the models, wherever that goes, or a
    /// point of its own in the scene.
    bool onModel = false;
    uint32_t triangle = 0;
    double u = 0.0;
    double v = 0.0;
    painted3d::Vec3 at;
    /// What point of the layer lies there, and which way up the layer was
    /// drawn, in degrees.
    Point from;
    double angle = 0.0;
    /// Whether the layer grows and shrinks with how far off the place is.
    /// Its size is then how many pixels to a unit there it was drawn for,
    /// and otherwise how many times as large it always is.
    bool grows = true;
    double size = 1.0;
    /// Whether it goes when a model hides the place.
    bool hides = true;
    /// The layer is cut along what is drawn in front of the place instead.
    bool cut = false;
};
bool pinOf(const Layer& layer, Pin& pin);
/// Pins a layer, or with null takes that away.
void setPin(Attributes& attributes, const Pin* pin);
/// The scene's layer that \a layer is pinned in, or null: it isn't, or the
/// scene is gone, and it shows as drawn.
const Layer* pinnedIn(const Layer& layer);
/// Those it could be pinned in, the first below it first.
std::vector<const Layer*> pinnable(const Layer& layer);
/// What being pinned does to the layer on \a frame, from its art to the
/// scene's stage, and how much of it shows: less as the place goes behind
/// something, and nothing once it has, or when it is behind the camera.
struct Pinned
{
    Transform transform;
    double shows = 1.0;
};
Pinned pinnedAt(const Document& document, const Layer& layer, double frame);
/// Whether \a layer is cut along what is before its place.
bool cutsPinned(const Layer& layer);
/// Has \a settings show only what is before that place on \a frame, object
/// by object, but for what the place is on: that and what it stands in the
/// middle of go by how near each stroke is, or not at all. False when the
/// place is behind the camera.
bool beforePlace(const Document& document, const Layer& layer, double frame, painted3d::RenderSettings& settings);
/// Has \a pin hold to what shows at \a at on the scene's stage on
/// \a frame, or where nothing does to the point there as far off as what
/// the camera looks at. The layer stays as \a now has it on that frame.
/// False when the scene can't be read.
bool pinTo(const Document& document, const Layer& scene, double frame, const Point& at, const Transform& now, Pin& pin);
/// Has it grow with nearness or not from now on, as large on \a frame as it is.
void setGrows(const Document& document, const Layer& layer, double frame, bool grows, Pin& pin);

/// A scene as it is worked on: shared by all that show or paint it. The
/// model stands as the last to use it posed it, so each poses it first.
class Scene
{
public:
    Scene(std::string name, std::shared_ptr<painted3d::Model> model, std::vector<painted3d::SurfaceStroke> strokes = {});

    const std::string name;
    std::shared_ptr<painted3d::Model> model;
    painted3d::Painting painting;

    /// Goes on with \a model, one with more in it or less.
    void take(std::shared_ptr<painted3d::Model> model);

    /// Says that the strokes from \a first on are not as they were.
    void changed(size_t first);
    /// Goes up with every change.
    uint64_t revision() const { return _revision; }

    HeldModel held;
    /// The edges of the model's items, for its lines, and whose they are.
    std::vector<painted3d::ModelEdges> edges;
    std::shared_ptr<const painted3d::Model> edgesOf;

    /// What draws it, and the first stroke that has not been handed to it.
    std::unique_ptr<painted3d::Painter> painter;
    /// It is only there until a graphics card is.
    bool standIn = false;
    size_t unseen = 0;

private:
    uint64_t _revision = 1;
};
using ScenePtr = std::shared_ptr<Scene>;

/// The scene \a name of \a document, read when first asked for. Null when
/// it isn't there or can't be read.
ScenePtr find(const Document& document, const std::string& name);
/// The scene \a layer shows, or null.
ScenePtr find(const Document& document, const Layer& layer);

/// Why a scene that isn't found isn't.
std::string whyNot(const Document& document, const std::string& name);

/// Whether a file of a document's is a scene's.
bool isSceneFile(const std::string& path);
/// The scenes' attributes, which FLA files leave out.
bool isSceneAttribute(const std::string& name);
/// Takes out the files of scenes no layer shows. Only for a document just
/// read: undo could want them back.
void dropUnused(Document& document);

/// A layer for \a scene, \a frames long, that sees all of it. The caller owns it.
Layer* newSceneLayer(const Timeline& timeline, const Scene& scene, int frames);

/// A scene of \a document's own from a model, not in it yet; \a model is
/// brought to a workable size and kept as it will be read back.
ScenePtr make(const Document& document, painted3d::Model model, std::vector<painted3d::SurfaceStroke> strokes, std::string& error);

/// The scene's model with \a added in it, with the middle of its foot at
/// \a at. It keeps its own size unless that is too large or too small for a
/// view \a view units high there.
std::shared_ptr<painted3d::Model> withModel(const Scene& scene, const painted3d::Model& added, const painted3d::Vec3& at,
    double view, std::string& error);

/// Gives a scene another model: one more, brought in.
class AddModelCommand : public Command
{
public:
    AddModelCommand(Document* document, ScenePtr scene, std::shared_ptr<painted3d::Model> model);
    void redo() override { take(_after); }
    void undo() override { take(_before); }
    std::string name() const override { return "Add 3D Model"; }

private:
    void take(const std::shared_ptr<painted3d::Model>& model);

    Document* _document;
    ScenePtr _scene;
    std::shared_ptr<painted3d::Model> _before;
    std::shared_ptr<painted3d::Model> _after;
};

/// Gives an item another name. That is all that changes in the model, so it
/// is done where the model is, and nothing drawn of it has to be made again.
class RenameModelCommand : public Command
{
public:
    RenameModelCommand(Document* document, ScenePtr scene, size_t item, std::string to);
    void redo() override { swap(); }
    void undo() override { swap(); }
    std::string name() const override { return "Rename 3D Model"; }

private:
    void swap();

    Document* _document;
    ScenePtr _scene;
    size_t _item;
    /// The one it doesn't have.
    std::string _other;
};
/// False when it is called that already, or \a name is empty.
bool renameModel(CommandStack& commands, Document& document, const ScenePtr& scene, size_t item, const std::string& name);

/// The layers of \a document that show \a scene.
std::vector<Layer*> layersOf(const Document& document, const Scene& scene);
/// The middle of an item's foot, among its own points.
painted3d::Vec3 footOf(const painted3d::Model& model, size_t item);
/// \a name, or with a number after it when an item has it.
std::string freeName(const painted3d::Model& model, const std::string& name);

/// The scene's model with a shape in it, \a size units wide, standing at \a at.
std::shared_ptr<painted3d::Model> withShape(const Scene& scene, painted3d::Shape shape, double size, const painted3d::Vec3& at);

// Each of these is one step to undo. A model that is taken out leaves its
// number behind, so that the others keep theirs.

/// A copy to be made of an item: moved by so much, and turned and resized
/// about its foot.
struct Copy
{
    size_t of = 0;
    painted3d::Vec3 by;
    double turn = 0.0;
    double scale = 1.0;
    /// Which way its up goes then, of length one: away from a slope it
    /// stands on.
    painted3d::Vec3 up{0.0, 1.0, 0.0};
};
/// Copies items with their paint, and their keyframes on every layer that
/// shows the scene. With \a share they show the paint of what they are copies
/// of, and what is painted on one of them is on all. Gives the numbers of the
/// copies.
std::vector<size_t> duplicate(CommandStack& commands, Document& document, const ScenePtr& scene, const std::vector<Copy>& copies,
    const char* name = "Duplicate 3D Models", bool share = false);
/// Has items share the paint of the last of them, in place of what they had.
/// False when they are not all the same model, or share it already.
bool sharePaint(CommandStack& commands, Document& document, const ScenePtr& scene, const std::vector<size_t>& items);
/// Gives items that share their paint a copy of it to themselves. False when
/// none of them do.
bool unsharePaint(CommandStack& commands, Document& document, const ScenePtr& scene, const std::vector<size_t>& items);
/// Takes items out with their paint. The model stands as it does where 2D
/// layers pinned to them are to stay. False when nothing would be left.
bool remove(CommandStack& commands, Document& document, const ScenePtr& scene, const std::vector<size_t>& items);
/// Whether an item can be joined with others or parted into its objects: it
/// has no animation and no keyframes that would be lost.
bool canRegroup(const Document& document, const Scene& scene, size_t item);
/// Makes one item of several as they stand now, or one of each of an item's
/// objects. Gives the new ones' numbers, or none when it can't be done.
std::vector<size_t> join(CommandStack& commands, Document& document, const ScenePtr& scene, const std::vector<size_t>& items);
std::vector<size_t> separate(CommandStack& commands, Document& document, const ScenePtr& scene, size_t item);

/// Has \a added, an edited version of an item or something else, in place of
/// it and of those that share its paint, with their placements and keyframes.
/// The paint and what is pinned there go over to it; \a lost says how many
/// strokes had nothing near them any more. False when it can't be used.
bool replaceModel(CommandStack& commands, Document& document, const ScenePtr& scene, size_t item, const painted3d::Model& added,
    size_t& lost, std::string& error);

/// Rearranges a scene's model, and the paint with it.
class ArrangeSceneCommand : public Command
{
public:
    ArrangeSceneCommand(Document* document, ScenePtr scene, painted3d::Arranged arranged, const char* name);
    void redo() override;
    void undo() override;
    std::string name() const override { return _name; }

private:
    Document* _document;
    ScenePtr _scene;
    std::shared_ptr<painted3d::Model> _before;
    std::shared_ptr<painted3d::Model> _after;
    std::vector<painted3d::SurfaceStroke> _paint;
    painted3d::Gone _gone;
    std::vector<size_t> _erased;
    bool _whole = false;
    std::string _name;
    bool _made = false;
};

/// A scene as it was when its layer was copied, to go into any document.
struct HeldScene
{
    std::string name;
    LazyBytes model;
    LazyBytes paint;
};
/// The scenes \a layers show, each once.
std::vector<HeldScene> hold(const Document& document, const std::vector<const Layer*>& layers);
/// Of \a layers those that can go into another document: the ones that show
/// scenes, and the folders they are in.
std::vector<const Layer*> portable(const std::vector<const Layer*>& layers);
/// Puts copies of such layers' scenes into \a document, by commands to undo,
/// and has the layers, not on a timeline yet, show those. A layer that
/// followed the camera of one not among them has its own. False, with
/// nothing done, when a scene can't be read.
bool bring(CommandStack& commands, Document& document, const std::vector<HeldScene>& scenes, const std::vector<Layer*>& layers,
    std::string& error);

/// Puts a scene's files in a document. The layer that shows it is added by
/// a command of its own.
class AddSceneCommand : public Command
{
public:
    AddSceneCommand(Document* document, ScenePtr scene);
    void redo() override;
    void undo() override;
    std::string name() const override { return "Add 3D Scene"; }

private:
    Document* _document;
    ScenePtr _scene;
    std::vector<std::pair<std::string, LazyBytes>> _files;
};

/// A stroke painted, or strokes rubbed out, already done in the scene's
/// painting when it is pushed. Undo goes through the painting's own steps,
/// so every step of the painting has to be pushed.
class PaintSceneCommand : public Command
{
public:
    PaintSceneCommand(Document* document, ScenePtr scene, const char* name);
    void redo() override;
    void undo() override;
    std::string name() const override { return _name; }

private:
    Document* _document;
    ScenePtr _scene;
    std::string _name;
    bool _done = true;
};

} // namespace scene3d

} // namespace fla
