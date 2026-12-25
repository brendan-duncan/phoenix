#include "painted3d.h"

#include "../util/json.h"
#include "../util/parallel.h"
#include "../util/png_writer.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <numeric>

namespace painted3d {

namespace {

constexpr double kPi = 3.14159265358979323846;

/// How many depths are kept across each pixel, to hide strokes by.
constexpr int kDepthScale = 2;

double axis(const Vec3& v, int k)
{
    return k == 0 ? v.x : k == 1 ? v.y : v.z;
}

double smoothstep(double a, double b, double x)
{
    const double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

/// The same number for the same seed and place, 0 to 1.
double noise(uint32_t seed, uint32_t k)
{
    uint32_t h = seed * 0x9E3779B1u + k * 0x85EBCA77u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return h / 4294967296.0;
}

/// A camera's axes and its scale: points to (right, down, depth), and those
/// to pixels.
struct Lens
{
    Vec3 eye;
    Vec3 right;
    Vec3 down;
    Vec3 forward;
    double focal = 1.0;
    double cx = 0.0;
    double cy = 0.0;

    explicit Lens(const Camera& camera)
        : eye(camera.eye)
        , forward(normalized(camera.target - camera.eye))
        , focal(camera.height * 0.5 / std::tan(camera.fov * kPi / 360.0))
        , cx(camera.width * 0.5)
        , cy(camera.height * 0.5)
    {
        Vec3 side = cross(forward, camera.up);
        if (length(side) < 1e-6)
            side = cross(forward, std::fabs(forward.y) < 0.9 ? Vec3{0, 1, 0} : Vec3{0, 0, 1});
        side = normalized(side);
        const Vec3 below = cross(forward, side);
        const double c = std::cos(camera.roll * kPi / 180.0);
        const double s = std::sin(camera.roll * kPi / 180.0);
        right = side * c + below * s;
        down = below * c - side * s;
    }

    Vec3 turned(const Vec3& d) const { return {dot(d, right), dot(d, down), dot(d, forward)}; }
    Vec3 seen(const Vec3& p) const { return turned(p - eye); }
    Vec3 ray(double x, double y) const { return forward + right * ((x - cx) / focal) + down * ((y - cy) / focal); }
};

/// The directions along a triangle's surface that a dab's turn is kept in.
void surfaceAxes(const Vec3& a, const Vec3& b, const Vec3& c, Vec3& along, Vec3& across, Vec3& normal)
{
    normal = normalized(cross(b - a, c - a));
    along = normalized(b - a);
    across = cross(normal, along);
}

double milliseconds(std::chrono::steady_clock::time_point since)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - since).count();
}

/// Directions objects are told apart along: level ones all round, since most
/// things stand beside each other, and some steeper ones.
const std::vector<Vec3>& sortingDirections()
{
    static const std::vector<Vec3> directions = [] {
        std::vector<Vec3> made{{0.0, 1.0, 0.0}};
        for (int k = 0; k < 24; ++k)
            made.push_back({std::cos(k * kPi / 24.0), 0.0, std::sin(k * kPi / 24.0)});
        for (int k = 0; k < 8; ++k)
            for (const double rise : {0.5, 1.5})
                made.push_back(normalized({std::cos(k * kPi / 4.0), rise, std::sin(k * kPi / 4.0)}));
        return made;
    }();
    return directions;
}

} // namespace

void Bounds::add(const Vec3& p)
{
    low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
    high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
}

double Bounds::nearest(const Vec3& p) const
{
    const Vec3 d{std::max({low.x - p.x, 0.0, p.x - high.x}), std::max({low.y - p.y, 0.0, p.y - high.y}),
        std::max({low.z - p.z, 0.0, p.z - high.z})};
    return length(d);
}

double Bounds::farthest(const Vec3& p) const
{
    const Vec3 d{std::max(std::fabs(low.x - p.x), std::fabs(high.x - p.x)),
        std::max(std::fabs(low.y - p.y), std::fabs(high.y - p.y)),
        std::max(std::fabs(low.z - p.z), std::fabs(high.z - p.z))};
    return length(d);
}

// The model ----------------------------------------------------------------

Vec3 Model::normal(uint32_t index) const
{
    const Triangle& t = triangles[index];
    return normalized(cross(positions[t.b] - positions[t.a], positions[t.c] - positions[t.a]));
}

uint32_t Model::build(uint32_t from, uint32_t to)
{
    const uint32_t index = static_cast<uint32_t>(_nodes.size());
    _nodes.emplace_back();
    Bounds bounds;
    Bounds middles;
    const auto middle = [&](uint32_t i) {
        const Triangle& t = triangles[i];
        return (positions[t.a] + positions[t.b] + positions[t.c]) * (1.0 / 3.0);
    };
    for (uint32_t i = from; i < to; ++i)
    {
        const Triangle& t = triangles[_order[i]];
        bounds.add(positions[t.a]);
        bounds.add(positions[t.b]);
        bounds.add(positions[t.c]);
        middles.add(middle(_order[i]));
    }
    _nodes[index].bounds = bounds;
    if (to - from <= 4)
    {
        _nodes[index].first = from;
        _nodes[index].count = to - from;
        return index;
    }
    const Vec3 size = middles.high - middles.low;
    const int k = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2;
    const uint32_t half = (from + to) / 2;
    std::nth_element(_order.begin() + from, _order.begin() + half, _order.begin() + to,
        [&](uint32_t a, uint32_t b) { return axis(middle(a), k) < axis(middle(b), k); });
    build(from, half);
    const uint32_t right = build(half, to);
    _nodes[index].right = right;
    return index;
}

void Model::prepare()
{
    _nodes.clear();
    _roots.clear();
    _order.resize(triangles.size());
    std::iota(_order.begin(), _order.end(), 0u);
    for (Part& part : parts)
    {
        part.bounds = Bounds();
        for (uint32_t i = 0; i < part.triangleCount; ++i)
        {
            const Triangle& t = triangles[part.firstTriangle + i];
            part.bounds.add(positions[t.a]);
            part.bounds.add(positions[t.b]);
            part.bounds.add(positions[t.c]);
        }
        part.reach.clear();
        for (const Vec3& direction : sortingDirections())
        {
            std::pair<double, double> reach{1e30, -1e30};
            for (uint32_t i = 0; i < part.triangleCount; ++i)
            {
                const Triangle& t = triangles[part.firstTriangle + i];
                for (const uint32_t corner : {t.a, t.b, t.c})
                {
                    const double at = dot(positions[corner], direction);
                    reach = {std::min(reach.first, at), std::max(reach.second, at)};
                }
            }
            part.reach.push_back(reach);
        }
        _roots.push_back(build(part.firstTriangle, part.firstTriangle + part.triangleCount));
    }
    // Two objects that no plane square to one of the directions parts run
    // into each other, or near enough.
    const auto apart = [](const Part& a, const Part& b) {
        for (size_t k = 0; k < a.reach.size(); ++k)
            if (a.reach[k].second <= b.reach[k].first || b.reach[k].second <= a.reach[k].first)
                return true;
        return false;
    };
    const auto size = [](const Part& part) { return length(part.bounds.high - part.bounds.low); };
    for (Part& part : parts)
        part.under.clear();
    for (uint32_t i = 0; i < parts.size(); ++i)
        for (uint32_t j = i + 1; j < parts.size(); ++j)
            if (!apart(parts[i], parts[j]))
                size(parts[i]) >= size(parts[j]) ? parts[i].under.push_back(j) : parts[j].under.push_back(i);
}

Bounds Model::bounds() const
{
    Bounds all;
    for (const Vec3& p : positions)
        all.add(p);
    return all;
}

Hit Model::raycast(const Vec3& origin, const Vec3& direction, double least, double most, int only, bool frontOnly) const
{
    Hit hit;
    hit.distance = most;
    const Vec3 inverse{1.0 / direction.x, 1.0 / direction.y, 1.0 / direction.z};
    const auto crosses = [&](const Bounds& box) {
        double from = least;
        double to = hit.distance;
        for (int k = 0; k < 3; ++k)
        {
            double a = (axis(box.low, k) - axis(origin, k)) * axis(inverse, k);
            double b = (axis(box.high, k) - axis(origin, k)) * axis(inverse, k);
            if (a > b)
                std::swap(a, b);
            // A ray along the box's side gives not-a-number, which these
            // comparisons pass over.
            if (a > from)
                from = a;
            if (b < to)
                to = b;
        }
        return from <= to * (1.0 + 1e-9) + 1e-9;
    };
    uint32_t stack[64];
    const size_t begin = only >= 0 ? static_cast<size_t>(only) : 0;
    const size_t end = only >= 0 ? begin + 1 : parts.size();
    for (size_t p = begin; p < end && p < _roots.size(); ++p)
    {
        int depth = 0;
        stack[depth++] = _roots[p];
        while (depth > 0)
        {
            const uint32_t index = stack[--depth];
            const Node& node = _nodes[index];
            if (!crosses(node.bounds))
                continue;
            if (node.count == 0)
            {
                stack[depth++] = node.right;
                stack[depth++] = index + 1;
                continue;
            }
            for (uint32_t i = node.first; i < node.first + node.count; ++i)
            {
                const Triangle& t = triangles[_order[i]];
                const Vec3 ab = positions[t.b] - positions[t.a];
                const Vec3 ac = positions[t.c] - positions[t.a];
                const Vec3 q = cross(direction, ac);
                const double det = dot(ab, q);
                if (std::fabs(det) < 1e-14 || (frontOnly && det < 0.0))
                    continue;
                const Vec3 s = origin - positions[t.a];
                const double u = dot(s, q) / det;
                if (u < 0.0 || u > 1.0)
                    continue;
                const Vec3 r = cross(s, ab);
                const double v = dot(direction, r) / det;
                if (v < 0.0 || u + v > 1.0)
                    continue;
                const double distance = dot(ac, r) / det;
                if (distance < least || distance >= hit.distance)
                    continue;
                hit.found = true;
                hit.triangle = _order[i];
                hit.u = u;
                hit.v = v;
                hit.distance = distance;
            }
        }
    }
    return hit;
}

// glTF ---------------------------------------------------------------------

namespace {

struct Matrix
{
    /// Column-major, as glTF writes it.
    double m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

    Vec3 map(const Vec3& p) const
    {
        return {m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
            m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]};
    }
    Matrix operator*(const Matrix& o) const
    {
        Matrix out;
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r)
            {
                out.m[c * 4 + r] = 0.0;
                for (int k = 0; k < 4; ++k)
                    out.m[c * 4 + r] += m[k * 4 + r] * o.m[c * 4 + k];
            }
        return out;
    }
    double determinant() const
    {
        return dot(Vec3{m[0], m[1], m[2]}, cross(Vec3{m[4], m[5], m[6]}, Vec3{m[8], m[9], m[10]}));
    }
};

Matrix placement(const json::Value& node)
{
    Matrix out;
    const json::Value& given = node["matrix"];
    if (given.isArray() && given.toArray().size() == 16)
    {
        for (size_t i = 0; i < 16; ++i)
            out.m[i] = given[i].toNumber();
        return out;
    }
    const json::Value& q = node["rotation"];
    const double x = q[size_t(0)].toNumber(0);
    const double y = q[1].toNumber(0);
    const double z = q[2].toNumber(0);
    const double w = q[3].toNumber(1);
    const double r[9] = {1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w), 2 * (x * y - z * w),
        1 - 2 * (x * x + z * z), 2 * (y * z + x * w), 2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)};
    for (size_t c = 0; c < 3; ++c)
    {
        const double scale = node["scale"][c].toNumber(1);
        for (size_t k = 0; k < 3; ++k)
            out.m[c * 4 + k] = r[c * 3 + k] * scale;
        out.m[12 + c] = node["translation"][c].toNumber(0);
    }
    return out;
}

std::vector<uint8_t> fromBase64(const std::string& text, size_t from)
{
    std::vector<uint8_t> out;
    uint32_t bits = 0;
    int held = 0;
    for (size_t i = from; i < text.size(); ++i)
    {
        const char c = text[i];
        int value;
        if (c >= 'A' && c <= 'Z')
            value = c - 'A';
        else if (c >= 'a' && c <= 'z')
            value = c - 'a' + 26;
        else if (c >= '0' && c <= '9')
            value = c - '0' + 52;
        else if (c == '+')
            value = 62;
        else if (c == '/')
            value = 63;
        else
            continue;
        bits = (bits << 6) | static_cast<uint32_t>(value);
        held += 6;
        if (held >= 8)
        {
            held -= 8;
            out.push_back(static_cast<uint8_t>(bits >> held));
        }
    }
    return out;
}

bool readFile(const std::filesystem::path& path, std::vector<uint8_t>& out)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

/// A whole number from the file that has to be an index into something with
/// \a count entries.
bool indexIn(const json::Value& value, size_t count, size_t& out)
{
    const double number = value.toNumber(-1);
    if (!(number >= 0.0) || number >= static_cast<double>(count))
        return false;
    out = static_cast<size_t>(number);
    return true;
}

class GltfReader
{
public:
    GltfReader(const json::Value& root, const std::vector<std::vector<uint8_t>>& buffers, Model& model)
        : _root(root)
        , _buffers(buffers)
        , _model(model)
    {}

    bool node(size_t index, const Matrix& parent, int depth, std::string& error)
    {
        if (depth > 64)
        {
            error = "The nodes are nested too deeply.";
            return false;
        }
        const json::Value& node = _root["nodes"][index];
        const Matrix place = parent * placement(node);
        size_t mesh = 0;
        if (indexIn(node["mesh"], _root["meshes"].toArray().size(), mesh) && !addMesh(node, mesh, place, error))
            return false;
        for (const json::Value& child : node["children"].toArray())
        {
            size_t at = 0;
            if (indexIn(child, _root["nodes"].toArray().size(), at) && !this->node(at, place, depth + 1, error))
                return false;
        }
        return true;
    }

private:
    /// Finds an accessor's data, checked to lie within its buffer.
    bool accessor(const json::Value& which, int elementBytes, const uint8_t*& data, size_t& stride, size_t& count) const
    {
        size_t index = 0;
        size_t view = 0;
        size_t buffer = 0;
        if (!indexIn(which, _root["accessors"].toArray().size(), index))
            return false;
        const json::Value& a = _root["accessors"][index];
        if (a["sparse"].isObject() || !indexIn(a["bufferView"], _root["bufferViews"].toArray().size(), view))
            return false;
        const json::Value& v = _root["bufferViews"][view];
        if (!indexIn(v["buffer"], _buffers.size(), buffer))
            return false;
        const double offset = v["byteOffset"].toNumber(0) + a["byteOffset"].toNumber(0);
        const double step = v["byteStride"].toNumber(elementBytes);
        const double items = a["count"].toNumber(0);
        if (!(offset >= 0.0) || !(step >= elementBytes) || !(items >= 1.0)
            || !(offset + step * (items - 1.0) + elementBytes <= static_cast<double>(_buffers[buffer].size())))
            return false;
        data = _buffers[buffer].data() + static_cast<size_t>(offset);
        stride = static_cast<size_t>(step);
        count = static_cast<size_t>(items);
        return true;
    }

    bool addMesh(const json::Value& node, size_t index, const Matrix& place, std::string& error)
    {
        const json::Value& mesh = _root["meshes"][index];
        Part part;
        part.name = node["name"].isString() ? node["name"].toString() : mesh["name"].toString();
        part.firstTriangle = static_cast<uint32_t>(_model.triangles.size());
        const uint32_t partIndex = static_cast<uint32_t>(_model.parts.size());
        // A mirroring transform turns the triangles round.
        const bool mirrored = place.determinant() < 0.0;
        for (const json::Value& primitive : mesh["primitives"].toArray())
        {
            if (primitive["mode"].toInt(4) != 4)
                continue;
            const uint8_t* data = nullptr;
            size_t stride = 0;
            size_t count = 0;
            size_t accessorIndex = 0;
            const json::Value& position = primitive["attributes"]["POSITION"];
            if (!indexIn(position, _root["accessors"].toArray().size(), accessorIndex)
                || _root["accessors"][accessorIndex]["componentType"].toInt() != 5126
                || !accessor(position, 12, data, stride, count))
            {
                error = "The positions of " + part.name + " can't be read.";
                return false;
            }
            const uint32_t base = static_cast<uint32_t>(_model.positions.size());
            for (size_t i = 0; i < count; ++i)
            {
                float p[3];
                std::memcpy(p, data + i * stride, sizeof(p));
                _model.positions.push_back(place.map({p[0], p[1], p[2]}));
            }
            std::vector<uint32_t> order;
            if (primitive["indices"].isNumber())
            {
                if (!indexIn(primitive["indices"], _root["accessors"].toArray().size(), accessorIndex))
                {
                    error = "The triangles of " + part.name + " can't be read.";
                    return false;
                }
                const int type = _root["accessors"][accessorIndex]["componentType"].toInt();
                const int bytes = type == 5125 ? 4 : type == 5123 ? 2 : 1;
                size_t indices = 0;
                if (!accessor(primitive["indices"], bytes, data, stride, indices))
                {
                    error = "The triangles of " + part.name + " can't be read.";
                    return false;
                }
                for (size_t i = 0; i < indices; ++i)
                {
                    uint32_t value = 0;
                    std::memcpy(&value, data + i * stride, static_cast<size_t>(bytes));
                    if (value >= count)
                    {
                        error = "A triangle of " + part.name + " uses a point that isn't there.";
                        return false;
                    }
                    order.push_back(value);
                }
            }
            else
            {
                order.resize(count);
                std::iota(order.begin(), order.end(), 0u);
            }
            size_t material = 0;
            if (!indexIn(primitive["material"], _model.materials.size() - 1, material))
                material = _model.materials.size() - 1;
            for (size_t i = 0; i + 2 < order.size(); i += 3)
            {
                Triangle t{base + order[i], base + order[i + 1], base + order[i + 2], static_cast<uint32_t>(material), partIndex};
                if (mirrored)
                    std::swap(t.b, t.c);
                _model.triangles.push_back(t);
                // Its other side is a face of its own, to be painted apart.
                if (_root["materials"][material]["doubleSided"].toBool())
                {
                    std::swap(t.b, t.c);
                    _model.triangles.push_back(t);
                }
            }
        }
        part.triangleCount = static_cast<uint32_t>(_model.triangles.size()) - part.firstTriangle;
        if (part.triangleCount > 0)
            _model.parts.push_back(part);
        return true;
    }

    const json::Value& _root;
    const std::vector<std::vector<uint8_t>>& _buffers;
    Model& _model;
};

} // namespace

bool loadGltf(const std::string& path, Model& model, std::string& error)
{
    model = Model();
    std::vector<uint8_t> file;
    if (!readFile(std::filesystem::u8path(path), file))
    {
        error = "The model can't be opened: " + path;
        return false;
    }
    std::string text;
    std::vector<uint8_t> embedded;
    if (file.size() >= 12 && std::memcmp(file.data(), "glTF", 4) == 0)
    {
        size_t at = 12;
        while (at + 8 <= file.size())
        {
            uint32_t size = 0;
            std::memcpy(&size, file.data() + at, 4);
            const bool isJson = std::memcmp(file.data() + at + 4, "JSON", 4) == 0;
            const bool isBinary = std::memcmp(file.data() + at + 4, "BIN\0", 4) == 0;
            at += 8;
            if (size > file.size() - at)
            {
                error = "The model is cut short.";
                return false;
            }
            if (isJson)
                text.assign(file.begin() + at, file.begin() + at + size);
            else if (isBinary)
                embedded.assign(file.begin() + at, file.begin() + at + size);
            at += size;
        }
    }
    else
    {
        text.assign(file.begin(), file.end());
    }
    bool ok = false;
    const json::Value root = json::Value::parse(text, &ok);
    if (!ok || !root.isObject())
    {
        error = "The model is not a glTF file.";
        return false;
    }
    std::vector<std::vector<uint8_t>> buffers;
    for (const json::Value& buffer : root["buffers"].toArray())
    {
        const std::string& uri = buffer["uri"].toString();
        const size_t comma = uri.find("base64,");
        std::vector<uint8_t> bytes;
        if (uri.empty())
            bytes = embedded;
        else if (uri.compare(0, 5, "data:") == 0 && comma != std::string::npos)
            bytes = fromBase64(uri, comma + 7);
        else if (!readFile(std::filesystem::u8path(path).parent_path() / std::filesystem::u8path(uri), bytes))
        {
            error = "The model's data can't be opened: " + uri;
            return false;
        }
        buffers.push_back(std::move(bytes));
    }
    for (const json::Value& material : root["materials"].toArray())
    {
        const json::Value& c = material["pbrMetallicRoughness"]["baseColorFactor"];
        model.materials.push_back({material["name"].toString(),
            {static_cast<float>(c[size_t(0)].toNumber(1)), static_cast<float>(c[1].toNumber(1)), static_cast<float>(c[2].toNumber(1))}});
    }
    // For triangles with no material.
    model.materials.push_back({"", {0.7f, 0.7f, 0.7f}});

    GltfReader reader(root, buffers, model);
    size_t scene = 0;
    if (!indexIn(root["scene"], root["scenes"].toArray().size(), scene))
        scene = 0;
    for (const json::Value& node : root["scenes"][scene]["nodes"].toArray())
    {
        size_t index = 0;
        if (indexIn(node, root["nodes"].toArray().size(), index) && !reader.node(index, Matrix(), 0, error))
            return false;
    }
    if (model.triangles.empty())
    {
        error = "The model has no triangles.";
        return false;
    }
    model.prepare();
    return true;
}

// The camera ---------------------------------------------------------------

Camera cameraAt(const std::vector<CameraKey>& keys, double time, int width, int height)
{
    Camera camera;
    camera.width = width;
    camera.height = height;
    if (keys.empty())
        return camera;
    size_t i = 0;
    while (i + 2 < keys.size() && time > keys[i + 1].time)
        ++i;
    const CameraKey& a = keys[i];
    const CameraKey& b = keys[std::min(i + 1, keys.size() - 1)];
    const double span = b.time - a.time;
    const double t = span > 0.0 ? std::clamp((time - a.time) / span, 0.0, 1.0) : 0.0;
    // Hermite curves, with each key's speed taken from its neighbors on
    // either side; at rest at the ends.
    const auto speed = [&](size_t k, auto field) {
        if (k == 0 || k + 1 >= keys.size())
            return field(keys[k]) * 0.0;
        return (field(keys[k + 1]) - field(keys[k - 1])) * (1.0 / (keys[k + 1].time - keys[k - 1].time));
    };
    const auto at = [&](auto field) {
        const double t2 = t * t;
        const double t3 = t2 * t;
        const size_t j = std::min(i + 1, keys.size() - 1);
        return field(a) * (2 * t3 - 3 * t2 + 1) + speed(i, field) * ((t3 - 2 * t2 + t) * span) + field(b) * (3 * t2 - 2 * t3)
            + speed(j, field) * ((t3 - t2) * span);
    };
    camera.eye = at([](const CameraKey& k) { return k.eye; });
    camera.target = at([](const CameraKey& k) { return k.target; });
    camera.roll = at([](const CameraKey& k) { return k.roll; });
    camera.fov = at([](const CameraKey& k) { return k.fov; });
    return camera;
}

// Painting -----------------------------------------------------------------

std::vector<SurfaceStroke> paint(const Model& model, const Camera& view, const std::vector<fla::BrushSample>& pen,
    const fla::BrushSettings& brush, const PaintOptions& options)
{
    std::vector<SurfaceStroke> strokes;
    const std::vector<fla::BrushDab> dabs = fla::BrushStroke::dabs(pen, brush, 1.0, true);
    if (dabs.empty())
        return strokes;
    const Lens lens(view);

    SurfaceStroke current;
    Hit last;
    double past = 0.0;
    const fla::BrushDab* before = nullptr;
    const auto finish = [&] {
        if (!current.dabs.empty())
            strokes.push_back(std::move(current));
        current = SurfaceStroke();
        last = Hit();
        past = 0.0;
    };
    for (size_t i = 0; i < dabs.size(); ++i)
    {
        const fla::BrushDab& dab = dabs[i];
        // The brush spaces its dabs for the screen. Swept from one to the
        // next, half a tip apart is as good.
        if (before && i + 1 < dabs.size()
            && std::hypot(dab.x - before->x, dab.y - before->y) < 0.5 * std::max(dab.width, dab.height))
            continue;
        const double step = before ? std::hypot(dab.x - before->x, dab.y - before->y) : 0.0;
        before = &dab;
        const Vec3 ray = lens.ray(dab.x, dab.y);
        Hit hit = model.raycast(view.eye, ray, view.nearest, options.farthest, options.part, true);
        if (hit.found && options.material >= 0 && model.triangles[hit.triangle].material != static_cast<uint32_t>(options.material))
            hit = Hit();
        if (hit.found && options.within >= 0 && model.triangles[hit.triangle].part != static_cast<uint32_t>(options.within))
            hit = Hit();
        const double jump = std::max(options.jump, options.jumpShare * last.distance);
        if (hit.found && last.found && std::fabs(hit.distance - last.distance) > jump)
            hit = Hit();
        if (hit.found)
        {
            past = 0.0;
        }
        else if (last.found)
        {
            // Off the edge: carried on across the plane it was last on.
            past += step * last.distance / lens.focal;
            if (past > options.overshoot)
            {
                finish();
                continue;
            }
            const Triangle& t = model.triangles[last.triangle];
            const Vec3 a = model.positions[t.a];
            const Vec3 ab = model.positions[t.b] - a;
            const Vec3 ac = model.positions[t.c] - a;
            const Vec3 q = cross(ray, ac);
            const double det = dot(ab, q);
            if (std::fabs(det) < 1e-12)
            {
                finish();
                continue;
            }
            const Vec3 r = cross(view.eye - a, ab);
            hit.triangle = last.triangle;
            hit.u = dot(view.eye - a, q) / det;
            hit.v = dot(ray, r) / det;
            hit.distance = dot(ac, r) / det;
            if (!(hit.distance > 0.0) || std::fabs(hit.distance - last.distance) > jump)
            {
                finish();
                continue;
            }
        }
        else
        {
            continue;
        }
        const Triangle& t = model.triangles[hit.triangle];
        Vec3 along;
        Vec3 across;
        Vec3 normal;
        surfaceAxes(model.positions[t.a], model.positions[t.b], model.positions[t.c], along, across, normal);
        const double scale = hit.distance / lens.focal;
        const Vec3 tip = lens.right * std::cos(dab.angle) + lens.down * std::sin(dab.angle);
        SurfaceDab out;
        out.triangle = hit.triangle;
        out.u = static_cast<float>(hit.u);
        out.v = static_cast<float>(hit.v);
        const double share = dabs.size() > 1 ? static_cast<double>(i) / (dabs.size() - 1) : 0.0;
        out.lift = static_cast<float>(options.liftStart + (options.liftEnd - options.liftStart) * share);
        out.width = static_cast<float>(dab.width * scale);
        out.height = static_cast<float>(dab.height * scale);
        out.angle = static_cast<float>(std::atan2(dot(tip, across), dot(tip, along)));
        if (current.dabs.empty())
            current.part = t.part;
        current.dabs.push_back(out);
        hit.found = true;
        last = hit;
    }
    finish();
    return strokes;
}

// Drawing ------------------------------------------------------------------

namespace {

/// A triangle in the camera's axes, cut at the near plane and handed to
/// \a pixel (index, 1 / depth) for each pixel its front covers.
template <typename Pixel>
void coverTriangle(const Camera& camera, const Lens& lens, const Vec3 (&corner)[3], int top, int bottom, const Pixel& pixel)
{
    Vec3 cut[4];
    int count = 0;
    for (int k = 0; k < 3; ++k)
    {
        const Vec3& a = corner[k];
        const Vec3& b = corner[(k + 1) % 3];
        if (a.z >= camera.nearest)
            cut[count++] = a;
        if ((a.z >= camera.nearest) != (b.z >= camera.nearest))
            cut[count++] = mix(a, b, (camera.nearest - a.z) / (b.z - a.z));
    }
    for (int k = 1; k + 1 < count; ++k)
    {
        double x[3];
        double y[3];
        double w[3];
        const Vec3* points[3] = {&cut[0], &cut[k], &cut[k + 1]};
        for (int i = 0; i < 3; ++i)
        {
            w[i] = 1.0 / points[i]->z;
            x[i] = lens.cx + points[i]->x * lens.focal * w[i];
            y[i] = lens.cy + points[i]->y * lens.focal * w[i];
        }
        const double area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
        // Seen from behind, a face hides nothing and takes no paint.
        if (area > -1e-9)
            continue;
        const int x0 = static_cast<int>(std::max(0.0, std::floor(std::min({x[0], x[1], x[2]}) - 0.5)));
        const int x1 = static_cast<int>(std::min(camera.width - 1.0, std::ceil(std::max({x[0], x[1], x[2]}))));
        const int y0 = static_cast<int>(std::max<double>(top, std::floor(std::min({y[0], y[1], y[2]}) - 0.5)));
        const int y1 = static_cast<int>(std::min(bottom - 1.0, std::ceil(std::max({y[0], y[1], y[2]}))));
        const double inverse = 1.0 / area;
        for (int py = y0; py <= y1; ++py)
        {
            for (int px = x0; px <= x1; ++px)
            {
                const double cx = px + 0.5;
                const double cy = py + 0.5;
                const double b = ((cx - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (cy - y[0])) * inverse;
                const double c = ((x[1] - x[0]) * (cy - y[0]) - (cx - x[0]) * (y[1] - y[0])) * inverse;
                if (b < 0.0 || c < 0.0 || b + c > 1.0)
                    continue;
                pixel(static_cast<size_t>(py) * camera.width + px, w[0] + (w[1] - w[0]) * b + (w[2] - w[0]) * c);
            }
        }
    }
}

/// Calls \a pixel for every face over every pixel, bands of rows at once.
template <typename Pixel>
void coverModel(const Model& model, const Camera& camera, const Pixel& pixel)
{
    const Lens lens(camera);
    std::vector<Vec3> seen(model.positions.size());
    fla::parallelFor(seen.size(), 4096, [&](size_t from, size_t to) {
        for (size_t i = from; i < to; ++i)
            seen[i] = lens.seen(model.positions[i]);
    });
    const size_t bands = static_cast<size_t>(std::min(camera.height, 32));
    fla::parallelFor(bands, 1, [&](size_t from, size_t to) {
        for (size_t band = from; band < to; ++band)
        {
            const int top = static_cast<int>(band * camera.height / bands);
            const int bottom = static_cast<int>((band + 1) * camera.height / bands);
            for (size_t i = 0; i < model.triangles.size(); ++i)
            {
                const Triangle& t = model.triangles[i];
                const Vec3 corner[3] = {seen[t.a], seen[t.b], seen[t.c]};
                if (std::max({corner[0].z, corner[1].z, corner[2].z}) < camera.nearest)
                    continue;
                coverTriangle(camera, lens, corner, top, bottom, [&](size_t at, double w) { pixel(i, at, w); });
            }
        }
    });
}

void addPolygons(PaintedShape& shape, const std::vector<std::vector<fla::Point>>& polygons)
{
    for (const std::vector<fla::Point>& polygon : polygons)
    {
        for (const fla::Point& p : polygon)
        {
            const float x = static_cast<float>(p.x);
            const float y = static_cast<float>(p.y);
            if (shape.points.empty())
            {
                shape.left = shape.right = x;
                shape.top = shape.bottom = y;
            }
            shape.left = std::min(shape.left, x);
            shape.right = std::max(shape.right, x);
            shape.top = std::min(shape.top, y);
            shape.bottom = std::max(shape.bottom, y);
            shape.points.push_back(x);
            shape.points.push_back(y);
        }
        shape.ends.push_back(static_cast<uint32_t>(shape.points.size() / 2));
    }
}

Color shade(const Color& c, double k)
{
    return {static_cast<float>(std::clamp(c.r * k, 0.0, 1.0)), static_cast<float>(std::clamp(c.g * k, 0.0, 1.0)),
        static_cast<float>(std::clamp(c.b * k, 0.0, 1.0))};
}

Color blend(const Color& a, const Color& b, double t)
{
    return {static_cast<float>(a.r + (b.r - a.r) * t), static_cast<float>(a.g + (b.g - a.g) * t),
        static_cast<float>(a.b + (b.b - a.b) * t)};
}

/// Draws one stroke for one camera.
class StrokeProjector
{
public:
    StrokeProjector(const Model& model, const Camera& camera, const RenderSettings& settings, const std::vector<float>& depths)
        : _model(model)
        , _camera(camera)
        , _lens(camera)
        , _settings(settings)
        , _depths(depths)
    {}

    void draw(const SurfaceStroke& stroke, uint32_t index, std::vector<PaintedShape>& out) const
    {
        if (stroke.hidden)
            return;
        std::vector<fla::BrushDab> run;
        size_t first = 0;
        double depth = 0.0;
        size_t counted = 0;
        for (size_t i = 0; i < stroke.dabs.size(); ++i)
        {
            const SurfaceDab& dab = stroke.dabs[i];
            fla::BrushDab flat;
            double z = 0.0;
            if (!project(stroke, dab, flat, z))
            {
                finish(stroke, index, run, first, counted ? depth / counted : 0.0, out);
                depth = 0.0;
                counted = 0;
                continue;
            }
            depth += z;
            ++counted;
            // An ellipse is the same turned half round: keep the turn
            // nearest the dab before, so a sweep doesn't spin.
            if (run.empty())
                first = i;
            else
                flat.angle += kPi * std::round((run.back().angle - flat.angle) / kPi);
            run.push_back(flat);
        }
        finish(stroke, index, run, first, counted ? depth / counted : 0.0, out);
    }

private:
    bool project(const SurfaceStroke& stroke, const SurfaceDab& dab, fla::BrushDab& flat, double& depth) const
    {
        const Triangle& t = _model.triangles[dab.triangle];
        const Vec3& a = _model.positions[t.a];
        const Vec3& b = _model.positions[t.b];
        const Vec3& c = _model.positions[t.c];
        const Vec3 ground = a + (b - a) * dab.u + (c - a) * dab.v;
        // The cheap test first: most strokes are out of the picture.
        const Vec3 rough = _lens.seen(ground);
        const double reach = std::max(dab.width, dab.height) + std::fabs(dab.lift);
        if (rough.z - reach < _camera.nearest)
            return false;
        // With room to spare, so that a sweep runs on past the picture's edge.
        const double most = 2.5 * reach * _lens.focal / (rough.z - reach) + 2.0;
        const double roughX = _lens.cx + rough.x * _lens.focal / rough.z;
        const double roughY = _lens.cy + rough.y * _lens.focal / rough.z;
        if (roughX + most < 0.0 || roughX - most > _camera.width || roughY + most < 0.0 || roughY - most > _camera.height)
            return false;

        Vec3 along;
        Vec3 across;
        Vec3 normal;
        surfaceAxes(a, b, c, along, across, normal);
        const Vec3 at = ground + normal * dab.lift;
        const Vec3 seen = _lens.seen(at);
        depth = seen.z;
        // Dabs go gradually as the camera comes up to them, never all at once.
        double show = smoothstep(0.0, 0.6 * reach, rough.z - reach - _camera.nearest);
        const double facing = dot(normal, normalized(_camera.eye - ground));
        if (!stroke.standing)
        {
            // Strokes thin out as their surface turns edge on.
            show *= smoothstep(0.0, 0.14, facing);
        }
        if (show <= 0.02)
            return false;
        const double w = 1.0 / seen.z;
        const double scale = _lens.focal * w;
        const double x = _lens.cx + seen.x * scale;
        const double y = _lens.cy + seen.y * scale;

        // The tip lies on the surface; seen from the camera it is an ellipse.
        const double cosine = std::cos(dab.angle);
        const double sine = std::sin(dab.angle);
        const Vec3 u = _lens.turned((along * cosine + across * sine) * (dab.width * 0.5));
        const Vec3 v = _lens.turned((across * cosine - along * sine) * (dab.height * 0.5));
        const double m00 = (u.x - seen.x * w * u.z) * scale;
        const double m10 = (u.y - seen.y * w * u.z) * scale;
        const double m01 = (v.x - seen.x * w * v.z) * scale;
        const double m11 = (v.y - seen.y * w * v.z) * scale;
        const double e = (m00 + m11) * 0.5;
        const double f = (m00 - m11) * 0.5;
        const double g = (m10 + m01) * 0.5;
        const double h = (m10 - m01) * 0.5;
        const double q = std::hypot(e, h);
        const double r = std::hypot(f, g);
        const double flatWidth = std::min(q + r, 0.75 * std::max(dab.width, dab.height) * scale);
        const double flatHeight = std::max(std::fabs(q - r), stroke.facing * 0.5 * std::min(dab.width, dab.height) * scale);

        if (_settings.occlusion)
        {
            const double open = visible(stroke, dab, ground, normal, at, x, y, std::max(flatHeight, 2.0));
            // What is nearer is painted over it, so it keeps its width until
            // little of it is left: shrinking sooner would bare the edges.
            show *= smoothstep(0.0, 0.55, open);
            if (show <= 0.02)
                return false;
        }
        flat.x = x;
        flat.y = y;
        flat.width = std::max(2.0 * flatWidth * show, 0.05);
        flat.height = std::max(2.0 * flatHeight * show, 0.05);
        // How much of it is left, for the run it is part of.
        flat.opacity = show;
        flat.angle = (std::atan2(h, e) + std::atan2(g, f)) * 0.5;
        return true;
    }

    /// How much of the middle of a dab the model leaves in view, 0 to 1.
    /// Each point is held against the depth the dab's own plane has there, so
    /// a surface seen at a slant doesn't hide its own paint.
    double visible(const SurfaceStroke& stroke, const SurfaceDab& dab, const Vec3& ground, const Vec3& normal, const Vec3& at,
        double x, double y, double radius) const
    {
        const double own = _lens.seen(at).z;
        // How much of a bump the paint shows through.
        const double slack = 0.02 + 0.0015 * own + 0.12 * std::min(dab.width, dab.height);
        const double plane = dot(normal, ground - _camera.eye);
        const double spread = std::min(radius * 0.7, 24.0);
        // Points round a sunflower's head, no two in line, so that an edge
        // passing over takes them one at a time. The bigger the dab, the more.
        const int count = static_cast<int>(std::clamp(spread * 6.0, 24.0, 96.0));
        double open = 0.0;
        int within = 0;
        for (int k = 0; k < count; ++k)
        {
            const double out = spread * std::sqrt((k + 0.5) / count);
            const double px = x + out * std::cos(k * 2.399963);
            const double py = y + out * std::sin(k * 2.399963);
            if (!(px >= 0.0) || !(py >= 0.0) || px >= _camera.width || py >= _camera.height)
                continue;
            ++within;
            const float stored = _depths[static_cast<size_t>(py * kDepthScale) * _camera.width * kDepthScale
                + static_cast<size_t>(px * kDepthScale)];
            if (stored <= 0.0f)
            {
                open += 1.0;
                continue;
            }
            double expected = own;
            if (!stroke.standing)
            {
                const double slope = dot(normal, _lens.ray(px, py));
                if (std::fabs(slope) > 1e-9 && plane / slope > 0.0)
                    expected = std::clamp(plane / slope, own * 0.5, own * 2.0);
            }
            // Gradual too, for where one thing sinks slowly into another.
            open += std::clamp((1.0 / stored - expected + 1.5 * slack) / slack, 0.0, 1.0);
        }
        // Off the edge of the picture there is nothing to ask.
        return within ? open / within : 1.0;
    }

    void finish(const SurfaceStroke& stroke, uint32_t index, std::vector<fla::BrushDab>& run, size_t first, double depth,
        std::vector<PaintedShape>& out) const
    {
        if (run.empty())
            return;
        // A scrap of a longer stroke, all but hidden, would show as a dot:
        // strokes come into view from nothing.
        double shown = 0.0;
        for (const fla::BrushDab& dab : run)
            shown += dab.opacity;
        const double whole = std::min(1.0, shown / std::min<double>(4.0, stroke.dabs.size() * 0.75));
        for (fla::BrushDab& dab : run)
        {
            dab.width *= whole;
            dab.height *= whole;
        }
        double widest = 0.0;
        for (const fla::BrushDab& dab : run)
            widest = std::max(widest, std::max(dab.width, dab.height));
        Color color = stroke.color;
        if (_settings.hazeHalf > 0.0)
            color = blend(color, _settings.haze, stroke.haze * (1.0 - std::pow(0.5, depth / _settings.hazeHalf)));
        const std::vector<fla::BrushDab> kept = fla::BrushStroke::reduceDabs(run, 0.2);
        PaintedShape body;
        body.color = color;
        body.opacity = stroke.opacity;
        body.stroke = index;
        addPolygons(body, fla::BrushStroke::sweep(kept, 1.0));
        out.push_back(std::move(body));

        // The bristles come in as the stroke gets big enough to show them.
        const double streaks = smoothstep(7.0, 18.0, widest);
        if (stroke.bristles > 0 && streaks > 0.02 && run.size() > 1)
        {
            for (int k = 0; k < stroke.bristles; ++k)
            {
                const double side = (k + 0.2 + 0.6 * noise(stroke.seed, k * 4u)) / stroke.bristles * 1.7 - 0.85;
                const double thick = 0.07 + 0.13 * noise(stroke.seed, k * 4u + 1u);
                const double from = 0.35 * noise(stroke.seed, k * 4u + 2u);
                const double tone = noise(stroke.seed, k * 4u + 3u) - 0.5;
                std::vector<fla::BrushDab> streak;
                for (size_t i = 0; i < run.size(); ++i)
                {
                    // By the dab's place in the stroke as painted, so a streak
                    // stays put whatever else of the stroke shows.
                    const double share = static_cast<double>(first + i) / (stroke.dabs.size() - 1);
                    if (stroke.dabs.size() > 3 && (share < from || share > 1.0 - from * 0.6))
                        continue;
                    const fla::BrushDab& last = run[i > 0 ? i - 1 : 0];
                    const fla::BrushDab& next = run[std::min(i + 1, run.size() - 1)];
                    const double heading = std::atan2(next.y - last.y, next.x - last.x);
                    const double turn = heading + kPi * 0.5 - run[i].angle;
                    const double half = 0.5 * std::hypot(run[i].width * std::cos(turn), run[i].height * std::sin(turn));
                    fla::BrushDab hair;
                    hair.x = run[i].x - std::sin(heading) * half * side;
                    hair.y = run[i].y + std::cos(heading) * half * side;
                    hair.width = hair.height = std::max(0.05, 2.0 * half * thick);
                    streak.push_back(hair);
                }
                if (streak.size() < 2)
                    continue;
                PaintedShape line;
                line.color = shade(color, 1.0 + stroke.grain * tone);
                line.opacity = static_cast<float>(stroke.opacity * streaks);
                line.stroke = index;
                addPolygons(line, fla::BrushStroke::sweep(fla::BrushStroke::reduceDabs(streak, 0.15), 1.0));
                out.push_back(std::move(line));
            }
        }
        run.clear();
    }

    const Model& _model;
    const Camera& _camera;
    const Lens _lens;
    const RenderSettings& _settings;
    const std::vector<float>& _depths;
};

} // namespace

std::vector<float> depthBuffer(const Model& model, const Camera& camera)
{
    std::vector<float> depths(static_cast<size_t>(camera.width) * camera.height, 0.0f);
    coverModel(model, camera, [&](size_t, size_t at, double w) { depths[at] = std::max(depths[at], static_cast<float>(w)); });
    return depths;
}

CameraAxes cameraAxes(const Camera& camera)
{
    const Lens lens(camera);
    return {lens.right, lens.down, lens.forward};
}

std::vector<uint32_t> objectOrder(const Model& model, const Vec3& eye)
{
    const size_t count = model.parts.size();
    std::vector<int> waiting(count, 0);
    for (const Part& part : model.parts)
        for (const uint32_t other : part.under)
            ++waiting[other];
    std::vector<double> far(count);
    for (size_t i = 0; i < count; ++i)
        far[i] = model.parts[i].bounds.farthest(eye);
    // The farthest of those with nothing left to go under them. There always
    // is one: what goes under what is by size, so it never runs in a ring.
    const auto nearer = [&](uint32_t a, uint32_t b) { return far[a] != far[b] ? far[a] < far[b] : a > b; };
    std::vector<uint32_t> ready;
    for (uint32_t i = 0; i < count; ++i)
        if (waiting[i] == 0)
            ready.push_back(i);
    std::make_heap(ready.begin(), ready.end(), nearer);
    std::vector<uint32_t> order;
    while (!ready.empty())
    {
        std::pop_heap(ready.begin(), ready.end(), nearer);
        const uint32_t next = ready.back();
        ready.pop_back();
        order.push_back(next);
        for (const uint32_t other : model.parts[next].under)
        {
            if (--waiting[other] == 0)
            {
                ready.push_back(other);
                std::push_heap(ready.begin(), ready.end(), nearer);
            }
        }
    }
    return order;
}

std::vector<PaintedShape> render(const Model& model, const std::vector<SurfaceStroke>& strokes, const Camera& camera,
    const RenderSettings& settings, RenderStats* stats)
{
    const auto started = std::chrono::steady_clock::now();
    // Finer than the picture, so edges pass over the strokes in small steps.
    Camera fine = camera;
    fine.width *= kDepthScale;
    fine.height *= kDepthScale;
    const std::vector<float> depths = settings.occlusion ? depthBuffer(model, fine) : std::vector<float>();
    const double depthMs = milliseconds(started);
    const auto drawing = std::chrono::steady_clock::now();

    const std::vector<uint32_t> objects = objectOrder(model, camera.eye);
    std::vector<uint32_t> place(objects.size());
    for (size_t i = 0; i < objects.size(); ++i)
        place[objects[i]] = static_cast<uint32_t>(i);
    std::vector<uint32_t> order(strokes.size());
    std::iota(order.begin(), order.end(), 0u);
    std::stable_sort(order.begin(), order.end(),
        [&](uint32_t a, uint32_t b) { return place[strokes[a].part] < place[strokes[b].part]; });

    const StrokeProjector projector(model, camera, settings, depths);
    constexpr size_t kChunk = 256;
    std::vector<std::vector<PaintedShape>> chunks((order.size() + kChunk - 1) / kChunk);
    fla::parallelFor(chunks.size(), 1, [&](size_t from, size_t to) {
        for (size_t chunk = from; chunk < to; ++chunk)
            for (size_t i = chunk * kChunk; i < std::min(order.size(), (chunk + 1) * kChunk); ++i)
                projector.draw(strokes[order[i]], order[i], chunks[chunk]);
    });
    std::vector<PaintedShape> shapes;
    size_t total = 0;
    for (const std::vector<PaintedShape>& chunk : chunks)
        total += chunk.size();
    shapes.reserve(total);
    for (std::vector<PaintedShape>& chunk : chunks)
        std::move(chunk.begin(), chunk.end(), std::back_inserter(shapes));
    if (stats)
    {
        stats->depthMs = depthMs;
        stats->strokesMs = milliseconds(drawing);
        stats->shapes = shapes.size();
        stats->strokesDrawn = 0;
        stats->points = 0;
        for (size_t i = 0; i < shapes.size(); ++i)
        {
            stats->points += shapes[i].points.size() / 2;
            if (i == 0 || shapes[i].stroke != shapes[i - 1].stroke)
                ++stats->strokesDrawn;
        }
    }
    return shapes;
}

namespace {

/// Adds an edge's signed area to a coverage buffer whose running sum along
/// a row is how much of each pixel is inside.
void addEdge(std::vector<float>& cover, int stride, int width, int height, float x0, float y0, float x1, float y1)
{
    if (y0 == y1)
        return;
    float sign = 1.0f;
    if (y0 > y1)
    {
        std::swap(x0, x1);
        std::swap(y0, y1);
        sign = -1.0f;
    }
    if (y1 <= 0.0f || y0 >= height)
        return;
    const float slope = (x1 - x0) / (y1 - y0);
    float x = x0;
    if (y0 < 0.0f)
        x -= y0 * slope;
    const int first = static_cast<int>(std::max(0.0f, y0));
    const int last = std::min(height, static_cast<int>(std::ceil(y1)));
    for (int y = first; y < last; ++y)
    {
        const float dy = std::min(y + 1.0f, y1) - std::max(static_cast<float>(y), y0);
        const float next = x + slope * dy;
        const float d = dy * sign;
        float left = std::clamp(std::min(x, next), 0.0f, static_cast<float>(width));
        float right = std::clamp(std::max(x, next), 0.0f, static_cast<float>(width));
        x = next;
        float* row = cover.data() + static_cast<size_t>(y) * stride;
        const int from = static_cast<int>(left);
        const int to = static_cast<int>(std::ceil(right));
        if (to <= from + 1)
        {
            const float middle = 0.5f * (left + right) - from;
            row[from] += d * (1.0f - middle);
            row[from + 1] += d * middle;
            continue;
        }
        const float s = 1.0f / (right - left);
        const float x0f = left - from;
        const float a0 = 0.5f * s * (1.0f - x0f) * (1.0f - x0f);
        const float x1f = right - to + 1.0f;
        const float am = 0.5f * s * x1f * x1f;
        row[from] += d * a0;
        if (to == from + 2)
        {
            row[from + 1] += d * (1.0f - a0 - am);
        }
        else
        {
            const float a1 = s * (1.5f - x0f);
            row[from + 1] += d * (a1 - a0);
            for (int xi = from + 2; xi < to - 1; ++xi)
                row[xi] += d * s;
            const float a2 = a1 + (to - from - 3) * s;
            row[to - 1] += d * (1.0f - a2 - am);
        }
        row[to] += d * am;
    }
}

} // namespace

Picture rasterize(const std::vector<PaintedShape>& shapes, int width, int height, const Color* paper)
{
    Picture picture;
    picture.width = width;
    picture.height = height;
    picture.rgba.assign(static_cast<size_t>(width) * height * 4, 0);
    const size_t bands = static_cast<size_t>(std::min(height, 48));
    fla::parallelFor(bands, 1, [&](size_t fromBand, size_t toBand) {
        std::vector<float> cover;
        for (size_t band = fromBand; band < toBand; ++band)
        {
            const int top = static_cast<int>(band * height / bands);
            const int bottom = static_cast<int>((band + 1) * height / bands);
            // Premultiplied.
            std::vector<float> pixels(static_cast<size_t>(width) * (bottom - top) * 4, 0.0f);
            if (paper)
            {
                for (size_t i = 0; i < pixels.size(); i += 4)
                {
                    pixels[i] = paper->r;
                    pixels[i + 1] = paper->g;
                    pixels[i + 2] = paper->b;
                    pixels[i + 3] = 1.0f;
                }
            }
            for (const PaintedShape& shape : shapes)
            {
                if (!(shape.bottom > top) || !(shape.top < bottom) || !(shape.right > 0.0f) || !(shape.left < width))
                    continue;
                const int x0 = static_cast<int>(std::max(0.0f, std::floor(shape.left)));
                const int x1 = static_cast<int>(std::min(static_cast<float>(width), std::ceil(shape.right)));
                const int y0 = std::max(top, static_cast<int>(std::floor(std::max(shape.top, static_cast<float>(top)))));
                const int y1 = static_cast<int>(std::min(static_cast<float>(bottom), std::ceil(shape.bottom)));
                const int w = x1 - x0;
                const int h = y1 - y0;
                if (w <= 0 || h <= 0)
                    continue;
                const int stride = w + 2;
                cover.assign(static_cast<size_t>(stride) * h, 0.0f);
                uint32_t start = 0;
                for (const uint32_t end : shape.ends)
                {
                    for (uint32_t i = start; i < end; ++i)
                    {
                        const uint32_t j = i + 1 < end ? i + 1 : start;
                        addEdge(cover, stride, w, h, shape.points[i * 2] - x0, shape.points[i * 2 + 1] - y0,
                            shape.points[j * 2] - x0, shape.points[j * 2 + 1] - y0);
                    }
                    start = end;
                }
                for (int y = 0; y < h; ++y)
                {
                    float sum = 0.0f;
                    const float* row = cover.data() + static_cast<size_t>(y) * stride;
                    float* to = pixels.data() + (static_cast<size_t>(y0 - top + y) * width + x0) * 4;
                    for (int x = 0; x < w; ++x, to += 4)
                    {
                        sum += row[x];
                        const float alpha = std::min(1.0f, std::fabs(sum)) * shape.opacity;
                        if (alpha <= 0.002f)
                            continue;
                        to[0] += (shape.color.r - to[0]) * alpha;
                        to[1] += (shape.color.g - to[1]) * alpha;
                        to[2] += (shape.color.b - to[2]) * alpha;
                        to[3] += (1.0f - to[3]) * alpha;
                    }
                }
            }
            uint8_t* out = picture.rgba.data() + static_cast<size_t>(top) * width * 4;
            for (size_t i = 0; i < pixels.size(); i += 4)
            {
                const float alpha = pixels[i + 3];
                for (size_t k = 0; k < 3; ++k)
                    out[i + k] = static_cast<uint8_t>(
                        std::clamp(alpha > 0.0f ? pixels[i + k] / alpha : 0.0f, 0.0f, 1.0f) * 255.0f + 0.5f);
                out[i + 3] = static_cast<uint8_t>(std::clamp(alpha, 0.0f, 1.0f) * 255.0f + 0.5f);
            }
        }
    });
    return picture;
}

int strokeAt(const Model& model, const std::vector<SurfaceStroke>& strokes, const Camera& camera, double x, double y)
{
    // A small picture from the same eye, looking straight at the point, so
    // that only what is near it is worked out.
    const Lens lens(camera);
    const Vec3 ray = lens.ray(x, y);
    Camera close = camera;
    close.target = camera.eye + ray;
    close.width = close.height = 16;
    close.fov = 2.0 * std::atan(close.height * 0.5 / (lens.focal * length(ray))) * 180.0 / kPi;
    const std::vector<PaintedShape> shapes = render(model, strokes, close, RenderSettings());
    for (size_t k = shapes.size(); k-- > 0;)
    {
        const PaintedShape& shape = shapes[k];
        const float middle = close.width * 0.5f;
        if (shape.left > middle || shape.right < middle || shape.top > middle || shape.bottom < middle)
            continue;
        PaintedShape solid = shape;
        solid.opacity = 1.0f;
        if (rasterize({solid}, close.width, close.height).rgba[(8 * 16 + 8) * 4 + 3] >= 128)
            return static_cast<int>(shape.stroke);
    }
    return -1;
}

Picture guidePicture(const Model& model, const Camera& camera)
{
    Picture picture;
    picture.width = camera.width;
    picture.height = camera.height;
    std::vector<float> depths(static_cast<size_t>(camera.width) * camera.height, 0.0f);
    std::vector<uint32_t> faces(depths.size(), 0);
    coverModel(model, camera, [&](size_t face, size_t at, double w) {
        if (w > depths[at])
        {
            depths[at] = static_cast<float>(w);
            faces[at] = static_cast<uint32_t>(face) + 1;
        }
    });
    picture.rgba.assign(depths.size() * 4, 0);
    const Vec3 light = normalized({0.7, 0.8, 0.4});
    for (size_t i = 0; i < faces.size(); ++i)
    {
        if (!faces[i])
            continue;
        const Color c = shade(model.materials[model.triangles[faces[i] - 1].material].color,
            0.55 + 0.45 * std::max(0.0, dot(model.normal(faces[i] - 1), light)));
        picture.rgba[i * 4] = static_cast<uint8_t>(c.r * 255.0f);
        picture.rgba[i * 4 + 1] = static_cast<uint8_t>(c.g * 255.0f);
        picture.rgba[i * 4 + 2] = static_cast<uint8_t>(c.b * 255.0f);
        picture.rgba[i * 4 + 3] = 255;
    }
    return picture;
}

std::string toSvg(const std::vector<PaintedShape>& shapes, int width, int height)
{
    char text[160];
    std::snprintf(text, sizeof(text), "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%d\" height=\"%d\" viewBox=\"0 0 %d %d\">\n",
        width, height, width, height);
    std::string out = text;
    for (const PaintedShape& shape : shapes)
    {
        std::snprintf(text, sizeof(text), "<path fill=\"#%02x%02x%02x\" fill-opacity=\"%.3g\" d=\"",
            static_cast<int>(shape.color.r * 255.0f + 0.5f), static_cast<int>(shape.color.g * 255.0f + 0.5f),
            static_cast<int>(shape.color.b * 255.0f + 0.5f), shape.opacity);
        out += text;
        uint32_t start = 0;
        for (const uint32_t end : shape.ends)
        {
            for (uint32_t i = start; i < end; ++i)
            {
                std::snprintf(text, sizeof(text), "%c%.1f %.1f", i == start ? 'M' : 'L', shape.points[i * 2], shape.points[i * 2 + 1]);
                out += text;
            }
            out += 'Z';
            start = end;
        }
        out += "\"/>\n";
    }
    return out + "</svg>\n";
}

bool savePng(const Picture& picture, const std::string& path)
{
    const std::vector<uint8_t> bytes = png::encodeRgba(picture.width, picture.height, picture.rgba);
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return !bytes.empty() && out.good();
}

} // namespace painted3d
