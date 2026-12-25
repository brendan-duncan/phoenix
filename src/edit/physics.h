#pragma once

#include "../data/point.h"

#include <functional>
#include <vector>

namespace fla::physics {

/// Simple simulations behaviors ask for. Each runs from its first frame every
/// time it is asked, so any frame comes out the same whichever frame was
/// shown before it. Free of Qt.

using Line = std::vector<Point>;
using Lines = std::vector<Line>;

/// A round body thrown among lines. Speeds are in pixels a second, y down.
struct Throw
{
    double x = 0.0;
    double y = 0.0;
    double vx = 0.0;
    double vy = 0.0;
    double radius = 20.0;
    /// How much of its speed it keeps bouncing straight off (0 to 1), and
    /// how hard surfaces grip it (0 slides freely).
    double bounce = 0.5;
    double friction = 0.3;
    double gravity = 800.0;
    double wind = 0.0;
    double drag = 0.0;
    /// Turned by the surfaces it touches, as a ball is; otherwise it slides.
    bool roll = true;
};

struct Thrown
{
    double x = 0.0;
    double y = 0.0;
    double vx = 0.0;
    double vy = 0.0;
    /// Degrees, clockwise.
    double rotation = 0.0;
    /// Times it has bounced.
    int hits = 0;
};

/// Where \a body is \a frames frames after it is let go, at \a frameRate.
/// \a surfaces gives the lines on a frame (from 0), or null for none; lines
/// that match from one frame to the next carry what they touch along.
Thrown thrown(const Throw& body, int frames, double frameRate, const std::function<const Lines*(int frame)>& surfaces);

/// Links end to end, hanging from an anchor: a chain, a rope, hair, a tail.
struct Chain
{
    int links = 8;
    double length = 30.0;
    double gravity = 900.0;
    /// How quickly it stops swinging, per second.
    double damping = 1.0;
    /// How hard each link straightens out behind the one before it, 0 to 1.
    double stiffness = 0.0;
    /// The furthest a link may bend from the one before it, in degrees, at
    /// the first joint and the last; those between are part way.
    double rootLimit = 180.0;
    double tipLimit = 180.0;
    /// The way it points from the anchor at rest, in degrees (90 is down).
    double direction = 90.0;
    /// The first link is held to that way too, turned as the anchor turns.
    bool rooted = false;
};

/// What moves a chain on one frame.
struct ChainFrame
{
    double x = 0.0;
    double y = 0.0;
    /// How far the anchor is turned, in degrees.
    double rotation = 0.0;
    double wind = 0.0;
    /// Where its far end is held, when it is.
    bool held = false;
    double endX = 0.0;
    double endY = 0.0;
};

/// The chain's joints on the last of \a frames, from the anchor to the tip:
/// one more than it has links. It has settled before the first of them.
std::vector<Point> chained(const Chain& chain, const std::vector<ChainFrame>& frames, double frameRate);

} // namespace fla::physics
