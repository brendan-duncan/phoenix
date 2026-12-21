#pragma once

#include "../data/color_transform.h"
#include "../data/transform.h"

#include <string>
#include <utility>
#include <vector>

namespace fla {

class Frame;
class Layer;
class SymbolInstance;
class Timeline;

/// Phoenix's multiplane camera, kept so that other apps can open the file:
/// the camera is a guide layer (which other apps never draw) marked as Phoenix's,
/// its keyframes holding where the camera looks, how far it has moved in
/// (zoom) and its turn; each layer may sit at a depth behind or in front of
/// the stage's plane. Panning moves near layers more than far ones, and
/// moving in grows near layers faster: the parallax of a multiplane
/// camera. At rest (looking at the stage's middle, 100%, unturned) every
/// layer shows as drawn, whatever its depth. Free of Qt.
namespace camera {

/// Where the camera is on one frame: the point of the stage it looks at,
/// its zoom in percent, its turn in degrees, and the color effect over
/// everything it sees (brightness, tint, alpha or advanced, as an
/// instance's).
struct State
{
    double x = 0.0;
    double y = 0.0;
    double zoom = 100.0;
    double rotation = 0.0;
    ColorTransform color;
};

/// The distance from the camera to the stage's plane, in pixels: a layer
/// this deep moves half as much as the stage when the camera pans.
constexpr double kFocal = 1000.0;

/// Whether \a layer is a Phoenix camera layer.
bool isCamera(const Layer& layer);

/// The scene's camera layer, or null.
Layer* cameraOf(const Timeline& timeline);

/// The FLA's own camera, which Phoenix plays as it plays its own: a layer
/// of type camera, on while the timeline has cameraLayerEnabled. Each of
/// its keyframes holds an instance of the camera, classic tweened from one
/// to the next: where it is placed is where the camera looks, shrinking it
/// moves the camera in (at half size the picture is twice as big), turning
/// it turns the camera, and its color effect is over what the camera sees.
/// A layer attached to the camera (attachedToCamera) stays on the screen as
/// drawn, out of its reach: not moved, zoomed, turned or colored.
bool isFileCamera(const Layer& layer);
bool attached(const Layer& layer);

/// The camera the scene is seen through: its Phoenix camera layer, or else
/// the FLA's own camera layer while it is on; null when it has neither.
Layer* filmingOf(const Timeline& timeline);

/// The camera on \a frame of \a timeline (stage \a width by \a height),
/// tweened between its keyframes where they are tweened. A camera with no
/// keyframe yet looks at the stage's middle.
State stateAt(const Timeline& timeline, int frame, double width, double height);

/// A camera keyframe's state, and setting it in a frame's attributes. A
/// keyframe of the FLA's camera layer is read from its instance.
State stateOf(const Frame& frame, double width, double height);

/// The camera's instance on a keyframe of the FLA's camera layer, or null;
/// and the matrix it has for \a state (its color effect is the state's
/// color).
SymbolInstance* fileCameraOf(const Frame& frame);
Transform fileTransformOf(const State& state);
void set(std::vector<std::pair<std::string, std::string>>& attributes, const State& state);

/// A layer's depth in pixels (0 for the stage's plane; more is farther).
double depthOf(const Layer& layer);
void setDepth(std::vector<std::pair<std::string, std::string>>& attributes, double depth);

/// How the camera shows a layer at \a depth: stage coordinates of what is
/// drawn to stage coordinates of the picture. False when the layer is
/// behind the camera and so not seen.
bool view(const State& state, double depth, double width, double height, Transform& out);

/// Solve a camera whose depth-zero image maps by the given similarity.
/// Reject perspective, reflections, shear, or a zoom the camera cannot represent.
bool matchView(const Transform& matrix, double width, double height, State& state);

/// A new camera layer for \a timeline, \a frames long, at rest. The caller
/// owns it.
Layer* newCameraLayer(const Timeline& timeline, int frames, double width, double height);

} // namespace camera

} // namespace fla
