#pragma once

#include "vec3.h"

#include <cstdint>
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

    size_t pointCount() const { return points.size() / 3; }
    /// The points \a time seconds into a clip, or as the model was made for
    /// -1. \a out has room for pointCount().
    void pose(int clip, double time, Vec3* out) const;
    /// Which way round a body is: under 0 when it is mirrored.
    double handedness(const Body& body) const;
    /// Whether every number in it that points at something else does.
    bool sound() const;

private:
    std::vector<Matrix> places(const Clip* clip, double time, std::vector<std::vector<float>>& weights) const;
};

} // namespace painted3d
