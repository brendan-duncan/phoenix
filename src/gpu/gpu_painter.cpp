#include "gpu_painter.h"
#include "gpu_painter.wgsl.h"

#include "../util/parallel.h"

#include <webgpu/webgpu_cpp.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace painted3d {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr wgpu::TextureFormat kColorFormat = wgpu::TextureFormat::RGBA8Unorm;
constexpr wgpu::TextureFormat kDepthFormat = wgpu::TextureFormat::Depth32Float;
/// Depths kept across each pixel to hide strokes by, as render() keeps them.
constexpr uint32_t kDepthScale = 2;
/// Places in the painting for each stroke: its own and up to this many
/// bristles.
constexpr uint32_t kMostBristles = 15;
constexpr uint32_t kHidden = 512;
/// Room for the pieces one frame draws.
constexpr uint64_t kWidePieces = 1u << 20;
constexpr uint64_t kThinPieces = 4u << 20;

// These match the structs in gpu_painter.wgsl.h.
struct Frame
{
    float eye[4];
    float right[4];
    float down[4];
    float forward[4];
    float focal, cx, cy, nearest;
    float width, height, depthScale, hazeHalf;
    float haze[4];
    uint32_t strokeCount, dabCount, bristleRanks, occlusion;
    float pictureScale, pad[3];
};
struct GpuDab
{
    float at[3];
    uint32_t stroke;
    uint32_t normal;
    uint32_t along;
    uint32_t size;
    float lift;
};
struct GpuStroke
{
    float color[3];
    float opacity;
    uint32_t first, count, part, seed;
    float grain, haze, facing;
    uint32_t traits;
    uint32_t rank;
    uint32_t pad[3];
};
struct Draws
{
    uint32_t wideVertices, wide, a, b;
    uint32_t thinVertices, thin, c, d;
    uint32_t dropped;
};
static_assert(sizeof(Frame) == 144 && sizeof(GpuDab) == 32 && sizeof(GpuStroke) == 64 && sizeof(Draws) == 36);

/// A corner of the model's as its own colors need it.
struct LookCorner
{
    int8_t normal[4];
    float spot[2];
    uint32_t color;
};
static_assert(sizeof(LookCorner) == 16);

constexpr uint32_t kWideSides = 16;
constexpr uint32_t kThinSides = 8;

uint32_t packedDirection(const Vec3& d)
{
    const double sum = std::fabs(d.x) + std::fabs(d.y) + std::fabs(d.z);
    double x = d.x / sum;
    double y = d.y / sum;
    if (d.z < 0.0)
    {
        const double turned = (1.0 - std::fabs(y)) * (x >= 0.0 ? 1.0 : -1.0);
        y = (1.0 - std::fabs(x)) * (y >= 0.0 ? 1.0 : -1.0);
        x = turned;
    }
    const auto part = [](double v) {
        return static_cast<uint32_t>(static_cast<uint16_t>(static_cast<int16_t>(std::lround(std::clamp(v, -1.0, 1.0) * 32767.0))));
    };
    return part(x) | part(y) << 16;
}

/// \a value as a 16-bit float, for sizes: positive, and 0 when tiny.
uint32_t halfFloat(float value)
{
    uint32_t bits;
    std::memcpy(&bits, &value, 4);
    const int exponent = static_cast<int>(bits >> 23 & 255) - 112;
    if (exponent <= 0)
        return 0;
    if (exponent >= 31)
        return 0x7bff;
    // Rounding up may carry into the exponent, as it should.
    return std::min<uint32_t>((static_cast<uint32_t>(exponent) << 10 | (bits >> 13 & 1023)) + (bits >> 12 & 1), 0x7bff);
}

double since(std::chrono::steady_clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

} // namespace

struct GpuPainter::State
{
    const Model* model = nullptr;
    wgpu::Instance instance;
    wgpu::Adapter adapter;
    wgpu::Device device;
    wgpu::Queue queue;
    std::string name;
    std::string failure;

    uint32_t dabCount = 0;
    uint32_t cornerCount = 0;
    uint32_t orderedCount = 0;
    /// The strokes as the graphics card has them, those on copies that share
    /// their paint too, which stroke of the painting each is, and how many
    /// each part has.
    std::vector<GpuStroke> held;
    std::vector<uint32_t> strokeOf;
    /// Those that were handed over at one time: the first stroke, where it is
    /// held, and whether the same strokes on copies come after them.
    struct Batch
    {
        size_t first = 0;
        size_t held = 0;
        bool copies = false;
    };
    std::vector<Batch> batches;
    size_t strokeCount = 0;
    /// The model's pose that the graphics card has.
    uint64_t poseSeen = 0;
    std::vector<uint32_t> countOf;
    /// How many strokes, dabs and pieces drawn in order there is room for.
    uint64_t strokeRoom = 0;
    uint64_t dabRoom = 0;
    uint64_t orderedRoom = 0;
    /// The strokes that let what is under them through, and the places of
    /// the parts their pieces were last put in order for.
    std::vector<uint32_t> through;
    std::vector<uint32_t> orderedFor;

    wgpu::Buffer frame, dabs, strokes, seen, draws, wide, thin, ordered, places, corners, drawsBack, pictureBack;
    wgpu::ComputePipeline project, gather, settle;
    wgpu::RenderPipeline depth, widePieces, thinPieces, orderedPieces, guide;
    /// The model in its own colors, made when first asked for: corners in
    /// runs that share a picture.
    struct Run
    {
        uint32_t first = 0;
        uint32_t count = 0;
        wgpu::BindGroup group;
    };
    wgpu::RenderPipeline look;
    wgpu::Buffer lookCorners;
    std::vector<Run> runs;
    uint64_t lookSeen = 0;
    wgpu::BindGroupLayout paintLayout, listLayout;
    wgpu::BindGroup depthGroup, projectGroup, guideGroup, gatherGroup, settleGroup, paintGroup, wideGroup, thinGroup, orderedGroup;

    int width = 0;
    int height = 0;
    bool fine = false;
    wgpu::Texture modelDepth, picture, samples, samplesDepth;

    wgpu::Buffer buffer(uint64_t size, wgpu::BufferUsage usage, const void* data = nullptr)
    {
        wgpu::BufferDescriptor descriptor;
        descriptor.size = std::max<uint64_t>((size + 3) / 4 * 4, 16);
        descriptor.usage = usage | wgpu::BufferUsage::CopyDst;
        wgpu::Buffer made = device.CreateBuffer(&descriptor);
        if (data && size)
            queue.WriteBuffer(made, 0, data, size);
        return made;
    }
    wgpu::Texture texture(uint32_t w, uint32_t h, wgpu::TextureFormat format, wgpu::TextureUsage usage, uint32_t sampleCount)
    {
        wgpu::TextureDescriptor descriptor;
        descriptor.size = {w, h, 1};
        descriptor.format = format;
        descriptor.usage = usage;
        descriptor.sampleCount = sampleCount;
        return device.CreateTexture(&descriptor);
    }
    wgpu::BindGroup group(const wgpu::BindGroupLayout& layout, const std::vector<std::pair<uint32_t, wgpu::Buffer>>& buffers,
        const wgpu::TextureView& depths = nullptr)
    {
        std::vector<wgpu::BindGroupEntry> entries;
        for (const auto& [binding, bound] : buffers)
        {
            wgpu::BindGroupEntry entry;
            entry.binding = binding;
            entry.buffer = bound;
            entries.push_back(entry);
        }
        if (depths)
        {
            wgpu::BindGroupEntry entry;
            entry.binding = 7;
            entry.textureView = depths;
            entries.push_back(entry);
        }
        wgpu::BindGroupDescriptor descriptor;
        descriptor.layout = layout;
        descriptor.entryCount = entries.size();
        descriptor.entries = entries.data();
        return device.CreateBindGroup(&descriptor);
    }
    bool wait(const wgpu::Future& future) { return instance.WaitAny(future, UINT64_MAX) == wgpu::WaitStatus::Success; }

    bool open(std::string& error);
    void load();
    bool change(const std::vector<SurfaceStroke>& painted, size_t first, std::string& error);
    void writeDabs(const std::vector<SurfaceStroke>& painted, size_t first, size_t last);
    void posed(const std::vector<SurfaceStroke>& painted);
    void order(const std::vector<uint32_t>& places);
    void makePipelines();
    void makeLook();
    void writeLook();
    wgpu::Texture pictureOf(const Image* image);
    void makeGroups();
    void size(int w, int h, bool twice);
};

bool GpuPainter::State::open(std::string& error)
{
    const wgpu::InstanceFeatureName features[] = {wgpu::InstanceFeatureName::TimedWaitAny};
    wgpu::InstanceDescriptor instanceDescriptor;
    instanceDescriptor.requiredFeatureCount = 1;
    instanceDescriptor.requiredFeatures = features;
    instance = wgpu::CreateInstance(&instanceDescriptor);
    if (!instance)
    {
        error = "No WebGPU here.";
        return false;
    }
    wgpu::RequestAdapterOptions options;
    options.powerPreference = wgpu::PowerPreference::HighPerformance;
    wait(instance.RequestAdapter(&options, wgpu::CallbackMode::WaitAnyOnly,
        [&](wgpu::RequestAdapterStatus status, wgpu::Adapter found, wgpu::StringView message) {
            if (status == wgpu::RequestAdapterStatus::Success)
                adapter = std::move(found);
            else
                error = "No graphics card: " + std::string(std::string_view(message));
        }));
    if (!adapter)
        return false;
    wgpu::AdapterInfo info;
    adapter.GetInfo(&info);
    name = std::string(std::string_view(info.device));

    // A painting is larger than the buffers every WebGPU device promises.
    wgpu::Limits most;
    adapter.GetLimits(&most);
    wgpu::Limits wanted;
    wanted.maxBufferSize = most.maxBufferSize;
    wanted.maxStorageBufferBindingSize = most.maxStorageBufferBindingSize;
    wanted.maxTextureDimension2D = most.maxTextureDimension2D;
    wgpu::DeviceDescriptor descriptor;
    descriptor.requiredLimits = &wanted;
    descriptor.SetUncapturedErrorCallback(
        [](const wgpu::Device&, wgpu::ErrorType, wgpu::StringView message, std::string* failure) {
            if (failure->empty())
                *failure = std::string(std::string_view(message));
        },
        &failure);
    descriptor.SetDeviceLostCallback(wgpu::CallbackMode::AllowSpontaneous,
        [](const wgpu::Device&, wgpu::DeviceLostReason reason, wgpu::StringView message, std::string* failure) {
            if (reason != wgpu::DeviceLostReason::Destroyed && reason != wgpu::DeviceLostReason::CallbackCancelled && failure->empty())
                *failure = "The graphics card was lost: " + std::string(std::string_view(message));
        },
        &failure);
    wait(adapter.RequestDevice(&descriptor, wgpu::CallbackMode::WaitAnyOnly,
        [&](wgpu::RequestDeviceStatus status, wgpu::Device made, wgpu::StringView message) {
            if (status == wgpu::RequestDeviceStatus::Success)
                device = std::move(made);
            else
                error = "The graphics card can't be used: " + std::string(std::string_view(message));
        }));
    if (!device)
        return false;
    queue = device.GetQueue();
    return true;
}

/// What does not change: the model, and room for what a frame works out.
void GpuPainter::State::load()
{
    std::vector<float> points;
    points.reserve(model->triangles.size() * 9);
    for (const Triangle& t : model->triangles)
        for (const uint32_t corner : {t.a, t.b, t.c})
            for (const double v : {model->positions[corner].x, model->positions[corner].y, model->positions[corner].z})
                points.push_back(static_cast<float>(v));
    cornerCount = static_cast<uint32_t>(points.size() / 3);
    poseSeen = model->moved();
    countOf.assign(model->parts.size(), 0);

    using Usage = wgpu::BufferUsage;
    frame = buffer(sizeof(Frame), Usage::Uniform);
    draws = buffer(sizeof(Draws), Usage::Storage | Usage::Indirect | Usage::CopySrc);
    wide = buffer(kWidePieces * 8, Usage::Storage);
    thin = buffer(kThinPieces * 8, Usage::Storage);
    places = buffer(model->parts.size() * 4, Usage::Storage);
    corners = buffer(points.size() * 4, Usage::Vertex, points.data());
    drawsBack = buffer(sizeof(Draws), Usage::MapRead);
    makePipelines();
}

bool GpuPainter::State::change(const std::vector<SurfaceStroke>& painted, size_t first, std::string& error)
{
    // What stays as it is: a batch with copies does whole or not at all.
    first = std::min({first, strokeCount, painted.size()});
    size_t kept = held.size();
    size_t batch = batches.size();
    if (first < strokeCount)
    {
        while (batch > 0 && batches[batch - 1].first > first)
            --batch;
        const Batch& cut = batches[batch - 1];
        if (cut.copies)
            first = cut.first;
        kept = cut.held + (first - cut.first);
        batch -= first == cut.first;
    }
    const uint32_t firstDab = kept < held.size() ? held[kept].first : dabCount;

    // The strokes in their own places, and after them those of one copy after
    // another, so that a copy that is moved is sent in one piece.
    std::vector<GpuStroke> fresh;
    std::vector<uint32_t> freshOf;
    fresh.reserve(painted.size() - first);
    uint64_t total = firstDab;
    const auto put = [&](size_t i, uint32_t part, size_t dabsOn) {
        const SurfaceStroke& from = painted[i];
        const uint32_t few = static_cast<uint32_t>(std::clamp<int>(from.bristles, 0, kMostBristles));
        fresh.push_back({{from.color.r, from.color.g, from.color.b}, from.opacity, static_cast<uint32_t>(total), static_cast<uint32_t>(dabsOn),
            part, from.seed, from.grain, from.haze, from.facing,
            few | (from.standing ? 256u : 0u) | (from.hidden ? kHidden : 0u), 0, {}});
        freshOf.push_back(static_cast<uint32_t>(i));
        total += dabsOn;
    };
    for (size_t i = first; i < painted.size(); ++i)
        put(i, painted[i].part, painted[i].dabs.size());
    if (model->hasCopies())
    {
        std::vector<std::vector<uint32_t>> on(model->items.size());
        for (size_t i = first; i < painted.size(); ++i)
            if (!model->copies(painted[i].part).empty())
                on[model->itemOf(painted[i].part)].push_back(static_cast<uint32_t>(i));
        std::vector<SurfaceDab> copied;
        for (const Item& item : model->items)
        {
            if (item.like < 0)
                continue;
            for (const uint32_t i : on[static_cast<size_t>(item.like)])
            {
                const uint32_t part = painted[i].part - model->items[static_cast<size_t>(item.like)].firstPart + item.firstPart;
                dabsOnCopy(*model, painted[i], part, copied);
                put(i, part, copied.size());
            }
        }
    }
    const size_t count = kept + fresh.size();

    // Room, with some to spare so that not every stroke makes it grow.
    wgpu::Limits limits;
    device.GetLimits(&limits);
    const uint64_t largest = std::min<uint64_t>(limits.maxStorageBufferBindingSize, limits.maxBufferSize);
    const uint64_t groups = limits.maxComputeWorkgroupsPerDimension;
    const uint64_t mostDabs = std::min(largest / sizeof(GpuDab), groups * 256);
    // The depth buffer tells 2^24 places in the painting apart.
    const uint64_t mostStrokes = std::min({largest / sizeof(GpuStroke), groups * 64, (uint64_t(1) << 24) / (kMostBristles + 1) - 1});
    if (total > mostDabs || count > mostStrokes)
    {
        error = "The painting has too many strokes for the graphics card.";
        return false;
    }
    using Usage = wgpu::BufferUsage;
    if (!dabs || total > dabRoom || count > strokeRoom)
    {
        const wgpu::Buffer oldDabs = dabs;
        const wgpu::Buffer oldStrokes = strokes;
        // A painting that comes whole is given little more than it needs.
        const auto room = [](uint64_t needed, uint64_t had, uint64_t least, uint64_t most) {
            return std::min(std::max({needed + needed / 16, had ? had * 3 / 2 : 0, least}), most);
        };
        dabRoom = room(total, dabRoom, 65536, mostDabs);
        strokeRoom = room(count, strokeRoom, 4096, mostStrokes);
        dabs = buffer(dabRoom * sizeof(GpuDab), Usage::Storage | Usage::CopySrc);
        seen = buffer(dabRoom * sizeof(GpuDab), Usage::Storage);
        strokes = buffer(strokeRoom * sizeof(GpuStroke), Usage::Storage | Usage::CopySrc);
        if (kept > 0)
        {
            const wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
            if (firstDab > 0)
                encoder.CopyBufferToBuffer(oldDabs, 0, dabs, 0, uint64_t(firstDab) * sizeof(GpuDab));
            encoder.CopyBufferToBuffer(oldStrokes, 0, strokes, 0, kept * sizeof(GpuStroke));
            const wgpu::CommandBuffer commands = encoder.Finish();
            queue.Submit(1, &commands);
        }
        makeGroups();
    }

    for (size_t i = kept; i < held.size(); ++i)
        --countOf[held[i].part];
    held.resize(kept);
    strokeOf.resize(kept);
    batches.resize(batch);
    while (!through.empty() && through.back() >= kept)
        through.pop_back();
    orderedFor.clear();
    if (first < painted.size())
        batches.push_back({first, kept, fresh.size() > painted.size() - first});
    for (GpuStroke& one : fresh)
    {
        one.rank = countOf[one.part]++;
        if (one.opacity < 1.0f)
            through.push_back(static_cast<uint32_t>(held.size()));
        held.push_back(one);
    }
    strokeOf.insert(strokeOf.end(), freshOf.begin(), freshOf.end());
    strokeCount = painted.size();
    dabCount = static_cast<uint32_t>(total);

    writeDabs(painted, kept, held.size());
    if (held.size() > kept)
        queue.WriteBuffer(strokes, kept * sizeof(GpuStroke), held.data() + kept, (held.size() - kept) * sizeof(GpuStroke));
    return true;
}

/// Sends where the dabs of what is held from \a first up to \a last are.
void GpuPainter::State::writeDabs(const std::vector<SurfaceStroke>& painted, size_t first, size_t last)
{
    if (first >= last)
        return;
    const uint32_t firstDab = held[first].first;
    std::vector<GpuDab> changed(held[last - 1].first + held[last - 1].count - firstDab);
    fla::parallelFor(last - first, 1024, [&](size_t begin, size_t end) {
        std::vector<SurfaceDab> copied;
        for (size_t i = first + begin; i < first + end; ++i)
        {
            const SurfaceStroke& stroke = painted[strokeOf[i]];
            const bool copy = held[i].part != stroke.part;
            if (copy)
                dabsOnCopy(*model, stroke, held[i].part, copied);
            const std::vector<SurfaceDab>& own = copy ? copied : stroke.dabs;
            for (size_t k = 0; k < own.size(); ++k)
            {
                const SurfaceDab& dab = own[k];
                const Triangle& t = model->triangles[dab.triangle];
                const Vec3& a = model->positions[t.a];
                const Vec3 ab = model->positions[t.b] - a;
                const Vec3 at = a + ab * dab.u + (model->positions[t.c] - a) * dab.v;
                const Vec3 normal = model->normal(dab.triangle);
                const Vec3 along = normalized(ab);
                const float stretch = static_cast<float>(model->stretch(dab.triangle));
                const Vec3 turned = along * std::cos(dab.angle) + cross(normal, along) * std::sin(dab.angle);
                changed[held[i].first - firstDab + k] = {
                    {static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z)}, static_cast<uint32_t>(i),
                    packedDirection(normal), packedDirection(turned),
                    halfFloat(dab.width * stretch) | halfFloat(dab.height * stretch) << 16, dab.lift * stretch};
            }
        }
    });
    if (!changed.empty())
        queue.WriteBuffer(dabs, uint64_t(firstDab) * sizeof(GpuDab), changed.data(), changed.size() * sizeof(GpuDab));
}

/// Sends what is on the objects that moved since the last time.
void GpuPainter::State::posed(const std::vector<SurfaceStroke>& painted)
{
    if (model->moved() == poseSeen)
        return;
    std::vector<bool> moved(model->parts.size());
    std::vector<float> points;
    for (uint32_t i = 0; i < model->parts.size(); ++i)
    {
        moved[i] = model->moved(i) > poseSeen;
        if (!moved[i])
            continue;
        const Part& part = model->parts[i];
        points.clear();
        for (uint32_t t = part.firstTriangle; t < part.firstTriangle + part.triangleCount; ++t)
            for (const uint32_t corner : {model->triangles[t].a, model->triangles[t].b, model->triangles[t].c})
                for (const double v : {model->positions[corner].x, model->positions[corner].y, model->positions[corner].z})
                    points.push_back(static_cast<float>(v));
        if (!points.empty())
            queue.WriteBuffer(corners, uint64_t(part.firstTriangle) * 9 * sizeof(float), points.data(), points.size() * sizeof(float));
    }
    poseSeen = model->moved();
    // In runs, over the few strokes on other objects between.
    const size_t count = held.size();
    size_t first = count;
    size_t last = 0;
    for (size_t i = 0; i < count; ++i)
    {
        if (!moved[held[i].part])
            continue;
        if (first < last && i - last > 64)
        {
            writeDabs(painted, first, last);
            first = i;
        }
        first = std::min(first, i);
        last = i + 1;
    }
    writeDabs(painted, first, last);
}

/// Strokes that let what is under them through have to be drawn from the
/// bottom up: lists their pieces so, when the order has changed.
void GpuPainter::State::order(const std::vector<uint32_t>& at)
{
    if (at == orderedFor)
        return;
    orderedFor = at;
    std::vector<uint32_t> sorted = through;
    const auto place = [&](uint32_t i) { return at[held[i].part] + held[i].rank; };
    std::sort(sorted.begin(), sorted.end(), [&](uint32_t a, uint32_t b) { return place(a) < place(b); });
    std::vector<uint32_t> pieces;
    for (const uint32_t i : sorted)
        for (uint32_t bristle = 0; bristle <= (held[i].traits & 255u); ++bristle)
            for (uint32_t k = 0; k < held[i].count; ++k)
            {
                pieces.push_back(held[i].first + k);
                pieces.push_back(bristle);
            }
    orderedCount = static_cast<uint32_t>(pieces.size() / 2);
    if (orderedCount > orderedRoom || !ordered)
    {
        orderedRoom = std::max<uint64_t>(orderedCount + orderedCount / 2, 1024);
        ordered = buffer(orderedRoom * 8, wgpu::BufferUsage::Storage);
        orderedGroup = group(listLayout, {{0, ordered}});
    }
    if (!pieces.empty())
        queue.WriteBuffer(ordered, 0, pieces.data(), pieces.size() * 4);
}

void GpuPainter::State::makePipelines()
{
    const auto module = [&](const std::string& code) {
        wgpu::ShaderSourceWGSL source;
        source.code = std::string_view(code);
        wgpu::ShaderModuleDescriptor descriptor;
        descriptor.nextInChain = &source;
        return device.CreateShaderModule(&descriptor);
    };
    const std::string painterCode = std::string(kSharedShader) + kPainterShader;
    const std::string pieceCode = std::string(kSharedShader) + kPieceShader;
    const wgpu::ShaderModule painter = module(painterCode);
    const wgpu::ShaderModule piece = module(pieceCode);

    const auto compute = [&](const char* entry) {
        wgpu::ComputePipelineDescriptor descriptor;
        descriptor.compute.module = painter;
        descriptor.compute.entryPoint = entry;
        return device.CreateComputePipeline(&descriptor);
    };
    project = compute("project");
    gather = compute("gather");
    settle = compute("settle");

    wgpu::DepthStencilState nearer;
    nearer.format = kDepthFormat;
    nearer.depthWriteEnabled = true;
    nearer.depthCompare = wgpu::CompareFunction::Greater;
    {
        wgpu::VertexAttribute attribute;
        attribute.format = wgpu::VertexFormat::Float32x3;
        wgpu::VertexBufferLayout layout;
        layout.arrayStride = 12;
        layout.attributeCount = 1;
        layout.attributes = &attribute;
        wgpu::RenderPipelineDescriptor descriptor;
        descriptor.vertex.module = painter;
        descriptor.vertex.entryPoint = "depthVertex";
        descriptor.vertex.bufferCount = 1;
        descriptor.vertex.buffers = &layout;
        descriptor.depthStencil = &nearer;
        // Seen from behind, a face hides nothing and takes no paint.
        descriptor.primitive.cullMode = wgpu::CullMode::Back;
        depth = device.CreateRenderPipeline(&descriptor);
    }

    {
        wgpu::ColorTargetState target;
        target.format = kColorFormat;
        wgpu::FragmentState fragment;
        fragment.module = painter;
        fragment.entryPoint = "guideFragment";
        fragment.targetCount = 1;
        fragment.targets = &target;
        wgpu::DepthStencilState under;
        under.format = kDepthFormat;
        under.depthWriteEnabled = false;
        under.depthCompare = wgpu::CompareFunction::Always;
        wgpu::RenderPipelineDescriptor descriptor;
        descriptor.vertex.module = painter;
        descriptor.vertex.entryPoint = "guideVertex";
        descriptor.depthStencil = &under;
        descriptor.multisample.count = 4;
        descriptor.fragment = &fragment;
        guide = device.CreateRenderPipeline(&descriptor);
    }

    // One layout for all three ways of drawing pieces.
    std::vector<wgpu::BindGroupLayoutEntry> entries(5);
    for (uint32_t i = 0; i < entries.size(); ++i)
    {
        entries[i].binding = i;
        entries[i].visibility = wgpu::ShaderStage::Vertex;
        entries[i].buffer.type = i == 0 ? wgpu::BufferBindingType::Uniform : wgpu::BufferBindingType::ReadOnlyStorage;
    }
    wgpu::BindGroupLayoutDescriptor sharedDescriptor;
    sharedDescriptor.entryCount = entries.size();
    sharedDescriptor.entries = entries.data();
    wgpu::BindGroupLayoutEntry list;
    list.binding = 0;
    list.visibility = wgpu::ShaderStage::Vertex;
    list.buffer.type = wgpu::BufferBindingType::ReadOnlyStorage;
    wgpu::BindGroupLayoutDescriptor listDescriptor;
    listDescriptor.entryCount = 1;
    listDescriptor.entries = &list;
    const wgpu::BindGroupLayout layouts[] = {
        device.CreateBindGroupLayout(&sharedDescriptor), device.CreateBindGroupLayout(&listDescriptor)};
    wgpu::PipelineLayoutDescriptor layoutDescriptor;
    layoutDescriptor.bindGroupLayoutCount = 2;
    layoutDescriptor.bindGroupLayouts = layouts;
    paintLayout = layouts[0];
    listLayout = layouts[1];
    const wgpu::PipelineLayout layout = device.CreatePipelineLayout(&layoutDescriptor);
    const auto pieces = [&](uint32_t sides, bool through) {
        wgpu::ConstantEntry constant;
        constant.key = "kSides";
        constant.value = sides;
        wgpu::BlendState blend;
        blend.color = {wgpu::BlendOperation::Add, wgpu::BlendFactor::SrcAlpha, wgpu::BlendFactor::OneMinusSrcAlpha};
        blend.alpha = {wgpu::BlendOperation::Add, wgpu::BlendFactor::One, wgpu::BlendFactor::OneMinusSrcAlpha};
        wgpu::ColorTargetState target;
        target.format = kColorFormat;
        target.blend = through ? &blend : nullptr;
        wgpu::FragmentState fragment;
        fragment.module = piece;
        fragment.entryPoint = "pieceFragment";
        fragment.targetCount = 1;
        fragment.targets = &target;
        wgpu::RenderPipelineDescriptor descriptor;
        descriptor.layout = layout;
        descriptor.vertex.module = piece;
        descriptor.vertex.entryPoint = "pieceVertex";
        descriptor.vertex.constantCount = 1;
        descriptor.vertex.constants = &constant;
        descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleStrip;
        descriptor.depthStencil = &nearer;
        descriptor.multisample.count = 4;
        descriptor.fragment = &fragment;
        return device.CreateRenderPipeline(&descriptor);
    };
    widePieces = pieces(kWideSides, false);
    thinPieces = pieces(kThinSides, false);
    orderedPieces = pieces(kWideSides, true);

    depthGroup = group(depth.GetBindGroupLayout(0), {{0, frame}});
    settleGroup = group(settle.GetBindGroupLayout(0), {{4, draws}, {5, wide}, {6, thin}});
    wideGroup = group(listLayout, {{0, wide}});
    thinGroup = group(listLayout, {{0, thin}});
}

/// An image with its smaller sizes, or one white pixel for none.
wgpu::Texture GpuPainter::State::pictureOf(const Image* image)
{
    static const Image::Level white{1, 1, {255, 255, 255, 255}};
    wgpu::Limits limits;
    device.GetLimits(&limits);
    std::vector<const Image::Level*> levels;
    if (image)
        for (const Image::Level& level : image->levels)
            if (static_cast<uint32_t>(std::max(level.width, level.height)) <= limits.maxTextureDimension2D)
                levels.push_back(&level);
    if (levels.empty())
        levels.push_back(&white);
    wgpu::TextureDescriptor descriptor;
    descriptor.size = {static_cast<uint32_t>(levels[0]->width), static_cast<uint32_t>(levels[0]->height), 1};
    descriptor.format = kColorFormat;
    descriptor.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
    descriptor.mipLevelCount = static_cast<uint32_t>(levels.size());
    const wgpu::Texture made = device.CreateTexture(&descriptor);
    for (uint32_t i = 0; i < levels.size(); ++i)
    {
        wgpu::TexelCopyTextureInfo to;
        to.texture = made;
        to.mipLevel = i;
        wgpu::TexelCopyBufferLayout rows;
        rows.bytesPerRow = static_cast<uint32_t>(levels[i]->width) * 4;
        rows.rowsPerImage = static_cast<uint32_t>(levels[i]->height);
        const wgpu::Extent3D extent{static_cast<uint32_t>(levels[i]->width), static_cast<uint32_t>(levels[i]->height), 1};
        queue.WriteTexture(&to, levels[i]->rgba.data(), levels[i]->rgba.size(), &rows, &extent);
    }
    return made;
}

/// What it takes to draw the model in its own colors.
void GpuPainter::State::makeLook()
{
    const std::string code = std::string(kSharedShader) + kLookShader;
    wgpu::ShaderSourceWGSL source;
    source.code = std::string_view(code);
    wgpu::ShaderModuleDescriptor moduleDescriptor;
    moduleDescriptor.nextInChain = &source;
    const wgpu::ShaderModule module = device.CreateShaderModule(&moduleDescriptor);

    wgpu::VertexAttribute place;
    place.format = wgpu::VertexFormat::Float32x3;
    wgpu::VertexAttribute rest[3];
    rest[0].format = wgpu::VertexFormat::Snorm8x4;
    rest[1].format = wgpu::VertexFormat::Float32x2;
    rest[2].format = wgpu::VertexFormat::Unorm8x4;
    for (uint32_t i = 0; i < 3; ++i)
        rest[i].shaderLocation = i + 1;
    rest[1].offset = offsetof(LookCorner, spot);
    rest[2].offset = offsetof(LookCorner, color);
    wgpu::VertexBufferLayout layouts[2];
    layouts[0].arrayStride = 12;
    layouts[0].attributeCount = 1;
    layouts[0].attributes = &place;
    layouts[1].arrayStride = sizeof(LookCorner);
    layouts[1].attributeCount = 3;
    layouts[1].attributes = rest;
    wgpu::ColorTargetState target;
    target.format = kColorFormat;
    wgpu::FragmentState fragment;
    fragment.module = module;
    fragment.entryPoint = "lookFragment";
    fragment.targetCount = 1;
    fragment.targets = &target;
    wgpu::DepthStencilState nearer;
    nearer.format = kDepthFormat;
    nearer.depthWriteEnabled = true;
    nearer.depthCompare = wgpu::CompareFunction::Greater;
    wgpu::RenderPipelineDescriptor descriptor;
    descriptor.vertex.module = module;
    descriptor.vertex.entryPoint = "lookVertex";
    descriptor.vertex.bufferCount = 2;
    descriptor.vertex.buffers = layouts;
    descriptor.depthStencil = &nearer;
    descriptor.primitive.cullMode = wgpu::CullMode::Back;
    descriptor.multisample.count = 4;
    descriptor.fragment = &fragment;
    look = device.CreateRenderPipeline(&descriptor);

    std::vector<wgpu::TextureView> pictures;
    for (const auto& image : model->images)
        pictures.push_back(pictureOf(image.get()).CreateView());
    pictures.push_back(pictureOf(nullptr).CreateView());
    const auto bound = [&](const Material& material) {
        const auto way = [](Wrap wrap) {
            return wrap == Wrap::Clamp ? wgpu::AddressMode::ClampToEdge
                : wrap == Wrap::Mirror ? wgpu::AddressMode::MirrorRepeat
                                       : wgpu::AddressMode::Repeat;
        };
        wgpu::SamplerDescriptor sampler;
        sampler.addressModeU = way(material.across);
        sampler.addressModeV = way(material.down);
        sampler.magFilter = sampler.minFilter = wgpu::FilterMode::Linear;
        sampler.mipmapFilter = wgpu::MipmapFilterMode::Linear;
        sampler.maxAnisotropy = 8;
        wgpu::BindGroupEntry entries[3];
        entries[0].binding = 0;
        entries[0].buffer = frame;
        entries[1].binding = 8;
        entries[1].textureView = material.image >= 0 ? pictures[static_cast<size_t>(material.image)] : pictures.back();
        entries[2].binding = 9;
        entries[2].sampler = device.CreateSampler(&sampler);
        wgpu::BindGroupDescriptor group;
        group.layout = look.GetBindGroupLayout(0);
        group.entryCount = 3;
        group.entries = entries;
        return device.CreateBindGroup(&group);
    };
    std::vector<wgpu::BindGroup> groups(model->materials.size());
    const Material* last = nullptr;
    runs.clear();
    for (uint32_t i = 0; i < model->triangles.size(); ++i)
    {
        const uint32_t which = model->triangles[i].material;
        const Material& material = model->materials[which];
        // Colors are the corners'; only the pictures part the runs.
        if (!last || (&material != last && (material.image != last->image || (material.image >= 0
                && (material.across != last->across || material.down != last->down)))))
        {
            if (!groups[which])
                groups[which] = bound(material);
            runs.push_back({i * 3, 0, groups[which]});
        }
        last = &material;
        runs.back().count += 3;
    }
    lookCorners = buffer(model->triangles.size() * 3 * sizeof(LookCorner), wgpu::BufferUsage::Vertex);
    lookSeen = 0;
}

/// Sends the corners of what has moved since it last did.
void GpuPainter::State::writeLook()
{
    if (lookSeen == model->moved())
        return;
    std::vector<uint32_t> parts;
    for (uint32_t i = 0; i < model->parts.size(); ++i)
        if (model->moved(i) > lookSeen && model->parts[i].triangleCount > 0)
            parts.push_back(i);
    std::vector<std::vector<LookCorner>> made(parts.size());
    fla::parallelFor(parts.size(), 1, [&](size_t begin, size_t end) {
        std::vector<Vec3> facing;
        for (size_t k = begin; k < end; ++k)
        {
            const Part& part = model->parts[parts[k]];
            model->facing(parts[k], facing);
            made[k].resize(facing.size());
            for (uint32_t t = 0; t < part.triangleCount; ++t)
            {
                const Triangle& one = model->triangles[part.firstTriangle + t];
                const Color& color = model->materials[one.material].color;
                const uint32_t points[3] = {one.a, one.b, one.c};
                for (uint32_t i = 0; i < 3; ++i)
                {
                    LookCorner& corner = made[k][t * 3 + i];
                    const Vec3& way = facing[t * 3 + i];
                    const double axes[3] = {way.x, way.y, way.z};
                    corner = {};
                    for (int a = 0; a < 3; ++a)
                        corner.normal[a] = static_cast<int8_t>(std::lround(std::clamp(axes[a], -1.0, 1.0) * 127.0));
                    if (!model->spots.empty())
                        std::copy_n(model->spots.begin() + static_cast<std::ptrdiff_t>(points[i]) * 2, 2, corner.spot);
                    const uint32_t tint = model->tints.empty() ? UINT32_MAX : model->tints[points[i]];
                    corner.color = 0xff000000u;
                    const float shares[3] = {color.r, color.g, color.b};
                    for (int c = 0; c < 3; ++c)
                        corner.color |= static_cast<uint32_t>(std::clamp(shares[c], 0.0f, 1.0f) * static_cast<float>(tint >> (c * 8) & 255) + 0.5f)
                            << (c * 8);
                }
            }
        }
    });
    for (size_t k = 0; k < parts.size(); ++k)
        queue.WriteBuffer(lookCorners, uint64_t(model->parts[parts[k]].firstTriangle) * 3 * sizeof(LookCorner), made[k].data(),
            made[k].size() * sizeof(LookCorner));
    lookSeen = model->moved();
}

/// What the strokes' buffers are bound in, once they are new.
void GpuPainter::State::makeGroups()
{
    gatherGroup = group(gather.GetBindGroupLayout(0), {{0, frame}, {2, strokes}, {3, seen}, {4, draws}, {5, wide}, {6, thin}});
    paintGroup = group(paintLayout, {{0, frame}, {1, dabs}, {2, strokes}, {3, seen}, {4, places}});
    projectGroup = nullptr;
}

void GpuPainter::State::size(int w, int h, bool twice)
{
    const auto bind = [&] {
        projectGroup = group(project.GetBindGroupLayout(0), {{0, frame}, {1, dabs}, {2, strokes}, {3, seen}}, modelDepth.CreateView());
    };
    if (w == width && h == height && twice == fine)
    {
        if (!projectGroup)
            bind();
        return;
    }
    width = w;
    height = h;
    fine = twice;
    using Usage = wgpu::TextureUsage;
    const uint32_t scale = fine ? 2 : 1;
    const uint32_t wide_ = static_cast<uint32_t>(w) * scale;
    const uint32_t high = static_cast<uint32_t>(h) * scale;
    modelDepth = texture(static_cast<uint32_t>(w) * kDepthScale, static_cast<uint32_t>(h) * kDepthScale, kDepthFormat,
        Usage::RenderAttachment | Usage::TextureBinding, 1);
    picture = texture(wide_, high, kColorFormat, Usage::RenderAttachment | Usage::CopySrc, 1);
    samples = texture(wide_, high, kColorFormat, Usage::RenderAttachment, 4);
    samplesDepth = texture(wide_, high, kDepthFormat, Usage::RenderAttachment, 4);
    wgpu::BufferDescriptor back;
    back.size = static_cast<uint64_t>((wide_ * 4 + 255) / 256 * 256) * high;
    back.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead;
    pictureBack = device.CreateBuffer(&back);
    guideGroup = group(guide.GetBindGroupLayout(0), {{0, frame}}, modelDepth.CreateView());
    bind();
}

GpuPainter::GpuPainter()
    : _state(std::make_unique<State>())
{}

GpuPainter::~GpuPainter() = default;

std::string GpuPainter::device() const
{
    return _state->name;
}

size_t GpuPainter::megabytes() const
{
    size_t bytes = 0;
    for (const wgpu::Buffer& held : {_state->dabs, _state->seen, _state->strokes, _state->wide, _state->thin, _state->ordered,
             _state->corners})
        bytes += held ? held.GetSize() : 0;
    return bytes >> 20;
}

std::unique_ptr<GpuPainter> GpuPainter::make(const Model& model, const std::vector<SurfaceStroke>& strokes, std::string& error)
{
    std::unique_ptr<GpuPainter> painter(new GpuPainter());
    State& state = *painter->_state;
    state.model = &model;
    if (!state.open(error))
        return nullptr;
    state.load();
    if (!state.change(strokes, 0, error))
        return nullptr;
    // Errors in the shaders and buffers come once the work so far is done.
    state.wait(state.queue.OnSubmittedWorkDone(
        wgpu::CallbackMode::WaitAnyOnly, [](wgpu::QueueWorkDoneStatus, wgpu::StringView) {}));
    if (!state.failure.empty())
    {
        error = state.failure;
        return nullptr;
    }
    return painter;
}

bool GpuPainter::change(const std::vector<SurfaceStroke>& strokes, size_t first, std::string& error)
{
    return _state->change(strokes, first, error);
}

void GpuPainter::posed(const std::vector<SurfaceStroke>& strokes)
{
    _state->posed(strokes);
}

void GpuPainter::hide(size_t stroke, bool hidden)
{
    State& s = *_state;
    if (stroke >= s.strokeCount)
        return;
    const auto after = std::upper_bound(s.batches.begin(), s.batches.end(), stroke, [](size_t i, const State::Batch& batch) { return i < batch.first; });
    const State::Batch& batch = *(after - 1);
    const auto put = [&](size_t i) {
        GpuStroke& held = s.held[i];
        held.traits = hidden ? held.traits | kHidden : held.traits & ~kHidden;
        s.queue.WriteBuffer(s.strokes, i * sizeof(GpuStroke), &held, sizeof(held));
    };
    const size_t own = batch.held + (stroke - batch.first);
    put(own);
    // And on the copies.
    const size_t end = after == s.batches.end() ? s.held.size() : after->held;
    for (size_t i = own + 1; batch.copies && i < end; ++i)
        if (s.strokeOf[i] == stroke)
            put(i);
}

Picture GpuPainter::render(const Camera& camera, const RenderSettings& settings, const Color* paper, const PictureOptions& view,
    std::string& error, PictureStats* stats)
{
    State& s = *_state;
    const bool fine = view.fine;
    const auto started = std::chrono::steady_clock::now();
    wgpu::Limits limits;
    s.device.GetLimits(&limits);
    if (camera.width < 1 || camera.height < 1
        || static_cast<uint32_t>(std::max(camera.width, camera.height)) > limits.maxTextureDimension2D / 2)
    {
        error = "The picture is too large for the graphics card.";
        return {};
    }
    s.size(camera.width, camera.height, fine);
    const bool materials = view.guide == Guide::Materials;
    if (materials)
    {
        if (!s.look)
            s.makeLook();
        s.writeLook();
    }

    const CameraAxes axes = cameraAxes(camera);
    Frame frame{};
    const auto put = [](float (&to)[4], const Vec3& v) {
        to[0] = static_cast<float>(v.x);
        to[1] = static_cast<float>(v.y);
        to[2] = static_cast<float>(v.z);
    };
    put(frame.eye, camera.eye);
    put(frame.right, axes.right);
    put(frame.down, axes.down);
    put(frame.forward, axes.forward);
    frame.focal = static_cast<float>(camera.height * 0.5 / std::tan(camera.fov * kPi / 360.0));
    frame.cx = camera.width * 0.5f;
    frame.cy = camera.height * 0.5f;
    frame.nearest = static_cast<float>(camera.nearest);
    frame.width = static_cast<float>(camera.width);
    frame.height = static_cast<float>(camera.height);
    frame.depthScale = kDepthScale;
    frame.hazeHalf = static_cast<float>(settings.hazeHalf);
    frame.haze[0] = settings.haze.r;
    frame.haze[1] = settings.haze.g;
    frame.haze[2] = settings.haze.b;
    frame.strokeCount = static_cast<uint32_t>(s.held.size());
    frame.dabCount = s.dabCount;
    frame.bristleRanks = kMostBristles + 1;
    frame.occlusion = settings.occlusion ? 1 : 0;
    frame.pictureScale = fine ? 2.0f : 1.0f;
    s.queue.WriteBuffer(s.frame, 0, &frame, sizeof(frame));

    // A stroke's place is its part's plus its own among that part's.
    std::vector<uint32_t> places(s.countOf.size());
    uint32_t next = 0;
    for (const uint32_t part : objectOrder(*s.model, camera.eye))
    {
        places[part] = next;
        next += s.countOf[part];
    }
    s.queue.WriteBuffer(s.places, 0, places.data(), places.size() * 4);
    s.order(places);
    const Draws draws{kWideSides, 0, 0, 0, kThinSides, 0, 0, 0, 0};
    s.queue.WriteBuffer(s.draws, 0, &draws, sizeof(draws));

    wgpu::CommandEncoder encoder = s.device.CreateCommandEncoder();
    {
        wgpu::RenderPassDepthStencilAttachment attachment;
        attachment.view = s.modelDepth.CreateView();
        attachment.depthLoadOp = wgpu::LoadOp::Clear;
        attachment.depthStoreOp = wgpu::StoreOp::Store;
        attachment.depthClearValue = 0.0f;
        wgpu::RenderPassDescriptor descriptor;
        descriptor.depthStencilAttachment = &attachment;
        wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&descriptor);
        pass.SetPipeline(s.depth);
        pass.SetBindGroup(0, s.depthGroup);
        pass.SetVertexBuffer(0, s.corners);
        pass.Draw(s.cornerCount);
        pass.End();
    }
    {
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(s.project);
        pass.SetBindGroup(0, s.projectGroup);
        pass.DispatchWorkgroups((s.dabCount + 255) / 256);
        pass.SetPipeline(s.gather);
        pass.SetBindGroup(0, s.gatherGroup);
        pass.DispatchWorkgroups((static_cast<uint32_t>(s.held.size()) + 63) / 64);
        pass.SetPipeline(s.settle);
        pass.SetBindGroup(0, s.settleGroup);
        pass.DispatchWorkgroups(1);
        pass.End();
    }
    {
        wgpu::RenderPassColorAttachment color;
        color.view = s.samples.CreateView();
        color.resolveTarget = s.picture.CreateView();
        color.loadOp = wgpu::LoadOp::Clear;
        color.storeOp = wgpu::StoreOp::Discard;
        // Over nothing, the color of an edge comes out multiplied by how
        // much of the pixel is covered.
        if (paper)
            color.clearValue = {paper->r, paper->g, paper->b, 1.0};
        else
            color.clearValue = {0.0, 0.0, 0.0, 0.0};
        if (materials)
        {
            // Before the paint, whose depths are its places in the painting.
            wgpu::RenderPassColorAttachment under = color;
            under.resolveTarget = nullptr;
            under.storeOp = wgpu::StoreOp::Store;
            color.loadOp = wgpu::LoadOp::Load;
            wgpu::RenderPassDepthStencilAttachment depths;
            depths.view = s.samplesDepth.CreateView();
            depths.depthLoadOp = wgpu::LoadOp::Clear;
            depths.depthStoreOp = wgpu::StoreOp::Discard;
            depths.depthClearValue = 0.0f;
            wgpu::RenderPassDescriptor descriptor;
            descriptor.colorAttachmentCount = 1;
            descriptor.colorAttachments = &under;
            descriptor.depthStencilAttachment = &depths;
            wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&descriptor);
            pass.SetPipeline(s.look);
            pass.SetVertexBuffer(0, s.corners);
            pass.SetVertexBuffer(1, s.lookCorners);
            for (const State::Run& run : s.runs)
            {
                pass.SetBindGroup(0, run.group);
                pass.Draw(run.count, 1, run.first);
            }
            pass.End();
        }
        wgpu::RenderPassDepthStencilAttachment attachment;
        attachment.view = s.samplesDepth.CreateView();
        attachment.depthLoadOp = wgpu::LoadOp::Clear;
        attachment.depthStoreOp = wgpu::StoreOp::Discard;
        attachment.depthClearValue = 0.0f;
        wgpu::RenderPassDescriptor descriptor;
        descriptor.colorAttachmentCount = 1;
        descriptor.colorAttachments = &color;
        descriptor.depthStencilAttachment = &attachment;
        wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&descriptor);
        if (view.guide == Guide::Clay)
        {
            pass.SetPipeline(s.guide);
            pass.SetBindGroup(0, s.guideGroup);
            pass.Draw(3);
        }
        pass.SetBindGroup(0, s.paintGroup);
        pass.SetPipeline(s.widePieces);
        pass.SetBindGroup(1, s.wideGroup);
        pass.DrawIndirect(s.draws, 0);
        pass.SetPipeline(s.thinPieces);
        pass.SetBindGroup(1, s.thinGroup);
        pass.DrawIndirect(s.draws, 16);
        if (s.orderedCount > 0)
        {
            pass.SetPipeline(s.orderedPieces);
            pass.SetBindGroup(1, s.orderedGroup);
            pass.Draw(kWideSides, s.orderedCount);
        }
        pass.End();
    }
    wgpu::CommandBuffer commands = encoder.Finish();
    s.queue.Submit(1, &commands);
    const double prepareMs = since(started);
    const auto drawing = std::chrono::steady_clock::now();
    s.wait(s.queue.OnSubmittedWorkDone(wgpu::CallbackMode::WaitAnyOnly, [](wgpu::QueueWorkDoneStatus, wgpu::StringView) {}));
    const double drawMs = since(drawing);

    // Back to the processor, to save.
    const auto reading = std::chrono::steady_clock::now();
    const uint32_t scale = fine ? 2 : 1;
    const uint32_t wide = static_cast<uint32_t>(camera.width) * scale;
    const uint32_t high = static_cast<uint32_t>(camera.height) * scale;
    const uint32_t rowBytes = (wide * 4 + 255) / 256 * 256;
    encoder = s.device.CreateCommandEncoder();
    wgpu::TexelCopyTextureInfo from;
    from.texture = s.picture;
    wgpu::TexelCopyBufferInfo to;
    to.buffer = s.pictureBack;
    to.layout.bytesPerRow = rowBytes;
    to.layout.rowsPerImage = high;
    const wgpu::Extent3D extent{wide, high, 1};
    encoder.CopyTextureToBuffer(&from, &to, &extent);
    encoder.CopyBufferToBuffer(s.draws, 0, s.drawsBack, 0, sizeof(Draws));
    commands = encoder.Finish();
    s.queue.Submit(1, &commands);
    bool mapped = true;
    const auto map = [&](const wgpu::Buffer& buffer) {
        bool ready = false;
        s.wait(buffer.MapAsync(wgpu::MapMode::Read, 0, buffer.GetSize(), wgpu::CallbackMode::WaitAnyOnly,
            [&](wgpu::MapAsyncStatus status, wgpu::StringView) { ready = status == wgpu::MapAsyncStatus::Success; }));
        mapped = mapped && ready;
    };
    map(s.pictureBack);
    map(s.drawsBack);
    if (!s.failure.empty() || !mapped)
    {
        error = s.failure.empty() ? "The picture could not be read back." : s.failure;
        return {};
    }
    Picture picture;
    picture.width = camera.width;
    picture.height = camera.height;
    picture.rgba.resize(static_cast<size_t>(camera.width) * camera.height * 4);
    const auto* bytes = static_cast<const uint8_t*>(s.pictureBack.GetConstMappedRange());
    fla::parallelRows(camera.height, camera.width, [&](int y) {
        uint8_t* row = picture.rgba.data() + static_cast<size_t>(y) * camera.width * 4;
        const uint8_t* above = bytes + static_cast<size_t>(y) * scale * rowBytes;
        if (!fine)
        {
            std::memcpy(row, above, static_cast<size_t>(camera.width) * 4);
            return;
        }
        const uint8_t* below = above + rowBytes;
        for (int x = 0; x < camera.width * 4; ++x)
        {
            const int left = x / 4 * 8 + x % 4;
            row[x] = static_cast<uint8_t>((above[left] + above[left + 4] + below[left] + below[left + 4] + 2) / 4);
        }
    });
    Draws drawn;
    std::memcpy(&drawn, s.drawsBack.GetConstMappedRange(), sizeof(drawn));
    s.pictureBack.Unmap();
    s.drawsBack.Unmap();
    if (stats)
        *stats = {prepareMs, drawMs, since(reading), drawn.wide, drawn.thin, drawn.dropped};
    return picture;
}

} // namespace painted3d
