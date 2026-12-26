#pragma once

#include "painted3d.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

/// Laying a scene out: the shapes there are to build it from, and copying,
/// joining, parting and taking out what is in it, always with its paint.
namespace painted3d {

/// Plain shapes to paint on. Each stands on the ground with the middle of
/// its foot at its own origin.
enum class Shape
{
    Plane,
    Box,
    Ramp,
    Sphere,
    Dome,
    Cylinder,
    Cone,
    Pyramid,
    Ring,
    /// A sphere seen and painted from inside.
    Sky
};
constexpr int kShapes = 10;
const char* shapeName(Shape shape);
/// One of them as a model, \a size units wide.
Model shapeModel(Shape shape, double size);

/// What a placement does to an item's own points, but for the unit of those
/// that a clip moves.
Matrix placed(const Placement& placement);
/// Its axes alone: which ways its own right, up and front go.
Matrix turned(const Placement& placement);
/// \a placement turned by \a degrees about an axis (of length one) through
/// \a pivot, its turn coming out the nearest way round to what it was.
Placement rotated(const Placement& placement, const Vec3& pivot, const Vec3& axis, double degrees);
/// \a placement made \a factor times as large about \a pivot.
Placement resized(const Placement& placement, const Vec3& pivot, double factor);

/// An item to be made of what a model has.
struct NewItem
{
    /// A copy of a whole item, that plays what it does, with paint of its
    /// own or sharing that one's.
    size_t copyOf = 0;
    bool shares = false;
    /// Or else, when there are any, one made of these objects as they stand
    /// now, with its own origin at \a origin.
    std::vector<uint32_t> parts;
    Vec3 origin;
    std::string name;
    Placement home;
};

/// What was taken out of a model: ranges of the numbers its triangles and
/// objects had, in order.
struct Gone
{
    struct Range
    {
        uint32_t first = 0;
        uint32_t count = 0;
    };
    std::vector<Range> triangles;
    std::vector<Range> parts;

    /// The number that \a was has with them out, or -1 for one of them; and
    /// the number one had before.
    static int64_t after(const std::vector<Range>& ranges, uint32_t was);
    static uint32_t before(const std::vector<Range>& ranges, uint32_t is);
};

struct Arranged
{
    Model model;
    /// The paint on what is new, by the numbers from before anything was
    /// taken out.
    std::vector<SurfaceStroke> paint;
    Gone gone;
    /// Where the triangles of objects that were made into another item went,
    /// by the same numbers as the paint.
    struct Moved
    {
        uint32_t first = 0;
        uint32_t count = 0;
        uint32_t to = 0;
    };
    std::vector<Moved> moved;
    /// The strokes, by their place in the painting, that are to go.
    std::vector<size_t> erased;
    /// The paint is all there is, in place of what there was.
    bool whole = false;
};
/// \a model with \a made put after what is there and the items \a removed
/// taken out. Those stay as items with nothing in them, so that the others
/// keep their numbers, and the paint others shared with one goes to the
/// first of those. The items \a apart get paint of their own, like what they
/// shared, or with \a like the paint of that item in place of what they had;
/// they are then to be alike(). The model stands in its pose; \a strokes are on it.
Arranged arranged(const Model& model, const std::vector<SurfaceStroke>& strokes, const std::vector<NewItem>& made,
    const std::vector<size_t>& removed, const std::vector<size_t>& apart = {},
    int64_t like = -1);
/// Whether two items are the same model, so that the paint on one lies on the
/// other as well.
bool alike(const Model& model, size_t one, size_t other);

/// \a model with the first item of \a added, an edited version or another one,
/// in place of \a item and of those that share its paint. The others keep
/// their numbers and all stay where they are. The paint goes over to it as far
/// as there is something near it: \a of says which of the \a strokes each was,
/// and \a lost how many are gone. What is of quite another size, or somewhere
/// else, is brought to the size and place of what it replaces.
Arranged replaced(const Model& model, const std::vector<SurfaceStroke>& strokes, size_t item, const Model& added,
    std::vector<size_t>& of, size_t& lost);

/// Whether there is anything in an item: it wasn't taken out.
inline bool present(const Item& item) { return item.partCount > 0; }

} // namespace painted3d
