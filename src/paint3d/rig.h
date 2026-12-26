#pragma once

#include "vec3.h"

#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace painted3d {

/// What makes a model move: the tree of nodes its objects hang from, the
/// skins that bend them, the shapes they morph to, and the clips that play
/// all of it. As in a glTF file.
struct Rig
{
    struct Node
    {
        /// Its place in the list is after its parent's; -1 for none.
        int32_t parent = -1;
        Vec3 move;
        double turn[4] = {0.0, 0.0, 0.0, 1.0};
        Vec3 size{1.0, 1.0, 1.0};
        /// Placed by a matrix instead, which no clip plays.
        bool fixed = false;
        Matrix matrix;
    };
    struct Skin
    {
        std::vector<uint32_t> joints;
        std::vector<Matrix> inverse;
    };
    /// One object's points: how they hang from a node, or from a skin's.
    struct Body
    {
        uint32_t first = 0;
        uint32_t count = 0;
        uint32_t node = 0;
        int32_t skin = -1;
        /// The offsets to each shape, three numbers a point, and how much of
        /// each there is when no clip says.
        std::vector<std::vector<float>> shapes;
        std::vector<float> weights;
    };
    struct Track
    {
        enum class Path : uint32_t
        {
            Move,
            Turn,
            Size,
            Shapes
        };
        enum class Way : uint32_t
        {
            Linear,
            Step,
            Cubic
        };
        uint32_t node = 0;
        Path path = Path::Move;
        Way way = Way::Linear;
        std::vector<float> times;
        /// So many for each time: three, four, or one for each shape. Cubic
        /// ones are in threes: the slope in, the value, the slope out.
        std::vector<float> values;
    };
    struct Clip
    {
        std::string name;
        /// In seconds.
        double length = 0.0;
        std::vector<Track> tracks;
    };

    std::vector<Node> nodes;
    std::vector<Skin> skins;
    std::vector<Body> bodies;
    std::vector<Clip> clips;
    /// Every body's points, three numbers each, and for skins which four
    /// joints pull each point and how much.
    std::vector<float> points;
    std::vector<uint16_t> joints;
    std::vector<float> pulls;

    /// A clip at a moment, or for -1 the model as it was made. When several
    /// are mixed, each takes its share of the place of all before it.
    struct Playing
    {
        int clip = -1;
        double time = 0.0;
        double share = 1.0;
        /// Without going along, when the clip carries the body along itself.
        bool onSpot = false;

        bool operator==(const Playing& o) const { return clip == o.clip && time == o.time && share == o.share && onSpot == o.onSpot; }
    };

    size_t pointCount() const { return points.size() / 3; }
    /// The points \a time seconds into a clip, or as the model was made for
    /// -1. \a out has room for pointCount().
    void pose(int clip, double time, Vec3* out) const { pose({{clip, time, 1.0}}, out); }
    /// The same with one clip going over into another: the nodes are mixed,
    /// not the points, so that what turns keeps its length.
    void pose(const std::vector<Playing>& playing, Vec3* out) const;
    /// How the steps of two clips that go round go together, such as a walk's
    /// and a run's, or a walk's and a gallop's, whose legs swing alike but in
    /// another order. A clip may hold several strides, a stride being both
    /// feet's steps: how many each has, how many strides on in the second
    /// the same moment of one is, and how well they go together, 1 at most.
    struct Steps
    {
        double ofFirst = 1.0;
        double ofSecond = 1.0;
        double on = 0.0;
        double likeness = 0.0;
    };
    /// Nothing for clips no joint moves in. Remembered once worked out.
    std::optional<Steps> steps(int first, int second) const;
    /// How far a clip that is walked on the spot would go in one round, in the
    /// model's own units along the ground, y being up: as far as what is on
    /// the ground is drawn back under the body; or as far as it goes when it
    /// carries the body along itself. Zero for one that doesn't walk.
    /// Remembered as well.
    Vec3 ground(int clip) const { return known(clip).ground; }
    /// How far it carries the body along itself in one round.
    Vec3 carried(int clip) const;
    /// Which way round a body is: under 0 when it is mirrored.
    double handedness(const Body& body) const;
    /// Whether every number in it that points at something else does.
    bool sound() const;

private:
    /// How the nodes are, each against its parent, and the bodies' shapes.
    struct Stance
    {
        std::vector<Node> nodes;
        std::vector<std::vector<float>> weights;
    };
    Stance stance(int clip, double time) const;
    static void mix(Stance& into, const Stance& other, double share);
    static std::vector<Matrix> places(const std::vector<Node>& nodes);
    struct Walk
    {
        Vec3 ground;
        bool carries = false;
    };
    Walk walked(int clip) const;
    Walk known(int clip) const;
    std::optional<Steps> compared(int first, int second) const;

    /// A copy, which may be changed, works them out for itself.
    struct Known
    {
        Known() = default;
        Known(const Known&) {}
        Known& operator=(const Known&)
        {
            of.clear();
            grounds.clear();
            return *this;
        }
        std::mutex mutex;
        std::map<std::pair<int, int>, std::optional<Steps>> of;
        std::map<int, Walk> grounds;
    };
    mutable Known _known;
};

} // namespace painted3d
