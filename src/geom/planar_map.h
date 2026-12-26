#pragma once

#include "curve.h"

#include <cstdint>
#include <map>
#include <unordered_map>
#include <utility>
#include <vector>

namespace fla {

/// A point where pieces of curve meet.
struct MapVertex
{
    Point position;

    /// Half-edges leaving this vertex, sorted by the angle they leave at.
    /// Walking faces depends on that order.
    std::vector<int> outgoing;
};

/// A piece of curve, traveled in one direction.
///
/// Every piece appears twice, once each way. Which side a fill is on is a
/// property of the direction, which is exactly what `fillStyle0` and
/// `fillStyle1` record in the file format.
struct HalfEdge
{
    int from = -1;
    int to = -1;

    /// The same piece traveled the other way.
    int twin = -1;

    /// The next half-edge around the same face.
    int next = -1;

    int face = -1;

    /// Geometry, oriented from `from` to `to`.
    Curve curve;

    /// Which input curve this piece came from, so styles can be carried across.
    int source = -1;

    /// Other input curves running along the same piece, which `source` was
    /// taken over: usually none.
    std::vector<int> under;

    /// Whether this direction matches the input curve's own. The twin runs the
    /// other way. Styles recorded per side only make sense against a known
    /// direction, so this is what lets them be read back.
    bool forward = true;

    /// The stretch of the input curve this piece is, as parameters on that
    /// curve in its own direction (the same for both twins). Neighboring
    /// pieces of one curve that end up with nothing between them can be
    /// joined back into one piece of the original by these.
    double t0 = 0.0;
    double t1 = 1.0;

    /// The fill on the left of this direction, which is the fill of the face
    /// this half-edge belongs to. The opposite direction carries the fill on the
    /// other side.
    ///
    /// The format stores that pair as `fillStyle1` for the left and
    /// `fillStyle0` for the right. The format does not state which is which;
    /// that was settled by reading real files and checking which way round makes
    /// every face agree with itself.
    int leftFill = -1;
};

/// A region enclosed by half-edges.
struct MapFace
{
    /// One half-edge on the outer boundary; the rest follow through `next`.
    int halfEdge = -1;

    /// One half-edge from each boundary enclosed by this face. A shape drawn
    /// inside another leaves a hole rather than a separate region, and the fill
    /// has to know about it.
    std::vector<int> holes;

    /// The single unbounded face, which is everything outside the drawing.
    bool unbounded = false;

    /// Signed area of the boundary. Bounded faces come out positive.
    double area = 0.0;

    /// What paints this region, or -1 for nothing.
    int fillStyle = -1;
};

/// The arrangement of a set of curves: every crossing becomes a vertex, every
/// piece between crossings becomes a pair of opposite half-edges, and every
/// enclosed region becomes a face.
///
/// This is what merge drawing needs and what a boolean kernel does not give: the
/// faces are the regions a fill can occupy, and the half-edges are where a left
/// and right fill get recorded.
///
/// Coordinates are snapped to the twip grid, which is the resolution the file
/// format stores anyway. That turns "are these two points the same" from a
/// tolerance question into an exact one, which is what keeps the topology
/// consistent.
///
/// Free of Qt.
class PlanarMap
{
public:
    /// One twentieth of a pixel: the grid FLA and SWF files store coordinates on.
    static constexpr double kTwip = 1.0 / 20.0;

    /// Adds a curve to be arranged. Nothing is computed until build(). A curve
    /// with a coordinate that is not a finite number, or one far past anything
    /// the format can store, is left out: it has no place on the twip grid.
    void addCurve(const Curve& curve, int source = -1);

    /// Splits every curve at its crossings, welds coincident points, and builds
    /// the half-edges and faces.
    void build(double tolerance = kTwip / 4.0);

    /// Builds from curves that already meet only at their ends, as a shape
    /// stored in a file (or left by a merge) does: no crossings are looked
    /// for, the ends are welded, and the half-edges and faces built. Much
    /// faster than build() on large shapes. Curves that do cross leave faces
    /// that disagree with the fills recorded on their sides, which a caller
    /// checking those (fillOutlinesFromMap) finds.
    void buildFromPlanar();

    void clear();

    const std::vector<MapVertex>& vertices() const { return _vertices; }

    const std::vector<HalfEdge>& halfEdges() const { return _halfEdges; }

    const std::vector<MapFace>& faces() const { return _faces; }

    /// The unbounded face's index, or -1 before build().
    int unboundedFace() const { return _unboundedFace; }

    /// Rounds a coordinate onto the twip grid.
    static Point snapToTwips(const Point& point);

    /// The half-edges forming a boundary, starting from one of them.
    std::vector<int> cycleFrom(int halfEdge) const;

    /// Every half-edge bordering a face, outer boundary and holes alike, in
    /// index order.
    const std::vector<int>& faceHalfEdges(int face) const;

    /// Whether a point is inside a face: within its outer boundary and outside
    /// every hole.
    bool faceContains(int face, const Point& point) const;

    /// A point strictly inside a face, for asking what covers it. Returns false
    /// for the unbounded face, which has no inside.
    ///
    /// The boundary is flattened finely and a few horizontal lines, kept off
    /// the twip grid, are scanned across it; the point is the middle of the
    /// widest stretch where the boundary winds round, checked against the
    /// exact curves. That stays well inside a thin, concave or holed face,
    /// where a point stepped off one edge can land in a neighbor.
    bool interiorPoint(int face, Point& result) const;

    /// The length of everything bordering a face, holes included.
    double facePerimeter(int face) const;

    /// Whether a face is too thin to see: twice its area over its perimeter,
    /// which is its width for a long strip, falls below \a width. Two curves
    /// that ought to coincide but miss by rounding leave such a face between
    /// them.
    bool isSliver(int face, double width = kTwip) const;

    /// The face across the longest stretch of a face's boundary, which is the
    /// one a sliver belongs with. -1 when nothing borders it but itself.
    int widestNeighbor(int face) const;

    /// The fill each face ended up with, assigned by attributeFills().
    int faceFill(int face) const;

    /// The face containing a point, or -1 when it falls outside everything.
    int faceAt(const Point& point) const;

    /// The fill painted where a point falls, or -1 for nothing. This is what a
    /// paint bucket asks, and what a merge asks of the drawing underneath.
    int fillAt(const Point& point) const;

    void setFaceFill(int face, int fillStyle);

private:
    struct Input
    {
        Curve curve;
        int source = -1;
        double t0 = 0.0;
        double t1 = 1.0;
    };

    /// Finds or creates the vertex at a snapped position.
    int vertexAt(const Point& snapped);

    /// Cuts every input curve at its crossings with the others and with itself.
    std::vector<Input> splitAtCrossings(double tolerance) const;

    void buildHalfEdges(const std::vector<Input>& pieces);

    void sortOutgoingEdges();

    void linkFaces();

    /// A box round some curves' control points, which the curves never leave.
    struct Bounds
    {
        double left = 0.0;
        double top = 0.0;
        double right = 0.0;
        double bottom = 0.0;
        bool empty = true;

        void add(const Curve& curve);

        /// Whether a horizontal ray cast from \a point can meet anything
        /// inside: false only when it passes above, below or to the right of
        /// the box, by a margin wider than evaluating a curve can stray.
        bool rayCanHit(const Point& point) const;
    };

    /// A closed run of half-edges, found by following `next`.
    struct Cycle
    {
        std::vector<int> edges;
        /// Positive for a region, negative for a boundary seen from outside.
        double area = 0.0;
        Bounds bounds;
    };

    std::vector<Cycle> collectCycles() const;

    /// Whether a point falls inside the region a cycle encloses.
    bool cycleContains(const Cycle& cycle, const Point& point) const;

    /// The same for the boundary through \a halfEdge, without collecting it.
    bool boundaryContains(int halfEdge, const Point& point) const;

    /// Where \a curve crosses a horizontal ray cast from \a point.
    static int rayCrossings(const Curve& curve, const Point& point);

    /// A point just outside the region a cycle encloses, for asking which face
    /// the cycle sits in. A vertex of the cycle will not do: it lies on the
    /// boundary, where a ray cast can answer either way.
    Point sampleOutside(const Cycle& cycle) const;

    std::vector<Input> _inputs;
    std::vector<MapVertex> _vertices;
    std::vector<HalfEdge> _halfEdges;
    std::vector<MapFace> _faces;

    /// The half-edges of each face, so a face's edges are found without
    /// scanning them all.
    std::vector<std::vector<int>> _faceHalfEdges;

    /// The box round each face's outer boundary; a point outside it cannot be
    /// in the face.
    std::vector<Bounds> _faceBounds;

    struct TwipHash
    {
        size_t operator()(const std::pair<int64_t, int64_t>& key) const
        {
            return std::hash<int64_t>()(key.first) * 1000003u ^ std::hash<int64_t>()(key.second);
        }
    };

    /// Vertex lookup by exact twip coordinates, which is what snapping buys:
    /// welding becomes a dictionary hit rather than a distance search.
    std::unordered_map<std::pair<int64_t, int64_t>, int, TwipHash> _vertexLookup;

    int _unboundedFace = -1;
};

} // namespace fla
