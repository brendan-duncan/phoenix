#include "gpu_painter.h"
#include "gpu_painter.wgsl.h"

#include "../util/parallel.h"

#include <webgpu/webgpu_cpp.h>
#ifdef __EMSCRIPTEN__
#include <emscripten/val.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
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
/// The depth buffer tells 2^24 places in the painting apart.
constexpr uint64_t kMostStrokes = (uint64_t(1) << 24) / (kMostBristles + 1) - 1;
constexpr uint32_t kHidden = 512;
/// Kept at rest, for the copies of a model.
constexpr uint32_t kCopied = 1024;
constexpr uint32_t kInShadow = 2048;
constexpr uint32_t kLit = 4096;
/// How many dabs are drawn at one time when there are more than that in view,
/// which is what there is room for as they are seen.
constexpr uint64_t kAtOnce = 1u << 20;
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
    uint32_t bristleRanks, occlusion;
    float pictureScale, thickness;
    float wobble;
    uint32_t boil;
    float drawn, each;
    float light[4];
    uint32_t drawing, alone;
    float strokes, nearer;
};
struct GpuDab
{
    float at[3];
    uint32_t stroke;
    uint32_t normal;
    uint32_t along;
    uint32_t size;
    uint32_t lift;
};
struct GpuStroke
{
    float color[3];
    float opacity;
    uint32_t first, count, part, seed;
    float grain, haze, facing;
    uint32_t traits;
    uint32_t rank;
    uint32_t place, drawing;
    uint32_t pad;
};
struct GpuInstance
{
    float rows[3][4];
    uint32_t dabFirst, dabCount, seenFirst, strokeFirst;
    uint32_t strokeCount, strokeBase, partOn, copied;
};
struct Draws
{
    uint32_t wideVertices, wide, a, b;
    uint32_t thinVertices, thin, c, d;
    uint32_t dropped;
};
static_assert(sizeof(Frame) == 176 && sizeof(GpuDab) == 32 && sizeof(GpuStroke) == 64 && sizeof(Draws) == 36 && sizeof(GpuInstance) == 80);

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

/// The same with a sign, and two of them as one number.
uint32_t signedHalf(float value)
{
    return halfFloat(std::fabs(value)) | (value < 0.0f ? 0x8000u : 0u);
}
uint32_t bitsOf(float value)
{
    uint32_t bits;
    std::memcpy(&bits, &value, 4);
    return bits;
}

double since(std::chrono::steady_clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

/// A painting is larger than the buffers every WebGPU device promises.
wgpu::Limits roomyLimits(const wgpu::Adapter& adapter)
{
    wgpu::Limits most;
    adapter.GetLimits(&most);
    wgpu::Limits wanted;
    wanted.maxBufferSize = most.maxBufferSize;
    wanted.maxStorageBufferBindingSize = most.maxStorageBufferBindingSize;
    wanted.maxTextureDimension2D = most.maxTextureDimension2D;
    return wanted;
}

#ifdef __EMSCRIPTEN__
void tellBrowser();
#endif

/// Says in \a failure what goes wrong on a device from now on.
void listen(wgpu::DeviceDescriptor& descriptor, std::string* failure)
{
    descriptor.SetUncapturedErrorCallback(
        [](const wgpu::Device&, wgpu::ErrorType, wgpu::StringView message, std::string* failure) {
            if (failure->empty())
                *failure = std::string(std::string_view(message));
#ifdef __EMSCRIPTEN__
            tellBrowser();
#endif
        },
        failure);
    descriptor.SetDeviceLostCallback(wgpu::CallbackMode::AllowSpontaneous,
        [](const wgpu::Device&, wgpu::DeviceLostReason reason, wgpu::StringView message, std::string* failure) {
            if (reason == wgpu::DeviceLostReason::Destroyed || reason == wgpu::DeviceLostReason::CallbackCancelled)
                return;
            if (failure->empty())
                *failure = "The graphics card was lost: " + std::string(std::string_view(message));
#ifdef __EMSCRIPTEN__
            tellBrowser();
#endif
        },
        failure);
}

/// What goes wrong on a device that others draw with too, while this lives,
/// said in \a failure and not to them. In a browser it is known some time
/// after.
class OwnErrors
{
public:
    OwnErrors(const wgpu::Instance& instance, const wgpu::Device& device, const std::shared_ptr<std::string>& failure)
        : _instance(instance)
        , _device(failure ? device : nullptr)
        , _failure(failure)
    {
        for (const wgpu::ErrorFilter filter : kFilters)
            if (_device)
                _device.PushErrorScope(filter);
    }
    ~OwnErrors()
    {
        for (size_t i = 0; _device && i < std::size(kFilters); ++i)
        {
            // Kept until it is called, which it always is.
            auto* kept = new std::shared_ptr<std::string>(_failure);
#ifdef __EMSCRIPTEN__
            constexpr wgpu::CallbackMode mode = wgpu::CallbackMode::AllowSpontaneous;
#else
            constexpr wgpu::CallbackMode mode = wgpu::CallbackMode::WaitAnyOnly;
#endif
            const wgpu::Future said = _device.PopErrorScope(mode,
                [](wgpu::PopErrorScopeStatus, wgpu::ErrorType type, wgpu::StringView message, std::shared_ptr<std::string>* kept) {
                    const bool bad = type != wgpu::ErrorType::NoError && (*kept)->empty();
                    if (bad)
                        **kept = std::string(std::string_view(message));
                    if (bad && (*kept)->empty())
                        **kept = "The graphics card can't draw the painting.";
                    delete kept;
#ifdef __EMSCRIPTEN__
                    if (bad)
                        tellBrowser();
#endif
                },
                kept);
#ifdef __EMSCRIPTEN__
            (void)said;
#else
            _instance.WaitAny(said, UINT64_MAX);
#endif
        }
    }

private:
    static constexpr wgpu::ErrorFilter kFilters[] = {wgpu::ErrorFilter::Internal, wgpu::ErrorFilter::OutOfMemory, wgpu::ErrorFilter::Validation};
    wgpu::Instance _instance;
    wgpu::Device _device;
    std::shared_ptr<std::string> _failure;
};

#ifdef __EMSCRIPTEN__
/// The device all paintings share in a browser, which hands it over some
/// time after it is asked. What goes wrong is said then as well, so a frame
/// that fails is only known to have once the next is drawn. The stage has a
/// device of its own, which goes on when this one fails.
struct Browser
{
    wgpu::Instance instance;
    wgpu::Adapter adapter;
    wgpu::Device device;
    std::string failure;
    bool asked = false;
    bool settled = false;
    std::function<void()> changed;

    static Browser& get()
    {
        // Never taken down: the page may still call back as it closes.
        static Browser* const one = new Browser;
        return *one;
    }
    void settle(const std::string& why)
    {
        settled = true;
        failure = why;
        tellBrowser();
    }
    void ask()
    {
        if (asked)
            return;
        asked = true;
        const char* off = std::getenv("PHOENIX_GPU_DISABLE");
        if (off && std::atoi(off))
        {
            settled = true;
            failure = "No graphics card: WebGPU is turned off (PHOENIX_GPU_DISABLE).";
            return;
        }
        instance = wgpu::CreateInstance(nullptr);
        if (!instance)
        {
            settled = true;
            failure = "No WebGPU here.";
            return;
        }
        wgpu::RequestAdapterOptions options;
        options.powerPreference = wgpu::PowerPreference::HighPerformance;
        instance.RequestAdapter(&options, wgpu::CallbackMode::AllowSpontaneous,
            [](wgpu::RequestAdapterStatus status, wgpu::Adapter found, wgpu::StringView message) {
                Browser& self = get();
                if (status != wgpu::RequestAdapterStatus::Success || !found)
                {
                    self.settle("No graphics card: " + std::string(std::string_view(message)));
                    return;
                }
                self.adapter = std::move(found);
                const wgpu::Limits wanted = roomyLimits(self.adapter);
                wgpu::DeviceDescriptor descriptor{};
                descriptor.requiredLimits = &wanted;
                listen(descriptor, &self.failure);
                self.adapter.RequestDevice(&descriptor, wgpu::CallbackMode::AllowSpontaneous,
                    [](wgpu::RequestDeviceStatus status, wgpu::Device made, wgpu::StringView message) {
                        Browser& self = get();
                        if (status == wgpu::RequestDeviceStatus::Success)
                            self.device = std::move(made);
                        self.settle(self.device ? std::string()
                                                : "The graphics card can't be used: " + std::string(std::string_view(message)));
                    });
            });
    }
};

void tellBrowser()
{
    if (Browser::get().changed)
        Browser::get().changed();
}

/// Where a frame is drawn in a browser, and how it comes back at once: a
/// canvas that is not in the page, whose picture is put on a second one that
/// can be read from without waiting for a promise.
class BrowserPicture
{
public:
    BrowserPicture()
    {
        static int count = 0;
        _name = "!phoenixpaint" + std::to_string(++count);
    }
    ~BrowserPicture()
    {
        if (!_canvas.isUndefined())
            emscripten::val::module_property("specialHTMLTargets").delete_(_name);
    }
    BrowserPicture(const BrowserPicture&) = delete;
    BrowserPicture& operator=(const BrowserPicture&) = delete;

    bool size(const wgpu::Instance& instance, const wgpu::Device& device, uint32_t width, uint32_t height)
    {
        using emscripten::val;
        if (_canvas.isUndefined())
        {
            _canvas = val::global("document").call<val>("createElement", std::string("canvas"));
            _reading = val::global("document").call<val>("createElement", std::string("canvas"));
            val options = val::object();
            options.set("willReadFrequently", true);
            _context = _reading.call<val>("getContext", std::string("2d"), options);
            val::module_property("specialHTMLTargets").set(_name, _canvas);
            wgpu::EmscriptenSurfaceSourceCanvasHTMLSelector source;
            source.selector = std::string_view(_name);
            wgpu::SurfaceDescriptor descriptor{};
            descriptor.nextInChain = &source;
            _surface = instance.CreateSurface(&descriptor);
        }
        if (!_surface || _context.isNull())
            return false;
        _canvas.set("width", width);
        _canvas.set("height", height);
        wgpu::SurfaceConfiguration configuration{};
        configuration.device = device;
        configuration.format = kColorFormat;
        configuration.usage = wgpu::TextureUsage::RenderAttachment;
        configuration.width = width;
        configuration.height = height;
        configuration.alphaMode = wgpu::CompositeAlphaMode::Premultiplied;
        configuration.presentMode = wgpu::PresentMode::Fifo;
        _surface.Configure(&configuration);
        return true;
    }
    /// What this frame is to be drawn into.
    wgpu::Texture texture() const
    {
        wgpu::SurfaceTexture current;
        _surface.GetCurrentTexture(&current);
        return current.texture;
    }
    /// The frame just drawn, made \a width by \a height, its colors
    /// multiplied by their alpha.
    void read(int width, int height, std::vector<uint8_t>& rgba)
    {
        using emscripten::val;
        if (_reading["width"].as<int>() != width || _reading["height"].as<int>() != height)
        {
            _reading.set("width", width);
            _reading.set("height", height);
        }
        // In place of the last one, not over it. Half as large, a pixel is
        // the mean of the four it is made of.
        _context.set("globalCompositeOperation", std::string("copy"));
        _context.set("imageSmoothingEnabled", true);
        _context.set("imageSmoothingQuality", std::string("low"));
        _context.call<void>("drawImage", _canvas, 0, 0, width, height);
        const val data = _context.call<val>("getImageData", 0, 0, width, height)["data"];
        rgba.resize(static_cast<size_t>(width) * height * 4);
        val(emscripten::typed_memory_view(rgba.size(), rgba.data())).call<void>("set", data);
        fla::parallelRows(height, width, [&](int y) {
            uint8_t* at = rgba.data() + static_cast<size_t>(y) * width * 4;
            for (int x = 0; x < width; ++x, at += 4)
                if (at[3] != 255)
                    for (int c = 0; c < 3; ++c)
                        at[c] = static_cast<uint8_t>((at[c] * at[3] + 127) / 255);
        });
    }

private:
    std::string _name;
    emscripten::val _canvas = emscripten::val::undefined();
    emscripten::val _reading = emscripten::val::undefined();
    emscripten::val _context = emscripten::val::null();
    wgpu::Surface _surface;
};
#endif

} // namespace

struct GpuPainter::State
{
    const Model* model = nullptr;
    wgpu::Instance instance;
    wgpu::Adapter adapter;
    wgpu::Device device;
    wgpu::Queue queue;
    std::string name;
    /// What went wrong on the device, when something did.
    std::string ownFailure;
    std::string* failure = &ownFailure;
#ifdef __EMSCRIPTEN__
    BrowserPicture browser;
#endif

    uint32_t dabCount = 0;
    uint32_t cornerCount = 0;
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
        /// The first of its runs.
        size_t runs = 0;
    };
    std::vector<Batch> batches;
    size_t strokeCount = 0;
    /// Strokes held one after another that are drawn together: once as they
    /// lie, or as they are at rest for every copy of an item.
    struct Run
    {
        uint32_t first = 0;
        uint32_t count = 0;
        uint32_t dabFirst = 0;
        uint32_t dabCount = 0;
        int32_t copiesOf = -1;
        /// Where the dabs of copies are at rest, unless those bend, and how
        /// far they reach.
        Bounds bounds;
        double reach = 0.0;
    };
    std::vector<Run> drawn;
    /// How many strokes at rest each part has, for its copies.
    std::vector<uint32_t> restOf;
    /// A run where it is drawn in this frame.
    struct Shown
    {
        size_t run = 0;
        uint32_t partOn = 0;
        Matrix whole;
        /// How far on the triangles are of a copy that bends, or -1.
        int64_t trianglesOn = -1;
        bool operator==(const Shown& o) const { return run == o.run && partOn == o.partOn; }
    };
    /// What is drawn at one time, with the pieces of the strokes that let
    /// what is under them through.
    struct Round
    {
        std::vector<size_t> shown;
        std::vector<uint32_t> pieces;
        bool opaque = false;
    };
    std::vector<Round> rounds;
    std::vector<Shown> roundsFor;
    /// Whether the pieces are not on the graphics card yet.
    bool roundsNew = false;
    /// What a round needs there.
    struct Room
    {
        wgpu::Buffer table, starts, ordered;
        wgpu::BindGroup project, gather, paint, orderedGroup;
    };
    std::vector<Room> rooms;
    uint64_t seenRoom = 0;
    uint64_t atOnce = kAtOnce;
    /// Around the copies that bend, how much larger the most stretched of
    /// each is than at rest, and when that was so.
    struct Box
    {
        Bounds bounds;
        double grown = 0.0;
        uint64_t moved = 0;
    };
    std::vector<Box> boxes;
    /// Whether the corners can be read as the dabs are, for those.
    bool cornersRead = true;
    /// The model's pose that the graphics card has.
    uint64_t poseSeen = 0;
    std::vector<uint32_t> countOf;
    /// How many strokes and dabs there is room for.
    uint64_t strokeRoom = 0;
    uint64_t dabRoom = 0;
    /// The strokes that let what is under them through, and the places of
    /// the parts their pieces were last put in order for.
    std::vector<uint32_t> through;
    std::vector<uint32_t> orderedFor;

    wgpu::Buffer frame, dabs, strokes, seen, draws, wide, thin, places, corners, drawsNone, drawsBack, pictureBack, noCorners;
    wgpu::ComputePipeline project, gather, settle;
    wgpu::RenderPipeline depth, widePieces, thinPieces, orderedPieces, guide, wire;
    /// The model in its own colors, made when first asked for: corners in
    /// runs that share a picture.
    struct LookRun
    {
        uint32_t first = 0;
        uint32_t count = 0;
        wgpu::BindGroup group;
        bool cut = false;
    };
    wgpu::RenderPipeline look, cutDepth;
    /// Whether some of the model's pictures are cut out.
    bool cut = false;
    wgpu::Buffer lookCorners;
    std::vector<LookRun> runs;
    uint64_t lookSeen = 0;
    wgpu::BindGroupLayout paintLayout, listLayout;
    wgpu::BindGroup depthGroup, guideGroup, wireGroup, settleGroup, wideGroup, thinGroup;

    int width = 0;
    int height = 0;
    bool fine = false;
    wgpu::Texture modelDepth, picture, samples, samplesDepth;

    wgpu::Buffer buffer(uint64_t size, wgpu::BufferUsage usage, const void* data = nullptr)
    {
        wgpu::BufferDescriptor descriptor{};
        descriptor.size = std::max<uint64_t>((size + 3) / 4 * 4, 16);
        descriptor.usage = usage | wgpu::BufferUsage::CopyDst;
        wgpu::Buffer made = device.CreateBuffer(&descriptor);
        if (data && size)
            queue.WriteBuffer(made, 0, data, size);
        return made;
    }
    wgpu::Texture texture(uint32_t w, uint32_t h, wgpu::TextureFormat format, wgpu::TextureUsage usage, uint32_t sampleCount)
    {
        wgpu::TextureDescriptor descriptor{};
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
            wgpu::BindGroupEntry entry{};
            entry.binding = binding;
            entry.buffer = bound;
            entries.push_back(entry);
        }
        if (depths)
        {
            wgpu::BindGroupEntry entry{};
            entry.binding = 7;
            entry.textureView = depths;
            entries.push_back(entry);
        }
        wgpu::BindGroupDescriptor descriptor{};
        descriptor.layout = layout;
        descriptor.entryCount = entries.size();
        descriptor.entries = entries.data();
        return device.CreateBindGroup(&descriptor);
    }
#ifndef __EMSCRIPTEN__
    bool wait(const wgpu::Future& future) { return instance.WaitAny(future, UINT64_MAX) == wgpu::WaitStatus::Success; }
#endif

    /// Set when the device is not its own: what went wrong with it here.
    std::shared_ptr<std::string> sharedFailure;
    /// What to draw into instead of the picture that is read back.
    wgpu::Texture onto;

    bool open(std::string& error);
    void share(const On& on);
    void load();
    bool change(const std::vector<SurfaceStroke>& painted, size_t first, std::string& error);
    void writeDabs(const std::vector<SurfaceStroke>& painted, size_t first, size_t last);
    void posed(const std::vector<SurfaceStroke>& painted);
    std::vector<Shown> inView(const Camera& camera, double thicker);
    void box();
    void plan(const std::vector<Shown>& shown, const std::vector<uint32_t>& places);
    void makeRoom(const std::vector<Shown>& shown);
    void makePipelines();
    void makeLook();
    void writeLook();
    wgpu::Texture pictureOf(const Image* image);
    void size(int w, int h, bool twice);
};

void GpuPainter::State::share(const On& on)
{
    instance = wgpu::Instance(static_cast<WGPUInstance>(on.instance));
    device = wgpu::Device(static_cast<WGPUDevice>(on.device));
    queue = device.GetQueue();
    name = on.name;
    sharedFailure = std::make_shared<std::string>();
    failure = sharedFailure.get();
}

bool GpuPainter::State::open(std::string& error)
{
#ifdef __EMSCRIPTEN__
    Browser& shared = Browser::get();
    shared.ask();
    if (!shared.device || !shared.failure.empty())
    {
        error = shared.settled ? shared.failure : "The browser is still starting WebGPU.";
        return false;
    }
    instance = shared.instance;
    adapter = shared.adapter;
    device = shared.device;
    failure = &shared.failure;
    name = "WebGPU";
#else
    const wgpu::InstanceFeatureName features[] = {wgpu::InstanceFeatureName::TimedWaitAny};
    wgpu::InstanceDescriptor instanceDescriptor{};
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

    const wgpu::Limits wanted = roomyLimits(adapter);
    wgpu::DeviceDescriptor descriptor{};
    descriptor.requiredLimits = &wanted;
    listen(descriptor, failure);
    wait(adapter.RequestDevice(&descriptor, wgpu::CallbackMode::WaitAnyOnly,
        [&](wgpu::RequestDeviceStatus status, wgpu::Device made, wgpu::StringView message) {
            if (status == wgpu::RequestDeviceStatus::Success)
                device = std::move(made);
            else
                error = "The graphics card can't be used: " + std::string(std::string_view(message));
        }));
    if (!device)
        return false;
#endif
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
    cut = std::any_of(model->materials.begin(), model->materials.end(), [](const Material& material) { return material.cutoff > 0.0f; });
    countOf.assign(model->parts.size(), 0);
    restOf.assign(model->parts.size(), 0);

    using Usage = wgpu::BufferUsage;
    frame = buffer(sizeof(Frame), Usage::Uniform);
    draws = buffer(sizeof(Draws), Usage::Storage | Usage::Indirect | Usage::CopySrc);
    wide = buffer(kWidePieces * 8, Usage::Storage);
    thin = buffer(kThinPieces * 8, Usage::Storage);
    places = buffer(model->parts.size() * 4, Usage::Storage);
    wgpu::Limits limits;
    device.GetLimits(&limits);
    cornersRead = points.size() * 4 <= limits.maxStorageBufferBindingSize;
    corners = buffer(points.size() * 4, cornersRead ? Usage::Vertex | Usage::Storage : Usage::Vertex, points.data());
    noCorners = buffer(16, Usage::Storage);
    const Draws none{kWideSides, 0, 0, 0, kThinSides, 0, 0, 0, 0};
    drawsNone = buffer(sizeof(Draws), Usage::CopySrc, &none);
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
    // A brush leaves one small batch after another, and each is one more run
    // on every copy: those of about one size are made into one, but for what
    // is being painted now, which comes again with every move.
    std::vector<size_t> starts;
    if (model->hasCopies() && first == strokeCount && batch > 3)
    {
        size_t from = batch - 1;
        while (from > 0 && batches[from].first - batches[from - 1].first <= 2 * (first - batches[from].first))
            --from;
        if (from + 1 < batch)
        {
            batch = from;
            kept = batches[batch].held;
            starts.push_back(batches[batch].first);
        }
    }
    if (starts.empty() || first < painted.size())
        starts.push_back(first);
    first = starts.front();
    const uint32_t firstDab = kept < held.size() ? held[kept].first : dabCount;
    // One batch may be cut short: its one run is then made again.
    const bool shortened = kept < held.size() && !(batch < batches.size() && batches[batch].held == kept);
    const size_t keptRuns = shortened ? batches[batch - 1].runs : batch < batches.size() ? batches[batch].runs : drawn.size();

    // The strokes in their own places, and after them the same strokes once
    // for all the copies of what they are on: as they are at rest, or on
    // their triangles for copies that bend.
    std::vector<GpuStroke> fresh;
    std::vector<uint32_t> freshOf;
    std::vector<Batch> freshBatches;
    std::vector<Run> freshRuns;
    fresh.reserve(painted.size() - first);
    uint64_t total = firstDab;
    const auto put = [&](size_t i, uint32_t part, size_t dabsOn, uint32_t traits) {
        const SurfaceStroke& from = painted[i];
        const uint32_t few = static_cast<uint32_t>(std::clamp<int>(from.bristles, 0, kMostBristles));
        fresh.push_back({{from.color.r, from.color.g, from.color.b}, from.opacity, static_cast<uint32_t>(total), static_cast<uint32_t>(dabsOn),
            part, from.seed, from.grain, from.haze, from.facing,
            few | (from.standing ? 256u : 0u) | (from.hidden ? kHidden : 0u) | (from.light == SurfaceStroke::Light::Shadow ? kInShadow : 0u)
                | (from.light == SurfaceStroke::Light::Lit ? kLit : 0u) | traits,
            0, static_cast<uint32_t>(i), from.drawing, 0});
        freshOf.push_back(static_cast<uint32_t>(i));
        total += dabsOn;
    };
    const size_t shareable = model->hasCopies() ? model->items.size() : 0;
    if (!cornersRead && std::any_of(model->items.begin(), model->items.end(), [](const Item& item) { return item.like >= 0 && item.rig; }))
    {
        error = "The models are too large for the graphics card.";
        return false;
    }
    for (size_t k = 0; k < starts.size(); ++k)
    {
        const size_t begin = starts[k];
        const size_t end = k + 1 < starts.size() ? starts[k + 1] : painted.size();
        if (begin == end)
            continue;
        Batch one{begin, kept + fresh.size(), false, keptRuns + freshRuns.size()};
        size_t from = fresh.size();
        const auto closeRun = [&](int32_t copiesOf) {
            if (from == fresh.size())
                return;
            Run run{static_cast<uint32_t>(kept + from), static_cast<uint32_t>(fresh.size() - from), fresh[from].first,
                static_cast<uint32_t>(total - fresh[from].first), copiesOf, {}, 0.0};
            freshRuns.push_back(run);
            from = fresh.size();
        };
        std::vector<std::vector<uint32_t>> on(shareable);
        for (size_t i = begin; i < end; ++i)
        {
            put(i, painted[i].part, painted[i].dabs.size(), 0);
            if (!on.empty() && !model->copies(painted[i].part).empty())
                on[model->itemOf(painted[i].part)].push_back(static_cast<uint32_t>(i));
        }
        closeRun(-1);
        std::vector<SurfaceDab> copied;
        for (size_t item = 0; item < on.size(); ++item)
        {
            if (on[item].empty())
                continue;
            one.copies = true;
            Bounds bounds;
            double reach = 0.0;
            for (const uint32_t i : on[item])
            {
                dabsOnCopy(*model, painted[i], painted[i].part, copied);
                put(i, painted[i].part, copied.size(), kCopied);
                for (const SurfaceDab& dab : copied)
                {
                    const Triangle& t = model->triangles[dab.triangle];
                    const Vec3& a = model->atRest()[t.a];
                    bounds.add(a + (model->atRest()[t.b] - a) * dab.u + (model->atRest()[t.c] - a) * dab.v);
                    reach = std::max(reach, 1.5 * std::max(dab.width, dab.height) + std::fabs(dab.lift));
                }
            }
            closeRun(static_cast<int32_t>(item));
            freshRuns.back().bounds = bounds;
            freshRuns.back().reach = reach;
        }
        freshBatches.push_back(one);
    }
    const size_t count = kept + fresh.size();

    // Room, with some to spare so that not every stroke makes it grow.
    wgpu::Limits limits;
    device.GetLimits(&limits);
    const uint64_t largest = std::min<uint64_t>(limits.maxStorageBufferBindingSize, limits.maxBufferSize);
    const uint64_t groups = limits.maxComputeWorkgroupsPerDimension;
    const uint64_t mostDabs = std::min(largest / sizeof(GpuDab), groups * 256);
    const uint64_t mostStrokes = std::min({largest / sizeof(GpuStroke), groups * 64, kMostStrokes});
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
        rooms.clear();
    }

    drawn.resize(keptRuns);
    if (shortened)
    {
        const Batch& last = batches[batch - 1];
        drawn.push_back({static_cast<uint32_t>(last.held), static_cast<uint32_t>(kept - last.held), held[last.held].first,
                firstDab - held[last.held].first, -1, {}, 0.0});
    }
    for (size_t i = kept; i < held.size(); ++i)
        --(held[i].traits & kCopied ? restOf : countOf)[held[i].part];
    held.resize(kept);
    strokeOf.resize(kept);
    batches.resize(batch);
    while (!through.empty() && through.back() >= kept)
        through.pop_back();
    rounds.clear();
    for (Batch& one : freshBatches)
    {
        one.runs += drawn.size() - keptRuns;
        batches.push_back(one);
    }
    drawn.insert(drawn.end(), freshRuns.begin(), freshRuns.end());
    for (GpuStroke& one : fresh)
    {
        one.rank = (one.traits & kCopied ? restOf : countOf)[one.part]++;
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
            const bool atRest = held[i].traits & kCopied;
            const bool bends = atRest && model->items[model->itemOf(held[i].part)].rig;
            const std::vector<Vec3>& points = atRest ? model->atRest() : model->positions;
            if (atRest)
                dabsOnCopy(*model, stroke, held[i].part, copied);
            const std::vector<SurfaceDab>& own = atRest ? copied : stroke.dabs.all();
            for (size_t k = 0; k < own.size(); ++k)
            {
                const SurfaceDab& dab = own[k];
                const Triangle& t = model->triangles[dab.triangle];
                const Vec3& a = points[t.a];
                const Vec3 ab = points[t.b] - a;
                if (bends)
                {
                    const double rest = length(cross(ab, points[t.c] - a));
                    changed[held[i].first - firstDab + k] = {{dab.u, dab.v, rest > 0.0 ? static_cast<float>(1.0 / std::sqrt(rest)) : 0.0f},
                        static_cast<uint32_t>(i), dab.triangle, bitsOf(dab.angle), halfFloat(dab.width) | halfFloat(dab.height) << 16,
                        bitsOf(dab.lift)};
                    continue;
                }
                const Vec3 at = a + ab * dab.u + (points[t.c] - a) * dab.v;
                const Vec3 normal = normalized(cross(ab, points[t.c] - a));
                const Vec3 along = normalized(ab);
                if (atRest)
                {
                    const double turn = std::remainder(static_cast<double>(dab.angle), 2.0 * kPi) / kPi;
                    changed[held[i].first - firstDab + k] = {
                        {static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z)}, static_cast<uint32_t>(i),
                        packedDirection(normal), packedDirection(along), halfFloat(dab.width) | halfFloat(dab.height) << 16,
                        signedHalf(dab.lift)
                            | static_cast<uint32_t>(static_cast<uint16_t>(static_cast<int16_t>(std::lround(turn * 32767.0)))) << 16};
                    continue;
                }
                const float stretch = static_cast<float>(model->stretch(dab.triangle));
                const Vec3 turned = along * std::cos(dab.angle) + cross(normal, along) * std::sin(dab.angle);
                changed[held[i].first - firstDab + k] = {
                    {static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z)}, static_cast<uint32_t>(i),
                    packedDirection(normal), packedDirection(turned),
                    halfFloat(dab.width * stretch) | halfFloat(dab.height * stretch) << 16, bitsOf(dab.lift * stretch)};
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
        if (!moved[held[i].part] || held[i].traits & kCopied)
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

/// Finds out where the copies that bend are now.
void GpuPainter::State::box()
{
    boxes.resize(model->items.size());
    std::vector<size_t> moved;
    for (size_t i = 0; i < boxes.size(); ++i)
    {
        const Item& item = model->items[i];
        if (item.like < 0 || !item.rig)
            continue;
        uint64_t at = 0;
        for (uint32_t p = item.firstPart; p < item.firstPart + item.partCount; ++p)
            at = std::max(at, model->moved(p));
        if (boxes[i].moved == at)
            continue;
        boxes[i].moved = at;
        moved.push_back(i);
    }
    fla::parallelFor(moved.size(), 4, [&](size_t begin, size_t end) {
        for (size_t k = begin; k < end; ++k)
        {
            const Item& item = model->items[moved[k]];
            Box& box = boxes[moved[k]];
            box.bounds = model->bounds(item);
            box.grown = 0.0;
            for (uint32_t p = item.firstPart; p < item.firstPart + item.partCount; ++p)
                for (uint32_t t = 0; t < model->parts[p].triangleCount; ++t)
                    box.grown = std::max(box.grown, model->stretch(model->parts[p].firstTriangle + t));
        }
    });
}

/// The runs to draw for \a camera: all that lies as it is, and those on the
/// copies some of which may be in the picture.
std::vector<GpuPainter::State::Shown> GpuPainter::State::inView(const Camera& camera, double thicker)
{
    box();
    std::vector<Shown> shown;
    std::vector<std::vector<size_t>> copied(model->items.size());
    for (size_t i = 0; i < drawn.size(); ++i)
    {
        if (drawn[i].copiesOf >= 0)
            copied[static_cast<size_t>(drawn[i].copiesOf)].push_back(i);
        else
            shown.push_back({i, 0, {}});
    }
    const CameraAxes axes = cameraAxes(camera);
    const double focal = focalOf(camera);
    // How far the picture goes to each side of where the camera points.
    const double before[2] = {middleX(camera), middleY(camera)};
    const double after[2] = {camera.width - before[0], camera.height - before[1]};
    const auto away = [&](const Bounds& bounds, const Matrix& whole, double least) {
        const double reach = least * thicker;
        // Whether all its corners are past one side of what is seen.
        int past[5] = {};
        for (int corner = 0; corner < 8; ++corner)
        {
            const Vec3 at = whole.map({corner & 1 ? bounds.high.x : bounds.low.x, corner & 2 ? bounds.high.y : bounds.low.y,
                                corner & 4 ? bounds.high.z : bounds.low.z}) - camera.eye;
            const double depth = dot(at, axes.forward);
            const double across[2] = {dot(at, axes.right), dot(at, axes.down)};
            past[0] += depth + reach < camera.nearest;
            for (int k = 0; k < 2; ++k)
            {
                past[1 + k * 2] += across[k] * focal - after[k] * depth > reach * std::hypot(focal, after[k]);
                past[2 + k * 2] += -across[k] * focal - before[k] * depth > reach * std::hypot(focal, before[k]);
            }
        }
        return std::any_of(std::begin(past), std::end(past), [](int count) { return count == 8; });
    };
    for (size_t i = 0; model->hasCopies() && i < model->items.size(); ++i)
    {
        const Item& item = model->items[i];
        Matrix whole;
        if (item.like < 0 || copied[static_cast<size_t>(item.like)].empty())
            continue;
        const Item& like = model->items[static_cast<size_t>(item.like)];
        const uint32_t on = item.firstPart - like.firstPart;
        if (item.rig)
        {
            // One that is hidden is drawn together to a point.
            const int64_t trianglesOn = static_cast<int64_t>(model->parts[item.firstPart].firstTriangle) - model->parts[like.firstPart].firstTriangle;
            for (const size_t run : copied[static_cast<size_t>(item.like)])
                if (boxes[i].grown > 0.0 && !away(boxes[i].bounds, whole, drawn[run].reach * boxes[i].grown))
                    shown.push_back({run, on, whole, trianglesOn});
            continue;
        }
        if (!model->standing(i, whole))
            continue;
        double grown = 0.0;
        for (int c = 0; c < 3; ++c)
            grown = std::max(grown, length({whole.m[c * 4], whole.m[c * 4 + 1], whole.m[c * 4 + 2]}));
        for (const size_t run : copied[static_cast<size_t>(item.like)])
            if (!away(drawn[run].bounds, whole, drawn[run].reach * grown))
                shown.push_back({run, on, whole});
    }
    return shown;
}

/// Shares out what is shown over as many rounds as it takes. What covers is
/// the same in any order. Strokes that let what is under them through have to
/// be drawn from the bottom up, after all the others.
void GpuPainter::State::plan(const std::vector<Shown>& shown, const std::vector<uint32_t>& at)
{
    if (!rounds.empty() && at == orderedFor && shown == roundsFor)
        return;
    orderedFor = at;
    roundsFor = shown;
    roundsNew = true;
    rounds.clear();
    rounds.emplace_back();
    uint64_t dabsIn = 0;
    // From the last on, so that what lies as it is comes at the end.
    for (size_t i = shown.size(); i-- > 0;)
    {
        const uint64_t more = drawn[shown[i].run].dabCount;
        if (dabsIn > 0 && dabsIn + more > atOnce)
        {
            rounds.emplace_back();
            dabsIn = 0;
        }
        rounds.back().shown.push_back(i);
        dabsIn += more;
    }
    for (Round& round : rounds)
        round.opaque = true;

    struct Over
    {
        uint32_t place = 0;
        uint32_t held = 0;
        size_t shown = 0;
    };
    std::vector<Over> sorted;
    for (size_t i = 0; !through.empty() && i < shown.size(); ++i)
    {
        const Run& run = drawn[shown[i].run];
        for (auto one = std::lower_bound(through.begin(), through.end(), run.first); one != through.end() && *one < run.first + run.count; ++one)
            sorted.push_back({at[held[*one].part + shown[i].partOn] + held[*one].rank, *one, i});
    }
    std::sort(sorted.begin(), sorted.end(), [](const Over& a, const Over& b) { return a.place < b.place; });
    // In the last round when that is the only one, or else in more after it.
    std::vector<int64_t> placeIn(shown.size(), -1);
    std::vector<uint32_t> seenFirst(shown.size(), 0);
    const auto enter = [&](size_t i) {
        placeIn[i] = static_cast<int64_t>(rounds.back().shown.size());
        seenFirst[i] = static_cast<uint32_t>(dabsIn);
        rounds.back().shown.push_back(i);
        dabsIn += drawn[shown[i].run].dabCount;
    };
    if (rounds.size() == 1)
    {
        const std::vector<size_t> all = std::move(rounds.back().shown);
        rounds.back().shown.clear();
        dabsIn = 0;
        for (const size_t i : all)
            enter(i);
    }
    bool begun = rounds.size() == 1;
    for (const Over& over : sorted)
    {
        if (placeIn[over.shown] < 0)
        {
            if (!begun || (dabsIn > 0 && dabsIn + drawn[shown[over.shown].run].dabCount > atOnce))
            {
                rounds.emplace_back();
                std::fill(placeIn.begin(), placeIn.end(), -1);
                dabsIn = 0;
                begun = true;
            }
            enter(over.shown);
        }
        const GpuStroke& stroke = held[over.held];
        const uint32_t from = stroke.first - drawn[shown[over.shown].run].dabFirst + seenFirst[over.shown];
        for (uint32_t bristle = 0; bristle <= (stroke.traits & 255u); ++bristle)
        {
            for (uint32_t k = 0; k < stroke.count; ++k)
            {
                rounds.back().pieces.push_back(from + k);
                rounds.back().pieces.push_back(static_cast<uint32_t>(placeIn[over.shown]) << 4 | bristle);
            }
        }
    }
}

/// Sends what the rounds draw, with room for each.
void GpuPainter::State::makeRoom(const std::vector<Shown>& shown)
{
    using Usage = wgpu::BufferUsage;
    uint64_t most = 0;
    for (const Round& round : rounds)
    {
        uint64_t all = 0;
        for (const size_t i : round.shown)
            all += drawn[shown[i].run].dabCount;
        most = std::max(most, all);
    }
    if (!seen || most > seenRoom)
    {
        // No more than one round has, but for one large run.
        seenRoom = std::max<uint64_t>(most > atOnce ? most + most / 16 : std::min(atOnce, most + most / 2), 4096);
        wgpu::Limits limits;
        device.GetLimits(&limits);
        seenRoom = std::max(most, std::min(seenRoom, std::min<uint64_t>(limits.maxStorageBufferBindingSize, limits.maxBufferSize) / sizeof(GpuDab)));
        seen = buffer(seenRoom * sizeof(GpuDab), Usage::Storage);
        rooms.clear();
    }
    if (rooms.size() < rounds.size())
    {
        rooms.resize(rounds.size());
        roundsNew = true;
    }
#ifndef __EMSCRIPTEN__
    if (!drawsBack || drawsBack.GetSize() < rounds.size() * sizeof(Draws))
        drawsBack = buffer(rounds.size() * sizeof(Draws), Usage::MapRead);
#endif
    for (size_t r = 0; r < rounds.size(); ++r)
    {
        const Round& round = rounds[r];
        Room& room = rooms[r];
        std::vector<uint32_t> table(4 + std::max<size_t>(round.shown.size(), 1) * sizeof(GpuInstance) / 4);
        uint32_t& dabsIn = table[1];
        uint32_t& strokesIn = table[2];
        table[0] = static_cast<uint32_t>(round.shown.size());
        for (size_t k = 0; k < round.shown.size(); ++k)
        {
            const Shown& one = shown[round.shown[k]];
            const Run& run = drawn[one.run];
            GpuInstance to{};
            for (int row = 0; row < 3; ++row)
                for (int column = 0; column < 4; ++column)
                    to.rows[row][column] = static_cast<float>(one.whole.m[column * 4 + row]);
            to.dabFirst = run.dabFirst;
            to.dabCount = run.dabCount;
            to.seenFirst = dabsIn;
            to.strokeFirst = run.first;
            to.strokeCount = run.count;
            to.strokeBase = strokesIn;
            to.partOn = one.partOn;
            to.copied = run.copiesOf < 0 ? 0 : one.trianglesOn < 0 ? 1 : static_cast<uint32_t>(one.trianglesOn) + 2;
            std::memcpy(table.data() + 4 + k * sizeof(GpuInstance) / 4, &to, sizeof(to));
            dabsIn += run.dabCount;
            strokesIn += run.count;
        }
        // Which of them the first dab, and then the first stroke, of every
        // workgroup is in.
        std::vector<uint32_t> starts;
        const auto begin = [&](uint32_t count, uint32_t each, size_t field) {
            uint32_t on = 0;
            for (uint32_t i = 0; i < count; i += each)
            {
                while (on + 1 < table[0] && table[4 + (on + 1) * sizeof(GpuInstance) / 4 + field] <= i)
                    ++on;
                starts.push_back(on);
            }
        };
        begin(dabsIn, 256, offsetof(GpuInstance, seenFirst) / 4);
        table[3] = static_cast<uint32_t>(starts.size());
        begin(strokesIn, 64, offsetof(GpuInstance, strokeBase) / 4);
        const uint64_t bytes = table.size() * 4;
        const uint64_t startBytes = starts.size() * 4;
        if (!room.starts || room.starts.GetSize() < startBytes)
        {
            room.starts = buffer(startBytes + startBytes / 2, Usage::Storage);
            room.table = nullptr;
        }
        if (!room.table || room.table.GetSize() < bytes)
        {
            room.table = buffer(bytes + bytes / 2, Usage::Storage);
            room.gather = group(gather.GetBindGroupLayout(0),
                {{0, frame}, {2, strokes}, {3, seen}, {4, draws}, {5, wide}, {6, thin}, {10, room.table}, {12, room.starts}});
            room.paint = group(paintLayout, {{0, frame}, {1, dabs}, {2, strokes}, {3, seen}, {4, places}, {10, room.table}});
            room.project = nullptr;
        }
        queue.WriteBuffer(room.table, 0, table.data(), bytes);
        if (startBytes > 0)
            queue.WriteBuffer(room.starts, 0, starts.data(), startBytes);
        if (!room.project)
            room.project = group(project.GetBindGroupLayout(0), {{0, frame}, {1, dabs}, {2, strokes}, {3, seen}, {10, room.table}, {11, cornersRead ? corners : noCorners}, {12, room.starts}, {13, places}},
                modelDepth.CreateView());
        if (!roundsNew || round.pieces.empty())
            continue;
        const uint64_t needed = round.pieces.size() * 4;
        if (!room.ordered || room.ordered.GetSize() < needed)
        {
            room.ordered = buffer(needed + needed / 2, Usage::Storage);
            room.orderedGroup = group(listLayout, {{0, room.ordered}});
        }
        queue.WriteBuffer(room.ordered, 0, round.pieces.data(), needed);
    }
    roundsNew = false;
}

void GpuPainter::State::makePipelines()
{
    const auto module = [&](const std::string& code) {
        wgpu::ShaderSourceWGSL source;
        source.code = std::string_view(code);
        wgpu::ShaderModuleDescriptor descriptor{};
        descriptor.nextInChain = &source;
        return device.CreateShaderModule(&descriptor);
    };
    const std::string painterCode = std::string(kSharedShader) + kPainterShader;
    const std::string pieceCode = std::string(kSharedShader) + kPieceShader;
    const wgpu::ShaderModule painter = module(painterCode);
    const wgpu::ShaderModule piece = module(pieceCode);

    const auto compute = [&](const char* entry) {
        wgpu::ComputePipelineDescriptor descriptor{};
        descriptor.compute.module = painter;
        descriptor.compute.entryPoint = entry;
        return device.CreateComputePipeline(&descriptor);
    };
    project = compute("project");
    gather = compute("gather");
    settle = compute("settle");

    wgpu::DepthStencilState nearer{};
    nearer.format = kDepthFormat;
    nearer.depthWriteEnabled = true;
    nearer.depthCompare = wgpu::CompareFunction::Greater;
    {
        wgpu::VertexAttribute attribute{};
        attribute.format = wgpu::VertexFormat::Float32x3;
        wgpu::VertexBufferLayout layout{};
        layout.arrayStride = 12;
        layout.attributeCount = 1;
        layout.attributes = &attribute;
        wgpu::RenderPipelineDescriptor descriptor{};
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
        wgpu::ColorTargetState target{};
        target.format = kColorFormat;
        wgpu::FragmentState fragment{};
        fragment.module = painter;
        fragment.entryPoint = "guideFragment";
        fragment.targetCount = 1;
        fragment.targets = &target;
        wgpu::DepthStencilState under{};
        under.format = kDepthFormat;
        under.depthWriteEnabled = false;
        under.depthCompare = wgpu::CompareFunction::Always;
        wgpu::RenderPipelineDescriptor descriptor{};
        descriptor.vertex.module = painter;
        descriptor.vertex.entryPoint = "guideVertex";
        descriptor.depthStencil = &under;
        descriptor.multisample.count = 4;
        descriptor.fragment = &fragment;
        guide = device.CreateRenderPipeline(&descriptor);

        wgpu::BlendState over{};
        over.color.srcFactor = over.alpha.srcFactor = wgpu::BlendFactor::One;
        over.color.dstFactor = over.alpha.dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha;
        target.blend = &over;
        fragment.entryPoint = "wireFragment";
        wgpu::VertexAttribute attribute{};
        attribute.format = wgpu::VertexFormat::Float32x3;
        wgpu::VertexBufferLayout layout{};
        layout.arrayStride = 12;
        layout.attributeCount = 1;
        layout.attributes = &attribute;
        descriptor.vertex.entryPoint = "wireVertex";
        descriptor.vertex.bufferCount = 1;
        descriptor.vertex.buffers = &layout;
        descriptor.primitive.cullMode = wgpu::CullMode::Back;
        wire = device.CreateRenderPipeline(&descriptor);
    }

    // One layout for all three ways of drawing pieces.
    std::vector<wgpu::BindGroupLayoutEntry> entries(6);
    for (uint32_t i = 0; i < entries.size(); ++i)
    {
        entries[i].binding = i < 5 ? i : 10;
        entries[i].visibility = wgpu::ShaderStage::Vertex;
        entries[i].buffer.type = i == 0 ? wgpu::BufferBindingType::Uniform : wgpu::BufferBindingType::ReadOnlyStorage;
    }
    wgpu::BindGroupLayoutDescriptor sharedDescriptor{};
    sharedDescriptor.entryCount = entries.size();
    sharedDescriptor.entries = entries.data();
    wgpu::BindGroupLayoutEntry list{};
    list.binding = 0;
    list.visibility = wgpu::ShaderStage::Vertex;
    list.buffer.type = wgpu::BufferBindingType::ReadOnlyStorage;
    wgpu::BindGroupLayoutDescriptor listDescriptor{};
    listDescriptor.entryCount = 1;
    listDescriptor.entries = &list;
    const wgpu::BindGroupLayout layouts[] = {
        device.CreateBindGroupLayout(&sharedDescriptor), device.CreateBindGroupLayout(&listDescriptor)};
    wgpu::PipelineLayoutDescriptor layoutDescriptor{};
    layoutDescriptor.bindGroupLayoutCount = 2;
    layoutDescriptor.bindGroupLayouts = layouts;
    paintLayout = layouts[0];
    listLayout = layouts[1];
    const wgpu::PipelineLayout layout = device.CreatePipelineLayout(&layoutDescriptor);
    const auto pieces = [&](uint32_t sides, bool through) {
        wgpu::ConstantEntry constant{};
        constant.key = "kSides";
        constant.value = sides;
        wgpu::BlendState blend{};
        blend.color = {wgpu::BlendOperation::Add, wgpu::BlendFactor::SrcAlpha, wgpu::BlendFactor::OneMinusSrcAlpha};
        blend.alpha = {wgpu::BlendOperation::Add, wgpu::BlendFactor::One, wgpu::BlendFactor::OneMinusSrcAlpha};
        wgpu::ColorTargetState target{};
        target.format = kColorFormat;
        target.blend = through ? &blend : nullptr;
        wgpu::FragmentState fragment{};
        fragment.module = piece;
        fragment.entryPoint = "pieceFragment";
        fragment.targetCount = 1;
        fragment.targets = &target;
        wgpu::RenderPipelineDescriptor descriptor{};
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
    wgpu::TextureDescriptor descriptor{};
    descriptor.size = {static_cast<uint32_t>(levels[0]->width), static_cast<uint32_t>(levels[0]->height), 1};
    descriptor.format = kColorFormat;
    descriptor.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
    descriptor.mipLevelCount = static_cast<uint32_t>(levels.size());
    const wgpu::Texture made = device.CreateTexture(&descriptor);
    for (uint32_t i = 0; i < levels.size(); ++i)
    {
        wgpu::TexelCopyTextureInfo to{};
        to.texture = made;
        to.mipLevel = i;
        wgpu::TexelCopyBufferLayout rows{};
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
    wgpu::ShaderModuleDescriptor moduleDescriptor{};
    moduleDescriptor.nextInChain = &source;
    const wgpu::ShaderModule module = device.CreateShaderModule(&moduleDescriptor);

    wgpu::VertexAttribute place{};
    place.format = wgpu::VertexFormat::Float32x3;
    wgpu::VertexAttribute rest[3]{};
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
    wgpu::ColorTargetState target{};
    target.format = kColorFormat;
    wgpu::FragmentState fragment{};
    fragment.module = module;
    fragment.entryPoint = "lookFragment";
    fragment.targetCount = 1;
    fragment.targets = &target;
    wgpu::DepthStencilState nearer{};
    nearer.format = kDepthFormat;
    nearer.depthWriteEnabled = true;
    nearer.depthCompare = wgpu::CompareFunction::Greater;
    wgpu::RenderPipelineDescriptor descriptor{};
    descriptor.vertex.module = module;
    descriptor.vertex.entryPoint = "lookVertex";
    descriptor.vertex.bufferCount = 2;
    descriptor.vertex.buffers = layouts;
    descriptor.depthStencil = &nearer;
    descriptor.primitive.cullMode = wgpu::CullMode::Back;
    descriptor.multisample.count = 4;
    descriptor.fragment = &fragment;
    // One layout, so that what is bound does for both.
    wgpu::BindGroupLayoutEntry shared[3];
    shared[0].binding = 0;
    shared[0].visibility = wgpu::ShaderStage::Vertex | wgpu::ShaderStage::Fragment;
    shared[0].buffer.type = wgpu::BufferBindingType::Uniform;
    shared[1].binding = 8;
    shared[1].visibility = wgpu::ShaderStage::Fragment;
    shared[1].texture.sampleType = wgpu::TextureSampleType::Float;
    shared[2].binding = 9;
    shared[2].visibility = wgpu::ShaderStage::Fragment;
    shared[2].sampler.type = wgpu::SamplerBindingType::Filtering;
    wgpu::BindGroupLayoutDescriptor sharedDescriptor{};
    sharedDescriptor.entryCount = 3;
    sharedDescriptor.entries = shared;
    const wgpu::BindGroupLayout sharedLayout = device.CreateBindGroupLayout(&sharedDescriptor);
    wgpu::PipelineLayoutDescriptor layoutDescriptor{};
    layoutDescriptor.bindGroupLayoutCount = 1;
    layoutDescriptor.bindGroupLayouts = &sharedLayout;
    descriptor.layout = device.CreatePipelineLayout(&layoutDescriptor);
    look = device.CreateRenderPipeline(&descriptor);
    fragment.entryPoint = "cutFragment";
    fragment.targetCount = 0;
    fragment.targets = nullptr;
    descriptor.multisample.count = 1;
    cutDepth = device.CreateRenderPipeline(&descriptor);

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
        wgpu::SamplerDescriptor sampler{};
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
        wgpu::BindGroupDescriptor group{};
        group.layout = sharedLayout;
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
                && (material.across != last->across || material.down != last->down)) || (material.cutoff > 0.0f) != (last->cutoff > 0.0f))))
        {
            if (!groups[which])
                groups[which] = bound(material);
            runs.push_back({i * 3, 0, groups[which], material.cutoff > 0.0f && material.image >= 0});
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
                    corner.color = static_cast<uint32_t>(model->materials[one.material].cutoff * 255.0f + 0.5f) << 24;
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
    samples = texture(wide_, high, kColorFormat, Usage::RenderAttachment, 4);
    samplesDepth = texture(wide_, high, kDepthFormat, Usage::RenderAttachment, 4);
#ifdef __EMSCRIPTEN__
    if (!browser.size(instance, device, wide_, high) && failure->empty())
        *failure = "The page can't be drawn into.";
#else
    picture = texture(wide_, high, kColorFormat, Usage::RenderAttachment | Usage::CopySrc, 1);
    wgpu::BufferDescriptor back{};
    back.size = static_cast<uint64_t>((wide_ * 4 + 255) / 256 * 256) * high;
    back.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead;
    pictureBack = device.CreateBuffer(&back);
#endif
    guideGroup = group(guide.GetBindGroupLayout(0), {{0, frame}}, modelDepth.CreateView());
    wireGroup = group(wire.GetBindGroupLayout(0), {{0, frame}}, modelDepth.CreateView());
    for (Room& room : rooms)
        room.project = nullptr;
}

GpuPainter::GpuPainter()
    : _state(std::make_unique<State>())
{}

GpuPainter::~GpuPainter() = default;

std::string GpuPainter::device() const
{
    return _state->name;
}

void GpuPainter::drawAtOnce(size_t dabs)
{
    _state->atOnce = std::max<size_t>(dabs, 1);
    _state->rounds.clear();
}

size_t GpuPainter::megabytes() const
{
    size_t bytes = 0;
    for (const wgpu::Buffer& held : {_state->dabs, _state->seen, _state->strokes, _state->wide, _state->thin, _state->corners})
        bytes += held ? held.GetSize() : 0;
    for (const State::Room& room : _state->rooms)
        for (const wgpu::Buffer& held : {room.table, room.starts, room.ordered})
            bytes += held ? held.GetSize() : 0;
    return bytes >> 20;
}

std::unique_ptr<GpuPainter> GpuPainter::make(const Model& model, const std::vector<SurfaceStroke>& strokes, std::string& error,
    const On* on)
{
    if (const char* off = std::getenv("PHOENIX_GPU_DISABLE"); off && std::atoi(off))
    {
        error = "WebGPU is turned off (PHOENIX_GPU_DISABLE).";
        return nullptr;
    }
    std::unique_ptr<GpuPainter> painter(new GpuPainter());
    State& state = *painter->_state;
    state.model = &model;
    if (on)
        state.share(*on);
    else if (!state.open(error))
        return nullptr;
    {
        const OwnErrors own(state.instance, state.device, state.sharedFailure);
        state.load();
        if (!state.change(strokes, 0, error))
            return nullptr;
    }
#ifndef __EMSCRIPTEN__
    // Errors in the shaders and buffers come once the work so far is done.
    state.wait(state.queue.OnSubmittedWorkDone(
        wgpu::CallbackMode::WaitAnyOnly, [](wgpu::QueueWorkDoneStatus, wgpu::StringView) {}));
#endif
    if (!state.failure->empty())
    {
        error = *state.failure;
        return nullptr;
    }
    return painter;
}

bool GpuPainter::change(const std::vector<SurfaceStroke>& strokes, size_t first, std::string& error)
{
    const OwnErrors own(_state->instance, _state->device, _state->sharedFailure);
    return _state->change(strokes, first, error);
}

void GpuPainter::posed(const std::vector<SurfaceStroke>& strokes)
{
    const OwnErrors own(_state->instance, _state->device, _state->sharedFailure);
    _state->posed(strokes);
}

CardPicture::CardPicture(void* texture, int width, int height)
    : texture(texture)
    , width(width)
    , height(height)
{
    wgpuTextureAddRef(static_cast<WGPUTexture>(texture));
}

CardPicture::~CardPicture()
{
    wgpuTextureRelease(static_cast<WGPUTexture>(texture));
}

void* GpuPainter::card() const
{
    return _state->device.Get();
}

bool GpuPainter::shares() const
{
    return _state->sharedFailure != nullptr;
}

std::shared_ptr<CardPicture> GpuPainter::renderOnCard(const Camera& camera, const RenderSettings& settings, const PictureOptions& options,
    std::string& error)
{
    State& s = *_state;
    PictureOptions plain = options;
    plain.fine = false;
    wgpu::Limits limits;
    s.device.GetLimits(&limits);
    if (camera.width < 1 || camera.height < 1 || static_cast<uint32_t>(std::max(camera.width, camera.height)) > limits.maxTextureDimension2D / 2)
    {
        error = "The picture is too large for the graphics card.";
        return nullptr;
    }
    s.onto = s.texture(static_cast<uint32_t>(camera.width), static_cast<uint32_t>(camera.height), kColorFormat,
        wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding, 1);
    const wgpu::Texture made = s.onto;
    error.clear();
    render(camera, settings, nullptr, plain, error);
    s.onto = nullptr;
    if (error.empty())
        error = *s.failure;
    if (!error.empty())
        return nullptr;
    return std::make_shared<CardPicture>(made.Get(), camera.width, camera.height);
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
    const OwnErrors own(s.instance, s.device, s.sharedFailure);
    const auto started = std::chrono::steady_clock::now();
    wgpu::Limits limits;
    s.device.GetLimits(&limits);
    if (camera.width < 1 || camera.height < 1
        || static_cast<uint32_t>(std::max(camera.width, camera.height)) > limits.maxTextureDimension2D / 2)
    {
        error = "The picture is too large for the graphics card.";
        return {};
    }
    if (s.failure->empty())
        s.size(camera.width, camera.height, fine);
#ifdef __EMSCRIPTEN__
    // From some frame before, which is when it is heard of.
    if (s.failure->empty() && !s.onto)
        s.picture = s.browser.texture();
    if (!s.failure->empty() || (!s.picture && !s.onto))
    {
        error = s.failure->empty() ? "The page can't be drawn into." : *s.failure;
        return {};
    }
#endif
    const bool materials = view.guide == Guide::Materials;
    if (materials || s.cut)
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
    frame.focal = static_cast<float>(focalOf(camera));
    frame.cx = static_cast<float>(middleX(camera));
    frame.cy = static_cast<float>(middleY(camera));
    frame.nearest = static_cast<float>(camera.nearest);
    frame.width = static_cast<float>(camera.width);
    frame.height = static_cast<float>(camera.height);
    frame.depthScale = kDepthScale;
    frame.hazeHalf = static_cast<float>(settings.hazeHalf);
    frame.haze[0] = settings.haze.r;
    frame.haze[1] = settings.haze.g;
    frame.haze[2] = settings.haze.b;
    frame.bristleRanks = kMostBristles + 1;
    frame.occlusion = settings.occlusion ? 1 : 0;
    frame.pictureScale = fine ? 2.0f : 1.0f;
    frame.thickness = static_cast<float>(settings.thickness);
    frame.wobble = static_cast<float>(settings.wobble);
    frame.boil = settings.boil;
    frame.drawn = static_cast<float>(settings.drawn);
    frame.each = static_cast<float>(settings.each);
    put(frame.light, normalized(settings.light));
    frame.drawing = settings.drawing;
    frame.alone = settings.alone;
    frame.strokes = static_cast<float>(s.strokeCount);
    frame.nearer = static_cast<float>(settings.nearer);
    s.queue.WriteBuffer(s.frame, 0, &frame, sizeof(frame));

    // A stroke's place is its part's plus its own among that part's.
    const std::vector<State::Shown> shown = s.inView(camera, std::max(1.0, settings.thickness) * (1.0 + settings.wobble));
    std::vector<uint32_t> copyOf(s.countOf.size(), UINT32_MAX);
    for (const State::Shown& one : shown)
        if (one.partOn != 0)
        {
            const Item& item = s.model->items[static_cast<size_t>(s.drawn[one.run].copiesOf)];
            for (uint32_t p = item.firstPart; p < item.firstPart + item.partCount; ++p)
                copyOf[p + one.partOn] = p;
        }
    std::vector<uint32_t> places(s.countOf.size());
    uint64_t next = 0;
    for (const uint32_t part : objectOrder(*s.model, camera.eye))
    {
        places[part] = settings.leavesOut(part) ? UINT32_MAX
            : static_cast<uint32_t>(next) | (settings.ofObject(part) == RenderSettings::Object::Whole ? 0x80000000u : 0u);
        next += s.countOf[part] + (copyOf[part] == UINT32_MAX ? 0 : s.restOf[copyOf[part]]);
    }
    if (next > kMostStrokes)
    {
        error = "There are too many strokes in the picture for the graphics card.";
        return {};
    }
    s.queue.WriteBuffer(s.places, 0, places.data(), places.size() * 4);
    s.plan(shown, places);
    s.makeRoom(shown);

    wgpu::CommandEncoder encoder = s.device.CreateCommandEncoder();
    {
        wgpu::RenderPassDepthStencilAttachment attachment{};
        attachment.view = s.modelDepth.CreateView();
        attachment.depthLoadOp = wgpu::LoadOp::Clear;
        attachment.depthStoreOp = wgpu::StoreOp::Store;
        attachment.depthClearValue = 0.0f;
        wgpu::RenderPassDescriptor descriptor{};
        descriptor.depthStencilAttachment = &attachment;
        wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&descriptor);
        pass.SetPipeline(s.depth);
        pass.SetBindGroup(0, s.depthGroup);
        pass.SetVertexBuffer(0, s.corners);
        if (!s.cut)
            pass.Draw(s.cornerCount);
        for (const State::LookRun& run : s.runs)
            if (s.cut && !run.cut)
                pass.Draw(run.count, 1, run.first);
        if (s.cut)
        {
            pass.SetPipeline(s.cutDepth);
            pass.SetVertexBuffer(1, s.lookCorners);
        }
        for (const State::LookRun& run : s.runs)
        {
            if (!s.cut || !run.cut)
                continue;
            pass.SetBindGroup(0, run.group);
            pass.Draw(run.count, 1, run.first);
        }
        pass.End();
    }
    wgpu::RenderPassColorAttachment color{};
    color.view = s.samples.CreateView();
    color.loadOp = wgpu::LoadOp::Clear;
    color.storeOp = wgpu::StoreOp::Store;
    // Over nothing, the color of an edge comes out multiplied by how much of
    // the pixel is covered.
    if (paper)
        color.clearValue = {paper->r, paper->g, paper->b, 1.0};
    else
        color.clearValue = {0.0, 0.0, 0.0, 0.0};
    if (materials)
    {
        // Before the paint, whose depths are its places in the painting.
        const auto look = [&](RenderSettings::Object which, bool first, bool last) {
            wgpu::RenderPassDepthStencilAttachment depths{};
            depths.view = s.samplesDepth.CreateView();
            depths.depthLoadOp = first ? wgpu::LoadOp::Clear : wgpu::LoadOp::Load;
            depths.depthStoreOp = last ? wgpu::StoreOp::Discard : wgpu::StoreOp::Store;
            depths.depthClearValue = 0.0f;
            wgpu::RenderPassDescriptor descriptor{};
            descriptor.colorAttachmentCount = 1;
            descriptor.colorAttachments = &color;
            descriptor.depthStencilAttachment = &depths;
            wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&descriptor);
            pass.SetPipeline(s.look);
            pass.SetVertexBuffer(0, s.corners);
            pass.SetVertexBuffer(1, s.lookCorners);
            for (const State::LookRun& run : s.runs)
            {
                pass.SetBindGroup(0, run.group);
                if (settings.objects.empty())
                {
                    pass.Draw(run.count, 1, run.first);
                    continue;
                }
                for (uint32_t p = 0; p < s.model->parts.size(); ++p)
                {
                    const Part& part = s.model->parts[p];
                    const uint32_t from = std::max(run.first, part.firstTriangle * 3);
                    const uint32_t to = std::min(run.first + run.count, (part.firstTriangle + part.triangleCount) * 3);
                    if (from < to && settings.ofObject(p) == which)
                        pass.Draw(to - from, 1, from);
                }
            }
            pass.End();
            color.loadOp = wgpu::LoadOp::Load;
        };
        const bool split = settings.nearer > 0.0 && std::count(settings.objects.begin(), settings.objects.end(), RenderSettings::Object::Whole) > 0;
        look(RenderSettings::Object::Nearer, true, !split);
        if (split)
        {
            // Those that are there however far off, and back again.
            const wgpu::Buffer far = s.buffer(8, wgpu::BufferUsage::CopySrc);
            const float both[] = {0.0f, frame.nearer};
            s.queue.WriteBuffer(far, 0, both, sizeof(both));
            encoder.CopyBufferToBuffer(far, 0, s.frame, offsetof(Frame, nearer), 4);
            look(RenderSettings::Object::Whole, false, true);
            encoder.CopyBufferToBuffer(far, 4, s.frame, offsetof(Frame, nearer), 4);
        }
    }
    for (size_t r = 0; r < s.rounds.size(); ++r)
    {
        const State::Round& round = s.rounds[r];
        const State::Room& room = s.rooms[r];
        uint32_t dabsIn = 0;
        uint32_t strokesIn = 0;
        for (const size_t i : round.shown)
        {
            dabsIn += s.drawn[shown[i].run].dabCount;
            strokesIn += s.drawn[shown[i].run].count;
        }
        encoder.CopyBufferToBuffer(s.drawsNone, 0, s.draws, 0, sizeof(Draws));
        {
            wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
            pass.SetPipeline(s.project);
            pass.SetBindGroup(0, room.project);
            pass.DispatchWorkgroups((dabsIn + 255) / 256);
            pass.SetPipeline(s.gather);
            pass.SetBindGroup(0, room.gather);
            pass.DispatchWorkgroups((strokesIn + 63) / 64);
            pass.SetPipeline(s.settle);
            pass.SetBindGroup(0, s.settleGroup);
            pass.DispatchWorkgroups(1);
            pass.End();
        }
        const bool first = r == 0;
        const bool last = r + 1 == s.rounds.size();
        if (last)
        {
            color.resolveTarget = (s.onto ? s.onto : s.picture).CreateView();
            color.storeOp = wgpu::StoreOp::Discard;
        }
        wgpu::RenderPassDepthStencilAttachment attachment{};
        attachment.view = s.samplesDepth.CreateView();
        attachment.depthLoadOp = first ? wgpu::LoadOp::Clear : wgpu::LoadOp::Load;
        attachment.depthStoreOp = last ? wgpu::StoreOp::Discard : wgpu::StoreOp::Store;
        attachment.depthClearValue = 0.0f;
        wgpu::RenderPassDescriptor descriptor{};
        descriptor.colorAttachmentCount = 1;
        descriptor.colorAttachments = &color;
        descriptor.depthStencilAttachment = &attachment;
        wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&descriptor);
        if (first && view.guide == Guide::Clay)
        {
            pass.SetPipeline(s.guide);
            pass.SetBindGroup(0, s.guideGroup);
            pass.Draw(3);
        }
        if (first && view.wire)
        {
            pass.SetPipeline(s.wire);
            pass.SetBindGroup(0, s.wireGroup);
            pass.SetVertexBuffer(0, s.corners);
            pass.Draw(s.cornerCount);
        }
        pass.SetBindGroup(0, room.paint);
        if (round.opaque)
        {
            pass.SetPipeline(s.widePieces);
            pass.SetBindGroup(1, s.wideGroup);
            pass.DrawIndirect(s.draws, 0);
            pass.SetPipeline(s.thinPieces);
            pass.SetBindGroup(1, s.thinGroup);
            pass.DrawIndirect(s.draws, 16);
        }
        if (!round.pieces.empty())
        {
            pass.SetPipeline(s.orderedPieces);
            pass.SetBindGroup(1, room.orderedGroup);
            pass.Draw(kWideSides, static_cast<uint32_t>(round.pieces.size() / 2));
        }
        pass.End();
        color.loadOp = wgpu::LoadOp::Load;
#ifndef __EMSCRIPTEN__
        encoder.CopyBufferToBuffer(s.draws, 0, s.drawsBack, r * sizeof(Draws), sizeof(Draws));
#endif
    }
    wgpu::CommandBuffer commands = encoder.Finish();
    s.queue.Submit(1, &commands);
    const double prepareMs = since(started);
    if (s.onto)
    {
        if (!s.failure->empty())
            error = *s.failure;
        return {};
    }
#ifdef __EMSCRIPTEN__
    // Reading waits for the drawing. How many pieces there were would only
    // be known later.
    const auto reading = std::chrono::steady_clock::now();
    Picture picture;
    picture.width = camera.width;
    picture.height = camera.height;
    s.browser.read(camera.width, camera.height, picture.rgba);
    s.picture = nullptr;
    if (stats)
        *stats = {prepareMs, 0.0, since(reading), 0, 0, 0};
    return picture;
#else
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
    wgpu::TexelCopyTextureInfo from{};
    from.texture = s.picture;
    wgpu::TexelCopyBufferInfo to{};
    to.buffer = s.pictureBack;
    to.layout.bytesPerRow = rowBytes;
    to.layout.rowsPerImage = high;
    const wgpu::Extent3D extent{wide, high, 1};
    encoder.CopyTextureToBuffer(&from, &to, &extent);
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
    if (!s.failure->empty() || !mapped)
    {
        error = s.failure->empty() ? "The picture could not be read back." : *s.failure;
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
    std::vector<Draws> drawn(s.rounds.size());
    std::memcpy(drawn.data(), s.drawsBack.GetConstMappedRange(), drawn.size() * sizeof(Draws));
    s.pictureBack.Unmap();
    s.drawsBack.Unmap();
    if (stats)
    {
        *stats = {prepareMs, drawMs, since(reading), 0, 0, 0};
        for (size_t i = 0; i < drawn.size(); ++i)
        {
            if (!s.rounds[i].opaque)
                continue;
            stats->wide += drawn[i].wide;
            stats->thin += drawn[i].thin;
            stats->dropped += drawn[i].dropped;
        }
    }
    return picture;
#endif
}

#ifdef __EMSCRIPTEN__
bool GpuPainter::pending()
{
    Browser::get().ask();
    return !Browser::get().settled;
}

void GpuPainter::whenChanged(std::function<void()> changed)
{
    Browser::get().changed = std::move(changed);
}
#endif

} // namespace painted3d
