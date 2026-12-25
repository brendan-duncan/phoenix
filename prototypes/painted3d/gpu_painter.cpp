#include "gpu_painter.h"
#include "gpu_painter.wgsl.h"

#include "../../src/util/parallel.h"

#include <webgpu/webgpu_cpp.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <numeric>

namespace painted3d {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr wgpu::TextureFormat kColorFormat = wgpu::TextureFormat::RGBA8Unorm;
constexpr wgpu::TextureFormat kDepthFormat = wgpu::TextureFormat::Depth32Float;
/// Depths kept across each pixel to hide strokes by, as render() keeps them.
constexpr uint32_t kDepthScale = 2;
/// Room for the pieces one frame draws.
constexpr uint64_t kWidePieces = 4u << 20;
constexpr uint64_t kThinPieces = 12u << 20;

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
};
struct Draws
{
    uint32_t wideVertices, wide, a, b;
    uint32_t thinVertices, thin, c, d;
    uint32_t dropped;
};
static_assert(sizeof(Frame) == 128 && sizeof(GpuDab) == 32 && sizeof(GpuStroke) == 48 && sizeof(Draws) == 36);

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

    uint32_t strokeCount = 0;
    uint32_t dabCount = 0;
    uint32_t cornerCount = 0;
    uint32_t orderedCount = 0;
    uint32_t bristleRanks = 1;
    size_t bytes = 0;
    /// Each part's first stroke and how many it has, as sorted by part.
    std::vector<uint32_t> firstOf;
    std::vector<uint32_t> countOf;

    wgpu::Buffer frame, dabs, strokes, seen, draws, wide, thin, ordered, places, corners, drawsBack, pictureBack;
    wgpu::ComputePipeline project, gather, settle;
    wgpu::RenderPipeline depth, widePieces, thinPieces, orderedPieces;
    wgpu::BindGroup depthGroup, projectGroup, gatherGroup, settleGroup, paintGroup, wideGroup, thinGroup, orderedGroup;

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
        bytes += descriptor.size;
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
    bool load(const std::vector<SurfaceStroke>& painted, std::string& error);
    void makePipelines();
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

bool GpuPainter::State::load(const std::vector<SurfaceStroke>& painted, std::string& error)
{
    // By part, so that a frame only has to say where each part's strokes go.
    std::vector<uint32_t> order(painted.size());
    std::iota(order.begin(), order.end(), 0u);
    std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return painted[a].part < painted[b].part; });
    firstOf.assign(model->parts.size(), 0);
    countOf.assign(model->parts.size(), 0);
    std::vector<GpuStroke> gpuStrokes(painted.size());
    uint64_t total = 0;
    uint32_t bristles = 0;
    for (size_t i = 0; i < order.size(); ++i)
    {
        const SurfaceStroke& from = painted[order[i]];
        const uint32_t few = static_cast<uint32_t>(std::clamp(from.bristles, 0, 255));
        gpuStrokes[i] = {{from.color.r, from.color.g, from.color.b}, from.opacity, static_cast<uint32_t>(total),
            static_cast<uint32_t>(from.dabs.size()), from.part, from.seed, from.grain, from.haze, from.facing,
            few | (from.standing ? 256u : 0u)};
        total += from.dabs.size();
        bristles = std::max(bristles, few);
        if (countOf[from.part]++ == 0)
            firstOf[from.part] = static_cast<uint32_t>(i);
    }
    bristleRanks = bristles + 1;
    // The depth buffer tells 2^24 places in the painting apart.
    wgpu::Limits limits;
    device.GetLimits(&limits);
    if ((painted.size() + 1) * static_cast<uint64_t>(bristleRanks) >= (1u << 24)
        || total * sizeof(GpuDab) > std::min<uint64_t>(limits.maxStorageBufferBindingSize, limits.maxBufferSize)
        || total / 256 >= limits.maxComputeWorkgroupsPerDimension || painted.size() / 64 >= limits.maxComputeWorkgroupsPerDimension)
    {
        error = "The painting has too many strokes for the graphics card.";
        return false;
    }
    strokeCount = static_cast<uint32_t>(painted.size());
    dabCount = static_cast<uint32_t>(total);

    std::vector<GpuDab> gpuDabs(total);
    fla::parallelFor(order.size(), 1024, [&](size_t from, size_t to) {
        for (size_t i = from; i < to; ++i)
        {
            const SurfaceStroke& stroke = painted[order[i]];
            for (size_t k = 0; k < stroke.dabs.size(); ++k)
            {
                const SurfaceDab& dab = stroke.dabs[k];
                const Triangle& t = model->triangles[dab.triangle];
                const Vec3& a = model->positions[t.a];
                const Vec3 ab = model->positions[t.b] - a;
                const Vec3 at = a + ab * dab.u + (model->positions[t.c] - a) * dab.v;
                const Vec3 normal = model->normal(dab.triangle);
                const Vec3 along = normalized(ab);
                const Vec3 turned = along * std::cos(dab.angle) + cross(normal, along) * std::sin(dab.angle);
                gpuDabs[gpuStrokes[i].first + k] = {{static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z)},
                    static_cast<uint32_t>(i), packedDirection(normal), packedDirection(turned),
                    halfFloat(dab.width) | halfFloat(dab.height) << 16, dab.lift};
            }
        }
    });

    // Strokes that show what is under them have to be drawn in order.
    std::vector<uint32_t> through;
    for (const GpuStroke& stroke : gpuStrokes)
        if (stroke.opacity < 1.0f)
            for (uint32_t bristle = 0; bristle <= (stroke.traits & 255u); ++bristle)
                for (uint32_t k = 0; k < stroke.count; ++k)
                {
                    through.push_back(stroke.first + k);
                    through.push_back(bristle);
                }
    orderedCount = static_cast<uint32_t>(through.size() / 2);

    std::vector<float> points;
    points.reserve(model->triangles.size() * 9);
    for (const Triangle& t : model->triangles)
        for (const uint32_t corner : {t.a, t.b, t.c})
            for (const double v : {model->positions[corner].x, model->positions[corner].y, model->positions[corner].z})
                points.push_back(static_cast<float>(v));
    cornerCount = static_cast<uint32_t>(points.size() / 3);

    using Usage = wgpu::BufferUsage;
    const uint64_t largest = limits.maxStorageBufferBindingSize / 8;
    frame = buffer(sizeof(Frame), Usage::Uniform);
    dabs = buffer(total * sizeof(GpuDab), Usage::Storage, gpuDabs.data());
    strokes = buffer(gpuStrokes.size() * sizeof(GpuStroke), Usage::Storage, gpuStrokes.data());
    seen = buffer(total * sizeof(GpuDab), Usage::Storage);
    draws = buffer(sizeof(Draws), Usage::Storage | Usage::Indirect | Usage::CopySrc);
    wide = buffer(std::min(kWidePieces, largest) * 8, Usage::Storage);
    thin = buffer(std::min(kThinPieces, largest) * 8, Usage::Storage);
    ordered = buffer(through.size() * 4, Usage::Storage, through.data());
    places = buffer(model->parts.size() * 4, Usage::Storage);
    corners = buffer(points.size() * 4, Usage::Vertex, points.data());
    drawsBack = buffer(sizeof(Draws), Usage::MapRead);
    makePipelines();
    return true;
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
        depth = device.CreateRenderPipeline(&descriptor);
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
    gatherGroup = group(gather.GetBindGroupLayout(0), {{0, frame}, {2, strokes}, {3, seen}, {4, draws}, {5, wide}, {6, thin}});
    paintGroup = group(layouts[0], {{0, frame}, {1, dabs}, {2, strokes}, {3, seen}, {4, places}});
    wideGroup = group(layouts[1], {{0, wide}});
    thinGroup = group(layouts[1], {{0, thin}});
    orderedGroup = group(layouts[1], {{0, ordered}});
}

void GpuPainter::State::size(int w, int h, bool twice)
{
    if (w == width && h == height && twice == fine)
        return;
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
    projectGroup = group(project.GetBindGroupLayout(0), {{0, frame}, {1, dabs}, {2, strokes}, {3, seen}}, modelDepth.CreateView());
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
    return _state->bytes >> 20;
}

std::unique_ptr<GpuPainter> GpuPainter::make(const Model& model, const std::vector<SurfaceStroke>& strokes, std::string& error)
{
    std::unique_ptr<GpuPainter> painter(new GpuPainter());
    State& state = *painter->_state;
    state.model = &model;
    if (!state.open(error) || !state.load(strokes, error))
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

Picture GpuPainter::render(const Camera& camera, const RenderSettings& settings, const Color& paper, bool fine,
    std::string& error, GpuStats* stats)
{
    State& s = *_state;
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
    frame.strokeCount = s.strokeCount;
    frame.dabCount = s.dabCount;
    frame.bristleRanks = s.bristleRanks;
    frame.occlusion = settings.occlusion ? 1 : 0;
    s.queue.WriteBuffer(s.frame, 0, &frame, sizeof(frame));

    // A stroke's place is its part's plus its own number; the sum wraps round.
    std::vector<uint32_t> places(s.firstOf.size());
    uint32_t next = 0;
    for (const uint32_t part : objectOrder(*s.model, camera.eye))
    {
        places[part] = next - s.firstOf[part];
        next += s.countOf[part];
    }
    s.queue.WriteBuffer(s.places, 0, places.data(), places.size() * 4);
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
        pass.DispatchWorkgroups((s.strokeCount + 63) / 64);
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
        color.clearValue = {paper.r, paper.g, paper.b, 1.0};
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
