#include "xfl_writer.h"
#include "../data/raw_element.h"
#include "../data/video_instance.h"

#include "edge_writer.h"

#include "../data/bitmap.h"
#include "../data/bitmap_fill.h"
#include "../data/bitmap_instance.h"
#include "../data/filter.h"
#include "../data/document.h"
#include "../data/folder.h"
#include "../data/group.h"
#include "../data/linear_gradient.h"
#include "../data/morph_shape.h"
#include "../data/oval_primitive.h"
#include "../data/radial_gradient.h"
#include "../data/rectangle_primitive.h"
#include "../data/shape.h"
#include "../data/solid_color.h"
#include "../data/static_text.h"
#include "../data/symbol.h"
#include "../data/symbol_list.h"
#include "../data/bitmap_decoder.h"
#include "../edit/brush_texture.h"
#include "../edit/brush_material.h"
#include "../edit/shape_tween.h"
#include "../edit/scene3d.h"
#include "../util/parallel.h"

#include "../third_party/tinyxml2/tinyxml2.h"

#include <algorithm>
#include <cstdint>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace fla {

namespace {

using tinyxml2::XMLDocument;
using tinyxml2::XMLElement;
using tinyxml2::XMLPrinter;

/// Formats a double compactly but without losing the value: the shortest of the
/// usual precisions that still reads back as the same number.
///
/// tinyxml2 would write %.17g, which is exact but turns 0.1 into
/// 0.10000000000000001 all through the file.
std::string formatDouble(double value)
{
    // A file cannot hold "nan" or "inf", which no reader takes for a number;
    // zero is the least harm.
    if (!std::isfinite(value))
        return "0";

    // In range before the cast, which is undefined past a long long.
    if (std::fabs(value) < 1.0e15 &&
        value == static_cast<long long>(value))
    {
        return std::to_string(static_cast<long long>(value));
    }

    char buffer[64];
    for (int precision = 6; precision <= 17; ++precision)
    {
        std::snprintf(buffer, sizeof(buffer), "%.*g", precision, value);
        if (std::strtod(buffer, nullptr) == value)
            break;
    }
    return std::string(buffer);
}

/// The node being written and the modeled attributes its file wrote: those
/// are written even at Phoenix's default (see DOMElement::presentAttributes).
const XMLElement* g_presentNode = nullptr;
const std::vector<std::string>* g_present = nullptr;

bool wasPresent(const XMLElement* node, const char* name)
{
    if (node != g_presentNode || !g_present)
        return false;
    for (const std::string& present : *g_present)
    {
        if (present == name)
            return true;
    }
    return false;
}

/// Makes the attributes the file wrote on \a node be written back, for as
/// long as it lives.
class PresentScope
{
public:
    PresentScope(const XMLElement* node, const std::vector<std::string>& present)
        : _node(g_presentNode)
        , _present(g_present)
    {
        g_presentNode = node;
        g_present = &present;
    }

    ~PresentScope()
    {
        g_presentNode = _node;
        g_present = _present;
    }

private:
    const XMLElement* _node;
    const std::vector<std::string>* _present;
};

/// Writes back the attributes kept as read, after the modeled ones: one the
/// writer has set already stays as set.
void writeKept(XMLElement* node, const std::vector<std::pair<std::string, std::string>>& kept)
{
    for (const auto& attribute : kept)
    {
        // Painted 3D scenes stay out of FLA files, their files with them.
        if (!node->Attribute(attribute.first.c_str()) && !scene3d::isSceneAttribute(attribute.first))
            node->SetAttribute(attribute.first.c_str(), attribute.second.c_str());
    }
}

/// Writes a color as #RRGGBB, with alpha split out the way the format stores
/// it. Both are omitted when they match the reader's default of opaque black.
void setColor(XMLElement* node, const char* colorName, const char* alphaName,
    const uint8_t rgba[4], bool forceWrite = false)
{
    const bool defaultColor = rgba[0] == 0 && rgba[1] == 0 && rgba[2] == 0;
    if (forceWrite || !defaultColor || wasPresent(node, colorName))
    {
        char buffer[16];
        std::snprintf(buffer, sizeof(buffer), "#%02X%02X%02X", rgba[0], rgba[1], rgba[2]);
        node->SetAttribute(colorName, buffer);
    }

    if (alphaName && (rgba[3] != 255 || wasPresent(node, alphaName)))
        node->SetAttribute(alphaName, formatDouble(rgba[3] / 255.0).c_str());
}

/// Numbers separated by commas.
std::string joinNumbers(const std::vector<double>& values)
{
    std::string out;
    for (size_t i = 0; i < values.size(); ++i)
        out += (i ? "," : "") + formatDouble(values[i]);
    return out;
}

void setString(XMLElement* node, const char* name, const std::string& value)
{
    if (!value.empty() || wasPresent(node, name))
        node->SetAttribute(name, value.c_str());
}

void setInt(XMLElement* node, const char* name, int value, int defaultValue)
{
    if (value != defaultValue || wasPresent(node, name))
        node->SetAttribute(name, value);
}

void setDouble(XMLElement* node, const char* name, double value, double defaultValue)
{
    if (value != defaultValue || wasPresent(node, name))
        node->SetAttribute(name, formatDouble(value).c_str());
}

void setBool(XMLElement* node, const char* name, bool value, bool defaultValue)
{
    if (value != defaultValue || wasPresent(node, name))
        node->SetAttribute(name, value);
}

bool isIdentity(const Transform& t)
{
    return t.m11 == 1.0 && t.m12 == 0.0 && t.m21 == 0.0 &&
           t.m22 == 1.0 && t.tx == 0.0 && t.ty == 0.0;
}

/// Writes <matrix><Matrix .../></matrix>, skipping it entirely for an identity
/// transform since the reader defaults to identity anyway.
void writeMatrix(const Transform& transform, XMLElement* parent, const char* wrapperName = "matrix",
    bool keep = false)
{
    if (isIdentity(transform) && !keep)
        return;

    XMLDocument* doc = parent->GetDocument();
    XMLElement* wrapper = doc->NewElement(wrapperName);
    XMLElement* matrix = doc->NewElement("Matrix");

    setDouble(matrix, "a", transform.m11, 1.0);
    setDouble(matrix, "b", transform.m12, 0.0);
    setDouble(matrix, "c", transform.m21, 0.0);
    setDouble(matrix, "d", transform.m22, 1.0);
    setDouble(matrix, "tx", transform.tx, 0.0);
    setDouble(matrix, "ty", transform.ty, 0.0);

    wrapper->InsertEndChild(matrix);
    parent->InsertEndChild(wrapper);
}

void writeTransformationPoint(const Point& point, XMLElement* parent, bool keep = false)
{
    if (point.x == 0.0 && point.y == 0.0 && !keep)
        return;

    XMLDocument* doc = parent->GetDocument();
    XMLElement* wrapper = doc->NewElement("transformationPoint");
    XMLElement* node = doc->NewElement("Point");

    setDouble(node, "x", point.x, 0.0);
    setDouble(node, "y", point.y, 0.0);

    wrapper->InsertEndChild(node);
    parent->InsertEndChild(wrapper);
}

/// Formats a morph point, which shares the edge format's twip encoding but is
/// written as a comma-separated pair.
std::string formatMorphPoint(const Point& point)
{
    return EdgeWriter::formatMorphCoordinate(point.x) + ", " +
           EdgeWriter::formatMorphCoordinate(point.y);
}

const char* symbolTypeName(SymbolType type)
{
    switch (type)
    {
    case SymbolType::Button: return "button";
    case SymbolType::MovieClip: return "movie clip";
    case SymbolType::Graphic: break;
    }
    return "graphic";
}

const char* loopTypeName(LoopType type)
{
    switch (type)
    {
    case LoopType::SingleFrame: return "single frame";
    case LoopType::Loop: return "loop";
    case LoopType::PingPong: return "ping pong";
    case LoopType::LoopReverse: return "loop reverse";
    case LoopType::PlayOnceReverse: return "play once reverse";
    case LoopType::PlayOnce:
    case LoopType::None: break;
    }
    return "play once";
}

const char* layerTypeName(Layer::Type type)
{
    switch (type)
    {
    case Layer::Type::Mask: return "mask";
    case Layer::Type::Masked: return "masked";
    case Layer::Type::Folder: return "folder";
    case Layer::Type::Guide: return "guide";
    case Layer::Type::Normal: break;
    }
    return "normal";
}

const char* alignmentName(TextRun::Alignment alignment)
{
    switch (alignment)
    {
    case TextRun::Alignment::Center: return "center";
    case TextRun::Alignment::Right: return "right";
    case TextRun::Alignment::Justify: return "justify";
    case TextRun::Alignment::Left: break;
    }
    return "left";
}

const char* strokeTagName(StrokeStyle::Style style)
{
    switch (style)
    {
    case StrokeStyle::Style::Dashed: return "DashedStroke";
    case StrokeStyle::Style::Ragged: return "RaggedStroke";
    case StrokeStyle::Style::Stipple: return "StippleStroke";
    case StrokeStyle::Style::Dotted: return "DottedStroke";
    case StrokeStyle::Style::Hatched: return "HatchedStroke";
    case StrokeStyle::Style::PaintBrush: return "PaintBrushStroke";
    case StrokeStyle::Style::Solid: break;
    }
    return "SolidStroke";
}

std::string toText(const XMLDocument& doc)
{
    XMLPrinter printer;
    doc.Print(&printer);
    const char* text = printer.CStr();

    // XML turns a literal carriage return into a line feed when it is read back.
    // FLA files use CR for the line breaks inside text runs, so those have to go out
    // as character references or they come back changed. The printer only ever
    // emits LF for its own formatting, so every CR reaching here is data.
    std::string out;
    for (const char* c = text; *c; ++c)
    {
        if (*c == '\r')
            out += "&#13;";
        else
            out.push_back(*c);
    }
    return out;
}

} // namespace

void XFLWriter::note(const std::string& description)
{
    for (const std::string& existing : _unsupported)
    {
        if (existing == description)
            return;
    }
    _unsupported.push_back(description);
}

std::string XFLWriter::symbolHref(const Symbol& symbol)
{
    return fileSafeHref(symbol.href.empty() ? symbol.name + ".xml" : symbol.href);
}

std::string XFLWriter::fileSafeHref(const std::string& href)
{
    std::string out = href;
    for (char& c : out)
    {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u < 0x20 || std::strchr("<>:\"\\|?*", c))
            c = '_';
    }
    // Each part of the path may not end with a dot or a space ("." and
    // ".." aside).
    size_t start = 0;
    while (start <= out.size())
    {
        size_t end = out.find('/', start);
        if (end == std::string::npos)
            end = out.size();
        const std::string part = out.substr(start, end - start);
        if (part != "." && part != "..")
            for (size_t i = end; i > start && (out[i - 1] == '.' || out[i - 1] == ' '); --i)
                out[i - 1] = '_';
        start = end + 1;
    }
    return out;
}

void XFLWriter::writeFillStyle(const FillStyle& fill, XMLElement* parent)
{
    XMLDocument* doc = parent->GetDocument();

    switch (fill.type())
    {
    case FillStyle::Type::SolidColor:
    {
        const SolidColor& solid = static_cast<const SolidColor&>(fill);
        if (_texturedShape)
        {
            // Textured paint, for other apps: a repeating bitmap fill of the
            // grain in the paint's color, its color kept for Phoenix.
            Transform placement;
            const std::string item = bakeTexture(*_texturedShape, solid.color, placement);
            if (!item.empty())
            {
                XMLElement* node = doc->NewElement("BitmapFill");
                node->SetAttribute("bitmapPath", item.c_str());
                setColor(node, "phoenixSolidColor", "phoenixSolidAlpha", solid.color, true);
                // Tile pixels to the shape's: scaled, turned, then moved, as
                // Phoenix lays the grain; a bitmap fill's matrix counts
                // twenty to a pixel.
                writeMatrix(placement, node);
                parent->InsertEndChild(node);
                break;
            }
        }
        XMLElement* node = doc->NewElement("SolidColor");
        // A solid fill always states its color: black is a real choice here,
        // not an absent one.
        setColor(node, "color", "alpha", solid.color, true);
        writeKept(node, solid.extraAttributes);
        parent->InsertEndChild(node);
        break;
    }

    case FillStyle::Type::LinearGradient:
    {
        const LinearGradient& gradient = static_cast<const LinearGradient&>(fill);
        XMLElement* node = doc->NewElement("LinearGradient");
        setString(node, "spreadMethod", gradient.spreadMethod);
        setString(node, "interpolationMethod", gradient.interpolationMethod);
        writeKept(node, gradient.extraAttributes);
        writeMatrix(gradient.transform, node);
        for (const GradientEntry& entry : gradient.entries)
        {
            XMLElement* entryNode = doc->NewElement("GradientEntry");
            entryNode->SetAttribute("ratio", formatDouble(entry.ratio).c_str());
            setColor(entryNode, "color", "alpha", entry.color, true);
            node->InsertEndChild(entryNode);
        }
        parent->InsertEndChild(node);
        break;
    }

    case FillStyle::Type::RadialGradient:
    {
        const RadialGradient& gradient = static_cast<const RadialGradient&>(fill);
        XMLElement* node = doc->NewElement("RadialGradient");
        setDouble(node, "focalPointRatio", gradient.focalPointRatio, 0.0);
        setString(node, "spreadMethod", gradient.spreadMethod);
        setString(node, "interpolationMethod", gradient.interpolationMethod);
        writeKept(node, gradient.extraAttributes);
        writeMatrix(gradient.transform, node);
        for (const RadialEntry& entry : gradient.entries)
        {
            XMLElement* entryNode = doc->NewElement("GradientEntry");
            entryNode->SetAttribute("ratio", formatDouble(entry.ratio).c_str());
            setColor(entryNode, "color", "alpha", entry.color, true);
            node->InsertEndChild(entryNode);
        }
        parent->InsertEndChild(node);
        break;
    }

    case FillStyle::Type::BitmapFill:
    {
        const BitmapFill& bitmap = static_cast<const BitmapFill&>(fill);
        XMLElement* node = doc->NewElement("BitmapFill");
        setString(node, "bitmapPath", bitmap.bitmapPath);
        setBool(node, "bitmapIsClipped", bitmap.bitmapIsClipped, false);
        writeKept(node, bitmap.extraAttributes);
        writeMatrix(bitmap.transform, node);
        parent->InsertEndChild(node);
        break;
    }
    }
}

std::string XFLWriter::bakeTexture(const Shape& shape, const uint8_t rgba[4], Transform& placement)
{
    const texture::Spec spec = texture::of(shape);
    const auto path = material::of(shape);
    const double turn = spec.rotation * 3.14159265358979323846 / 180.0;
    const double s = 20.0 * spec.scale;
    placement = Transform(s * std::cos(turn), s * std::sin(turn), -s * std::sin(turn), s * std::cos(turn),
        spec.offsetX, spec.offsetY);
    char key[96];
    std::snprintf(key, sizeof(key), " %02X%02X%02X%02X %d", rgba[0], rgba[1], rgba[2], rgba[3],
        static_cast<int>(std::lround(spec.strength * 100.0)));
    std::string item = "Phoenix Texture " + spec.name + key;
    if (!path.dabs.empty())
        item += " Stroke " + std::to_string(_baked.size()+1);
    else
        for (const BakedTexture& baked : _baked)
            if (baked.item == item)
                return item;

    // The grain's coverage: a built-in tile, or a library bitmap's
    // lightness.
    texture::Tile tile;
    const std::string prefix = texture::kBitmapPrefix;
    if (spec.name.compare(0, prefix.size(), prefix) == 0)
    {
        const DOMElement* up = &shape;
        while (up && up->domType() != DOMElement::DOMType::Document)
            up = up->parent;
        const auto* document = static_cast<const Document*>(up);
        const std::string wanted = spec.name.substr(prefix.size());
        for (const Resource* resource : document ? document->resources : std::vector<Resource*>())
        {
            if (!resource || resource->resourceType() != Resource::Type::Bitmap)
                continue;
            const Bitmap* bitmap = static_cast<const Bitmap*>(resource);
            DecodedBitmap pixels;
            if (bitmap->name != wanted || !decodeLosslessBitmap(bitmap->datData.get(), pixels) || pixels.width <= 0)
                continue;
            tile.size = std::min(pixels.width, pixels.height);
            tile.coverage.resize(static_cast<size_t>(tile.size) * static_cast<size_t>(tile.size));
            for (int y = 0; y < tile.size; ++y)
                for (int x = 0; x < tile.size; ++x)
                {
                    const uint32_t p = pixels.pixels[static_cast<size_t>(y) * static_cast<size_t>(pixels.width) + x];
                    const int a = (p >> 24) & 0xFF;
                    // Unpremultiplied lightness, as Phoenix reads it.
                    const auto un = [a](int c) { return a > 0 ? std::min(255, c * 255 / a) : 0; };
                    const int light = (un((p >> 16) & 0xFF) * 299 + un((p >> 8) & 0xFF) * 587 + un(p & 0xFF) * 114) / 1000;
                    tile.coverage[static_cast<size_t>(y) * static_cast<size_t>(tile.size) + x] = static_cast<uint8_t>(light);
                }
            break;
        }
    }
    else
        tile = texture::builtInTile(spec.name);
    if (tile.size <= 0)
    {
        note("textured paint whose texture is a JPEG or missing bitmap (other apps show it plain)");
        return {};
    }

    auto mask = material::render(path, spec, tile);
    const bool profiled = !mask.alpha.empty();
    if (profiled)
        placement = Transform(20*mask.step, 0, 0, 20*mask.step, mask.x, mask.y);
    const auto& coverage = profiled ? mask.alpha : tile.coverage;
    uint32_t palette[256];
    for (int i = 0; i < 256; ++i)
    {
        const double cover = profiled ? i / 255.0 : 1.0 - spec.strength + spec.strength * i / 255.0;
        const uint32_t a = static_cast<uint32_t>(std::lround(rgba[3] * cover));
        const auto pre = [a](uint8_t c) { return static_cast<uint32_t>((c * a + 127) / 255); };
        palette[i] = (a << 24) | (pre(rgba[0]) << 16) | (pre(rgba[1]) << 8) | pre(rgba[2]);
    }
    // Limit queued ARGB to 12 MiB. A larger library bitmap runs alone.
    constexpr size_t batchPixels = 3 * 1024 * 1024;
    if (_pendingPixels + coverage.size() > batchPixels || _pendingTextures.size() >= 32)
        encodePendingTextures();
    std::vector<uint32_t> pixels(coverage.size());
    for (size_t i = 0; i < coverage.size(); ++i)
        pixels[i] = palette[coverage[i]];
    if (spec.fixed)
        note("textured paint whose grain keeps its size in the frame (other apps scale it with the art)");
    BakedTexture baked;
    baked.item = item;
    baked.dataFile = std::string(kBakedDataPrefix) + std::to_string(_baked.size() + 1) + ".dat";
    baked.width = profiled ? mask.width : tile.size;
    baked.height = profiled ? mask.height : tile.size;
    _baked.push_back(std::move(baked));
    _pendingPixels += pixels.size();
    _pendingTextures.push_back(std::move(pixels));
    if (_pendingPixels >= batchPixels)
        encodePendingTextures();
    return item;
}

void XFLWriter::encodePendingTextures()
{
    // Keep XML, file names and order on the writing thread. Each worker
    // fills a distinct, already allocated entry before writing resumes.
    const size_t first = _baked.size() - _pendingTextures.size();
    const size_t grain = _pendingPixels < 65536 ? _pendingTextures.size() : 1;
    parallelFor(_pendingTextures.size(), grain, [&](size_t from, size_t to) {
        for (size_t i = from; i < to; ++i)
        {
            auto& baked = _baked[first + i];
            baked.data = encodeLosslessBitmap(baked.width, baked.height, _pendingTextures[i],
                                              BitmapCompression::Balanced);
        }
    });
    _pendingTextures.clear();
    _pendingPixels = 0;
}

std::string XFLWriter::withBakedMedia(const std::string& documentXml) const
{
    if (_baked.empty())
        return documentXml;
    XMLDocument doc;
    if (doc.Parse(documentXml.c_str(), documentXml.size()) != tinyxml2::XML_SUCCESS || !doc.RootElement())
        return documentXml;
    XMLElement* root = doc.RootElement();
    XMLElement* media = root->FirstChildElement("media");
    if (!media)
    {
        // Where FLA files put it: after the folders and fonts, before the
        // symbols and timelines.
        media = doc.NewElement("media");
        XMLElement* before = nullptr;
        for (XMLElement* child = root->FirstChildElement(); child; child = child->NextSiblingElement())
        {
            const std::string name = child->Name();
            if (name == "symbols" || name == "timelines" || name == "scripts" || name == "extendedSwatchLists")
                break;
            before = child;
        }
        if (before)
            root->InsertAfterChild(before, media);
        else
            root->InsertFirstChild(media);
    }
    for (const BakedTexture& baked : _baked)
    {
        XMLElement* node = doc.NewElement("DOMBitmapItem");
        node->SetAttribute("name", baked.item.c_str());
        node->SetAttribute("allowSmoothing", "true");
        node->SetAttribute("href", baked.item.c_str());
        node->SetAttribute("bitmapDataHRef", baked.dataFile.c_str());
        node->SetAttribute("frameRight", baked.width * 20);
        node->SetAttribute("frameBottom", baked.height * 20);
        node->SetAttribute(kBakedAttribute, "true");
        media->InsertEndChild(node);
    }
    tinyxml2::XMLPrinter printer;
    doc.Print(&printer);
    return printer.CStr();
}

void XFLWriter::writeStrokeStyle(const StrokeStyle& stroke, XMLElement* parent)
{
    XMLDocument* doc = parent->GetDocument();

    XMLElement* node = doc->NewElement(strokeTagName(stroke.style()));
    setDouble(node, "weight", stroke.weight, 1.0);
    setString(node, "scaleMode", stroke.scaleMode);
    if (stroke.style() == StrokeStyle::Style::PaintBrush)
        node->SetAttribute("paintBrushDefinition", stroke.paintBrushDefinition);
    setString(node, "solidStyle", stroke.solidStyle);
    setString(node, "caps", stroke.caps);
    setString(node, "joints", stroke.joints);
    setDouble(node, "miterLimit", stroke.miterLimit, 3.0);
    setBool(node, "pixelHinting", stroke.pixelHinting, false);
    if (stroke.style() == StrokeStyle::Style::Dashed)
    {
        setDouble(node, "dash1", stroke.dash1, 6.0);
        setDouble(node, "dash2", stroke.dash2, 6.0);
    }
    if (stroke.style() == StrokeStyle::Style::Dotted)
        node->SetAttribute("dotSpace", formatDouble(stroke.dotSpace).c_str());
    for (const auto& entry : stroke.styleAttributes)
        node->SetAttribute(entry.first.c_str(), entry.second.c_str());
    for (const auto& entry : stroke.extraAttributes)
        node->SetAttribute(entry.first.c_str(), entry.second.c_str());

    if (stroke.fill)
    {
        XMLElement* fillNode = doc->NewElement("fill");
        writeFillStyle(*stroke.fill, fillNode);
        node->InsertEndChild(fillNode);
    }
    // The width profile as it is now, from the Width tool or a pen's
    // pressure, in place of the one read.
    const auto isProfile = [](const std::string& xml) {
        const size_t start = xml.find_first_not_of(" \t\r\n");
        return start != std::string::npos && xml.compare(start, 19, "<VariablePointWidth") == 0;
    };
    // The profile as read, while it is unchanged, is written as it came.
    const auto unchanged = [&stroke](const std::string& xml) {
        XMLDocument read;
        if (read.Parse(xml.c_str(), xml.size()) != tinyxml2::XML_SUCCESS || !read.RootElement())
            return false;
        std::vector<StrokeStyle::WidthMarker> markers;
        for (const XMLElement* marker = read.RootElement()->FirstChildElement("WidthMarker"); marker;
             marker = marker->NextSiblingElement("WidthMarker"))
        {
            StrokeStyle::WidthMarker point;
            point.position = marker->DoubleAttribute("position", 0.0);
            point.left = marker->DoubleAttribute("left", 0.5);
            point.right = marker->DoubleAttribute("right", 0.5);
            const char* type = marker->Attribute("type");
            point.corner = type && std::strcmp(type, "corner") == 0;
            markers.push_back(point);
        }
        std::stable_sort(markers.begin(), markers.end(),
            [](const StrokeStyle::WidthMarker& a, const StrokeStyle::WidthMarker& b) { return a.position < b.position; });
        return markers == stroke.widthProfile;
    };
    bool kept = false;
    for (const std::string& xml : stroke.extraChildren)
    {
        if (isProfile(xml))
        {
            if (kept || !unchanged(xml))
                continue;
            kept = true;
        }
        appendRawXml(xml, node);
    }
    if (!kept && !stroke.widthProfile.empty())
    {
        XMLElement* profile = doc->NewElement("VariablePointWidth");
        for (const StrokeStyle::WidthMarker& marker : stroke.widthProfile)
        {
            XMLElement* point = doc->NewElement("WidthMarker");
            point->SetAttribute("position", formatDouble(marker.position).c_str());
            point->SetAttribute("left", formatDouble(marker.left).c_str());
            point->SetAttribute("right", formatDouble(marker.right).c_str());
            if (marker.corner)
                point->SetAttribute("type", "corner");
            profile->InsertEndChild(point);
        }
        node->InsertEndChild(profile);
    }

    parent->InsertEndChild(node);
}

void XFLWriter::writeElementCommon(const Element& element, XMLElement* node)
{
    setBool(node, "isSelected", element.isSelected, false);
    setBool(node, "isFloating", element.isFloating, false);
    setBool(node, "lockFlag", element.isLocked, false);

    // An instance placed by a 3D matrix (matrix3D, among its kept
    // attributes) has no 2D one, and its transformation point is in its
    // parent's space.
    double values[16];
    const auto* instance = dynamic_cast<const SymbolInstance*>(&element);
    if (instance && instance->matrix3D(values))
    {
        const Transform& t = element.transform;
        const Point& p = element.transformationPoint;
        const auto rounded = [](double v) { return std::round(v * 1.0e6) / 1.0e6; };
        writeTransformationPoint(Point(rounded(t.m11 * p.x + t.m21 * p.y + t.tx), rounded(t.m12 * p.x + t.m22 * p.y + t.ty)),
            node, element.keepTransformationPoint);
        return;
    }
    writeMatrix(element.transform, node, "matrix", element.keepMatrix);
    writeTransformationPoint(element.transformationPoint, node, element.keepTransformationPoint);
}

void XFLWriter::writeElementKept(const Element& element, XMLElement* node)
{
    writeKept(node, element.extraAttributes);
    for (const std::string& xml : element.extraChildren)
        appendRawXml(xml, node);
}

void XFLWriter::writeShape(const Shape& shape, XMLElement* parent)
{
    XMLDocument* doc = parent->GetDocument();
    XMLElement* node = doc->NewElement("DOMShape");
    PresentScope present(node, shape.presentAttributes);

    writeElementCommon(shape, node);
    setBool(node, "isDrawingObject", shape.isDrawingObject, false);

    // A textured shape's solid fills go out as baked grain (bakeTexture).
    struct Texturing
    {
        const Shape*& current;
        ~Texturing() { current = nullptr; }
    } texturing{_texturedShape};
    if (_bakeTextures && texture::of(shape).valid())
        _texturedShape = &shape;

    if (!shape.fillsMap.empty())
    {
        XMLElement* fills = doc->NewElement("fills");
        for (const auto& entry : shape.fillsMap)
        {
            XMLElement* fillStyle = doc->NewElement("FillStyle");
            fillStyle->SetAttribute("index", entry.first);
            if (entry.second)
                writeFillStyle(*entry.second, fillStyle);
            fills->InsertEndChild(fillStyle);
        }
        node->InsertEndChild(fills);
    }

    if (!shape.strokesMap.empty())
    {
        XMLElement* strokes = doc->NewElement("strokes");
        for (const auto& entry : shape.strokesMap)
        {
            XMLElement* strokeStyle = doc->NewElement("StrokeStyle");
            strokeStyle->SetAttribute("index", entry.first);
            if (entry.second)
                writeStrokeStyle(*entry.second, strokeStyle);
            strokes->InsertEndChild(strokeStyle);
        }
        node->InsertEndChild(strokes);
    }

    // The cubics kept beside the edges describe them as read; once the
    // edges change they would describe something else, so they go.
    const bool cubics = shape.cubicsStillMatch();
    if (!shape.edges.empty())
    {
        XMLElement* edges = doc->NewElement("edges");
        size_t cubic = 0;
        for (size_t i = 0; i < shape.edges.size(); ++i)
        {
            while (cubics && cubic < shape.cubicEdges.size() && shape.cubicEdges[cubic].first == i)
                appendRawXml(shape.cubicEdges[cubic++].second, edges);
            const Edge* edge = shape.edges[i];
            if (!edge)
                continue;

            XMLElement* edgeNode = doc->NewElement("Edge");
            setInt(edgeNode, "fillStyle0", edge->fillStyle0, -1);
            setInt(edgeNode, "fillStyle1", edge->fillStyle1, -1);
            setInt(edgeNode, "strokeStyle", edge->strokeStyle, -1);

            // Prefer the text the file was read with: it round-trips exactly,
            // including anything the reader normalized away. Regenerating is for
            // edges that have actually been edited, and writes their cubics
            // as the FLA stores them, quadratics here and the cubics after.
            std::vector<std::string> cubicRecords;
            const std::string data = edge->data.empty()
                ? EdgeWriter::writeEdgeAsAnimate(*edge, cubicRecords)
                : edge->data;
            edgeNode->SetAttribute("edges", data.c_str());
            // The compatible quadratic approximation can introduce extra
            // anchors. Keep exact path topology for point constraints.
            std::string flags;
            bool constrained = false;
            for (size_t p = 0; p < edge->paths.size(); ++p)
            {
                if (p)
                    flags += '|';
                if (const Path* path = edge->paths[p])
                {
                    constrained |= !path->anchorFlags.empty();
                    flags += path->anchorFlags;
                }
            }
            if (constrained)
            {
                edgeNode->SetAttribute("phoenixPoints", flags.c_str());
                edgeNode->SetAttribute("phoenixGeometry", EdgeWriter::writeEdge(*edge).c_str());
            }

            edges->InsertEndChild(edgeNode);
            for (const std::string& record : cubicRecords)
            {
                XMLElement* cubicNode = doc->NewElement("Edge");
                cubicNode->SetAttribute("cubics", record.c_str());
                edges->InsertEndChild(cubicNode);
            }
        }
        while (cubics && cubic < shape.cubicEdges.size())
            appendRawXml(shape.cubicEdges[cubic++].second, edges);
        node->InsertEndChild(edges);
    }

    writeElementKept(shape, node);
    parent->InsertEndChild(node);
}

void XFLWriter::writeSymbolInstance(const SymbolInstance& instance, XMLElement* parent)
{
    XMLDocument* doc = parent->GetDocument();
    XMLElement* node = doc->NewElement("DOMSymbolInstance");
    PresentScope present(node, instance.presentAttributes);

    setString(node, "libraryItemName", instance.libraryItemName);
    setString(node, "name", instance.name);
    setInt(node, "firstFrame", instance.firstFrame, 0);
    setInt(node, "lastFrame", instance.lastFrame, -1);
    if (instance.blendMode != "normal")
        setString(node, "blendMode", instance.blendMode);

    // A movie clip goes without a type, as FLA files store it.
    if (!instance.otherSymbolType.empty())
        node->SetAttribute("symbolType", instance.otherSymbolType.c_str());
    else if (instance.symbolType != SymbolType::MovieClip || wasPresent(node, "symbolType"))
        node->SetAttribute("symbolType", symbolTypeName(instance.symbolType));
    // The FLA's name for it is loop, and FLA files carry it on every graphic
    // instance: an instance without one is not read the same way.
    if (instance.symbolType == SymbolType::Graphic && instance.otherSymbolType.empty())
        node->SetAttribute("loop", loopTypeName(instance.loopType));

    writeElementCommon(instance, node);
    // The 3D center point moved with the instance.
    writeKept(node, instance.keptAttributes());

    const ColorTransform& color = instance.colorTransform;
    const bool hasTintColor =
        color.tintColor[0] != 0 || color.tintColor[1] != 0 || color.tintColor[2] != 0;

    if (!color.isIdentity() || hasTintColor || instance.keepColor)
    {
        XMLElement* wrapper = doc->NewElement("color");
        XMLElement* colorNode = doc->NewElement("Color");

        setDouble(colorNode, "tintMultiplier", color.tintMultiplier, 0.0);
        setDouble(colorNode, "alphaMultiplier", color.alphaMultiplier, 1.0);
        setDouble(colorNode, "redMultiplier", color.redMultiplier, 1.0);
        setDouble(colorNode, "greenMultiplier", color.greenMultiplier, 1.0);
        setDouble(colorNode, "blueMultiplier", color.blueMultiplier, 1.0);
        setInt(colorNode, "alphaOffset", color.alphaOffset, 0);
        setInt(colorNode, "redOffset", color.redOffset, 0);
        setInt(colorNode, "greenOffset", color.greenOffset, 0);
        setInt(colorNode, "blueOffset", color.blueOffset, 0);
        setDouble(colorNode, "brightness", color.brightness, 0.0);
        setColor(colorNode, "tintColor", nullptr, color.tintColor);

        wrapper->InsertEndChild(colorNode);
        node->InsertEndChild(wrapper);
    }

    if (!instance.filters.empty() || !instance.extraFilters.empty())
    {
        XMLElement* filters = doc->NewElement("filters");
        for (const Filter& filter : instance.filters)
        {
            XMLElement* filterNode = doc->NewElement(filter.elementName());
            PresentScope filterPresent(filterNode, filter.presentAttributes);
            setBool(filterNode, "enabled", filter.enabled, true);
            switch (filter.type)
            {
            case Filter::Type::Blur:
                setDouble(filterNode, "blurX", filter.blurX, 5.0);
                setDouble(filterNode, "blurY", filter.blurY, 5.0);
                setInt(filterNode, "quality", filter.quality, 1);
                break;
            case Filter::Type::DropShadow:
            case Filter::Type::Glow:
            case Filter::Type::GradientGlow:
                setDouble(filterNode, "blurX", filter.blurX, 5.0);
                setDouble(filterNode, "blurY", filter.blurY, 5.0);
                setInt(filterNode, "quality", filter.quality, 1);
                if (filter.type != Filter::Type::Glow)
                {
                    setDouble(filterNode, "angle", filter.angle, 45.0);
                    setDouble(filterNode, "distance", filter.distance, 5.0);
                }
                setDouble(filterNode, "strength", filter.strength, 1.0);
                if (filter.type != Filter::Type::GradientGlow)
                    setColor(filterNode, "color", "alpha", filter.color, true);
                setBool(filterNode, "inner", filter.inner, false);
                setBool(filterNode, "knockout", filter.knockout, false);
                setBool(filterNode, "hideObject", filter.hideObject, false);
                break;
            case Filter::Type::Bevel:
            case Filter::Type::GradientBevel:
                setDouble(filterNode, "blurX", filter.blurX, 5.0);
                setDouble(filterNode, "blurY", filter.blurY, 5.0);
                setInt(filterNode, "quality", filter.quality, 1);
                setDouble(filterNode, "angle", filter.angle, 45.0);
                setDouble(filterNode, "distance", filter.distance, 5.0);
                setDouble(filterNode, "strength", filter.strength, 1.0);
                if (filter.type == Filter::Type::Bevel)
                {
                    setColor(filterNode, "highlightColor", "highlightAlpha", filter.highlightColor, true);
                    setColor(filterNode, "shadowColor", "shadowAlpha", filter.shadowColor, true);
                }
                setString(filterNode, "type", filter.bevelType);
                setBool(filterNode, "knockout", filter.knockout, false);
                break;
            case Filter::Type::AdjustColor:
                setDouble(filterNode, "brightness", filter.brightness, 0.0);
                setDouble(filterNode, "contrast", filter.contrast, 0.0);
                setDouble(filterNode, "saturation", filter.saturation, 0.0);
                setDouble(filterNode, "hue", filter.hue, 0.0);
                break;
            // Phoenix's own: on an Adjust Color and a Blur that change
            // nothing in other FLA editors.
            case Filter::Type::ColorMatrix:
                filterNode->SetAttribute("phoenixColorMatrix", joinNumbers(filter.matrix).c_str());
                break;
            case Filter::Type::Convolution:
            {
                filterNode->SetAttribute("blurX", 0);
                filterNode->SetAttribute("blurY", 0);
                filterNode->SetAttribute("phoenixConvolution", joinNumbers(filter.matrix).c_str());
                filterNode->SetAttribute("phoenixMatrixX", filter.matrixX);
                filterNode->SetAttribute("phoenixMatrixY", filter.matrixY);
                setDouble(filterNode, "phoenixDivisor", filter.divisor, 1.0);
                setDouble(filterNode, "phoenixBias", filter.bias, 0.0);
                setBool(filterNode, "phoenixPreserveAlpha", filter.preserveAlpha, true);
                setBool(filterNode, "phoenixClamp", filter.clamp, true);
                if (!filter.clamp)
                {
                    setColor(filterNode, "phoenixEdgeColor", nullptr, filter.color, true);
                    filterNode->SetAttribute("phoenixEdgeAlpha", formatDouble(filter.color[3] / 255.0).c_str());
                }
                break;
            }
            }
            for (const GradientEntry& entry : filter.entries)
            {
                XMLElement* entryNode = doc->NewElement("GradientEntry");
                setColor(entryNode, "color", "alpha", entry.color, true);
                entryNode->SetAttribute("ratio", formatDouble(entry.ratio).c_str());
                filterNode->InsertEndChild(entryNode);
            }
            writeKept(filterNode, filter.extraAttributes);
            filters->InsertEndChild(filterNode);
        }
        for (const std::string& xml : instance.extraFilters)
            appendRawXml(xml, filters);
        node->InsertEndChild(filters);
    }

    for (const std::string& xml : instance.extraChildren)
        appendRawXml(xml, node);

    parent->InsertEndChild(node);
}

void XFLWriter::writeGroup(const Group& group, XMLElement* parent)
{
    XMLDocument* doc = parent->GetDocument();
    XMLElement* node = doc->NewElement("DOMGroup");
    PresentScope present(node, group.presentAttributes);

    writeElementCommon(group, node);

    XMLElement* members = doc->NewElement("members");
    for (const Element* member : group.members)
    {
        if (member)
            writeElement(*member, members);
    }
    node->InsertEndChild(members);

    writeElementKept(group, node);
    parent->InsertEndChild(node);
}

void XFLWriter::writeBitmapInstance(const BitmapInstance& instance, XMLElement* parent)
{
    XMLDocument* doc = parent->GetDocument();
    XMLElement* node = doc->NewElement("DOMBitmapInstance");
    PresentScope present(node, instance.presentAttributes);

    setString(node, "libraryItemName", instance.libraryItemName);
    writeElementCommon(instance, node);
    writeElementKept(instance, node);

    parent->InsertEndChild(node);
}

void XFLWriter::writeVideoInstance(const VideoInstance& instance, XMLElement* parent)
{
    XMLDocument* doc = parent->GetDocument();
    XMLElement* node = doc->NewElement("DOMVideoInstance");
    PresentScope present(node, instance.presentAttributes);

    setString(node, "libraryItemName", instance.libraryItemName);
    setInt(node, "frameRight", instance.frameRight, 0);
    setInt(node, "frameBottom", instance.frameBottom, 0);
    writeElementCommon(instance, node);
    writeElementKept(instance, node);

    parent->InsertEndChild(node);
}

void XFLWriter::writeStaticText(const StaticText& text, XMLElement* parent)
{
    XMLDocument* doc = parent->GetDocument();
    const char* tag = "DOMStaticText";
    if (text.textType == StaticText::TextType::Dynamic)
        tag = "DOMDynamicText";
    else if (text.textType == StaticText::TextType::Input)
        tag = "DOMInputText";
    XMLElement* node = doc->NewElement(tag);
    PresentScope present(node, text.presentAttributes);

    setDouble(node, "left", text.left, 0.0);
    setDouble(node, "top", text.top, 0.0);
    setDouble(node, "width", text.width, 0.0);
    setDouble(node, "height", text.height, 0.0);
    setBool(node, "autoExpand", text.autoExpand, false);
    setString(node, "instanceName", text.instanceName);
    setString(node, "lineType", text.lineType);

    writeElementCommon(text, node);

    if (!text.runs.empty())
    {
        XMLElement* runs = doc->NewElement("textRuns");
        for (const TextRun& run : text.runs)
        {
            XMLElement* runNode = doc->NewElement("DOMTextRun");

            XMLElement* characters = doc->NewElement("characters");
            characters->SetText(run.text.c_str());
            runNode->InsertEndChild(characters);

            XMLElement* attrs = doc->NewElement("textAttrs");
            XMLElement* attrNode = doc->NewElement("DOMTextAttrs");
            PresentScope runPresent(attrNode, run.presentAttributes);
            if (run.alignment != TextRun::Alignment::Left || wasPresent(attrNode, "alignment"))
                attrNode->SetAttribute("alignment", alignmentName(run.alignment));
            // FLA files carry aliasText on every run.
            attrNode->SetAttribute("aliasText", run.aliasText ? "true" : "false");
            setBool(attrNode, "autoKern", run.autoKern, true);
            setDouble(attrNode, "letterSpacing", run.letterSpacing, 0.0);
            setDouble(attrNode, "lineHeight", run.lineHeight, 0.0);
            setDouble(attrNode, "size", run.size, 0.0);
            setDouble(attrNode, "bitmapSize", run.bitmapSize, 0.0);
            setString(attrNode, "face", run.face);
            setColor(attrNode, "fillColor", nullptr, run.fillColor);
            writeKept(attrNode, run.extraAttributes);
            attrs->InsertEndChild(attrNode);
            runNode->InsertEndChild(attrs);

            runs->InsertEndChild(runNode);
        }
        node->InsertEndChild(runs);
    }

    writeElementKept(text, node);
    parent->InsertEndChild(node);
}

void XFLWriter::writeRectanglePrimitive(const RectanglePrimitive& rectangle, XMLElement* parent)
{
    XMLDocument* doc = parent->GetDocument();
    XMLElement* node = doc->NewElement("DOMRectangleObject");
    PresentScope present(node, rectangle.presentAttributes);

    setDouble(node, "x", rectangle.rect.topLeft.x, 0.0);
    setDouble(node, "y", rectangle.rect.topLeft.y, 0.0);
    setDouble(node, "objectWidth", rectangle.rect.width(), 0.0);
    setDouble(node, "objectHeight", rectangle.rect.height(), 0.0);
    setDouble(node, "topLeftRadius", rectangle.topLeftRadius, 0.0);
    setDouble(node, "topRightRadius", rectangle.topRightRadius, 0.0);
    setDouble(node, "bottomLeftRadius", rectangle.bottomLeftRadius, 0.0);
    setDouble(node, "bottomRightRadius", rectangle.bottomRightRadius, 0.0);

    writeElementCommon(rectangle, node);

    if (rectangle.fillStyle)
    {
        XMLElement* fill = doc->NewElement("fill");
        writeFillStyle(*rectangle.fillStyle, fill);
        node->InsertEndChild(fill);
    }

    if (rectangle.strokeStyle)
    {
        XMLElement* stroke = doc->NewElement("stroke");
        writeStrokeStyle(*rectangle.strokeStyle, stroke);
        node->InsertEndChild(stroke);
    }

    writeElementKept(rectangle, node);
    parent->InsertEndChild(node);
}

void XFLWriter::writeOvalPrimitive(const OvalPrimitive& oval, XMLElement* parent)
{
    XMLDocument* doc = parent->GetDocument();
    XMLElement* node = doc->NewElement("DOMOvalObject");
    PresentScope present(node, oval.presentAttributes);

    setDouble(node, "x", oval.rect.topLeft.x, 0.0);
    setDouble(node, "y", oval.rect.topLeft.y, 0.0);
    setDouble(node, "objectWidth", oval.rect.width(), 0.0);
    setDouble(node, "objectHeight", oval.rect.height(), 0.0);
    setDouble(node, "startAngle", oval.startAngle, 0.0);
    setDouble(node, "endAngle", oval.endAngle, 0.0);
    setDouble(node, "innerRadius", oval.innerRadius, 0.0);

    writeElementCommon(oval, node);

    if (oval.fillStyle)
    {
        XMLElement* fill = doc->NewElement("fill");
        writeFillStyle(*oval.fillStyle, fill);
        node->InsertEndChild(fill);
    }

    if (oval.strokeStyle)
    {
        XMLElement* stroke = doc->NewElement("stroke");
        writeStrokeStyle(*oval.strokeStyle, stroke);
        node->InsertEndChild(stroke);
    }

    writeElementKept(oval, node);
    parent->InsertEndChild(node);
}

void XFLWriter::writeElement(const Element& element, XMLElement* parent)
{
    switch (element.elementType())
    {
    case Element::Type::Shape:
        writeShape(static_cast<const Shape&>(element), parent);
        break;
    case Element::Type::SymbolInstance:
        writeSymbolInstance(static_cast<const SymbolInstance&>(element), parent);
        break;
    case Element::Type::Group:
        writeGroup(static_cast<const Group&>(element), parent);
        break;
    case Element::Type::StaticText:
        writeStaticText(static_cast<const StaticText&>(element), parent);
        break;
    case Element::Type::BitmapInstance:
        writeBitmapInstance(static_cast<const BitmapInstance&>(element), parent);
        break;
    case Element::Type::Rectangle:
        writeRectanglePrimitive(static_cast<const RectanglePrimitive&>(element), parent);
        break;
    case Element::Type::Oval:
        writeOvalPrimitive(static_cast<const OvalPrimitive&>(element), parent);
        break;
    case Element::Type::Raw:
        appendRawXml(static_cast<const RawElement&>(element).xml, parent);
        break;
    case Element::Type::Video:
        writeVideoInstance(static_cast<const VideoInstance&>(element), parent);
        break;
    }
}

void XFLWriter::writeMorphShape(const MorphShape& morphShape, XMLElement* parent)
{
    XMLDocument* doc = parent->GetDocument();
    XMLElement* node = doc->NewElement("MorphShape");

    XMLElement* segments = doc->NewElement("morphSegments");
    for (const MorphSegment* segment : morphShape.segments)
    {
        if (!segment)
            continue;

        XMLElement* segmentNode = doc->NewElement("MorphSegment");
        PresentScope present(segmentNode, segment->presentAttributes);
        segmentNode->SetAttribute("startPointA", formatMorphPoint(segment->startPointA).c_str());
        segmentNode->SetAttribute("startPointB", formatMorphPoint(segment->startPointB).c_str());
        setInt(segmentNode, "strokeIndex1", segment->strokeIndex1, 0);
        setInt(segmentNode, "strokeIndex2", segment->strokeIndex2, 0);
        setInt(segmentNode, "fillIndex1", segment->fillIndex1, 0);
        setInt(segmentNode, "fillIndex2", segment->fillIndex2, 0);

        for (const MorphCurves* curves : segment->curves)
        {
            if (!curves)
                continue;

            XMLElement* curvesNode = doc->NewElement("MorphCurves");
            curvesNode->SetAttribute("controlPointA", formatMorphPoint(curves->controlPointA).c_str());
            curvesNode->SetAttribute("anchorPointA", formatMorphPoint(curves->anchorPointA).c_str());
            curvesNode->SetAttribute("controlPointB", formatMorphPoint(curves->controlPointB).c_str());
            curvesNode->SetAttribute("anchorPointB", formatMorphPoint(curves->anchorPointB).c_str());
            if (curves->isLine)
                curvesNode->SetAttribute("isLine", "true");
            writeKept(curvesNode, curves->extraAttributes);
            segmentNode->InsertEndChild(curvesNode);
        }

        writeKept(segmentNode, segment->extraAttributes);
        segments->InsertEndChild(segmentNode);
    }
    node->InsertEndChild(segments);
    if (!morphShape.hintsXml.empty())
        appendRawXml(morphShape.hintsXml, node);

    parent->InsertEndChild(node);
}

void XFLWriter::writeFrame(const Frame& frame, XMLElement* parent)
{
    XMLDocument* doc = parent->GetDocument();
    XMLElement* node = doc->NewElement("DOMFrame");
    PresentScope present(node, frame.presentAttributes);

    node->SetAttribute("index", frame.index);
    setInt(node, "duration", frame.duration, 1);
    setString(node, "keyMode", frame.keyMode);
    setString(node, "name", frame.name);
    setString(node, "labelType", frame.labelType);

    if (frame.tweenType == TweenType::Motion)
        node->SetAttribute("tweenType", "motion");
    else if (frame.tweenType == TweenType::Shape)
        node->SetAttribute("tweenType", "shape");
    else if (!frame.otherTweenType.empty())
        node->SetAttribute("tweenType", frame.otherTweenType.c_str());
    setBool(node, "motionTweenSync", frame.motionTweenSync, false);
    setBool(node, "motionTweenSnap", frame.motionTWeenSnap, false);
    setBool(node, "hasCustomEase", frame.hasCustomEase, false);
    setString(node, "motionTweenRotate", frame.motionTweenRotate);
    setInt(node, "motionTweenRotateTimes", frame.motionTweenRotateTimes, 0);
    setInt(node, "acceleration", frame.acceleration, 0);

    // The eases: an Ease for all properties (its preset, or the Ease value
    // it repeats), the custom curve, and any kept for single properties.
    const bool customEase = frame.hasCustomEase && !frame.customEase.empty();
    const bool ease = !customEase && (frame.hasEase || !frame.easeMethod.empty() ||
        (frame.acceleration != 0 && frame.tweenType != TweenType::None));
    if (ease || customEase || !frame.otherEases.empty())
    {
        XMLElement* tweens = doc->NewElement("tweens");
        if (ease)
        {
            XMLElement* node = doc->NewElement("Ease");
            node->SetAttribute("target", "all");
            setString(node, "method", frame.easeMethod);
            setInt(node, "intensity", frame.acceleration, 0);
            tweens->InsertEndChild(node);
        }
        if (customEase)
        {
            XMLElement* node = doc->NewElement("CustomEase");
            node->SetAttribute("target", "all");
            setString(node, "name", frame.customEaseName);
            for (const Point& point : frame.customEase)
            {
                XMLElement* pointNode = doc->NewElement("Point");
                setDouble(pointNode, "x", point.x, 0.0);
                setDouble(pointNode, "y", point.y, 0.0);
                node->InsertEndChild(pointNode);
            }
            tweens->InsertEndChild(node);
        }
        for (const std::string& xml : frame.otherEases)
            appendRawXml(xml, tweens);
        node->InsertEndChild(tweens);
    }

    if (frame.actionScript)
    {
        XMLElement* actionScript = doc->NewElement("Actionscript");
        XMLElement* script = doc->NewElement("script");
        script->SetText(frame.actionScript->code.c_str());
        actionScript->InsertEndChild(script);
        node->InsertEndChild(actionScript);
    }

    if (frame.morphShape && frame.tweenType == TweenType::Shape)
        writeMorphShape(*frame.morphShape, node);

    // What the reader kept without modeling, back where it was.
    // An armature's pose (its IKTree and the matrices kept between frames)
    // follows the elements, as the FLA stores it; the rest goes before.
    writeKept(node, frame.extraAttributes);
    const auto afterElements = [](const std::string& xml) {
        const size_t at = xml.find('<');
        return at != std::string::npos &&
            (xml.compare(at, 7, "<IKTree") == 0 || xml.compare(at, 23, "<betweenFrameMatrixList") == 0);
    };
    for (const std::string& xml : frame.extraChildren)
    {
        if (!afterElements(xml))
            appendRawXml(xml, node);
    }

    XMLElement* elements = doc->NewElement("elements");
    for (const Element* element : frame.elements)
    {
        if (element)
            writeElement(*element, elements);
    }
    node->InsertEndChild(elements);
    for (const std::string& xml : frame.extraChildren)
    {
        if (afterElements(xml))
            appendRawXml(xml, node);
    }

    parent->InsertEndChild(node);
}

bool XFLWriter::appendRawXml(const std::string& xml, XMLElement* parent)
{
    if (xml.empty() || !parent)
        return false;
    XMLDocument fragment;
    if (fragment.Parse(xml.c_str(), xml.size()) != tinyxml2::XML_SUCCESS || !fragment.RootElement())
        return false;
    tinyxml2::XMLNode* copy = fragment.RootElement()->DeepClone(parent->GetDocument());
    if (!copy)
        return false;
    parent->InsertEndChild(copy);
    return true;
}

void XFLWriter::writeLayer(const Layer& layer, XMLElement* parent)
{
    XMLDocument* doc = parent->GetDocument();
    XMLElement* node = doc->NewElement("DOMLayer");
    PresentScope present(node, layer.presentAttributes);

    setString(node, "name", layer.name);
    // FLA files carry every layer's color, black included.
    setColor(node, "color", nullptr, layer.color, true);
    setString(node, "current", layer.current);

    if (layer.layerType != Layer::Type::Normal)
        node->SetAttribute("layerType", layerTypeName(layer.layerType));
    else if (!layer.otherLayerType.empty())
        node->SetAttribute("layerType", layer.otherLayerType.c_str());

    setInt(node, "parentLayerIndex", layer.parentLayerIndex, -1);
    setBool(node, "isSelected", layer.selected, false);
    setBool(node, "autoNamed", layer.autoNamed, true);
    setBool(node, "locked", layer.locked, false);
    setBool(node, "outline", layer.outline, false);
    setBool(node, "visible", layer.visible, true);
    writeKept(node, layer.extraAttributes);

    XMLElement* frames = doc->NewElement("frames");
    for (const Frame* frame : layer.frames)
    {
        if (!frame)
            continue;
        // A shape tween saves the morph its keyframes call for now.
        if (frame->tweenType == TweenType::Shape)
        {
            for (const Frame* end : layer.frames)
            {
                if (end && end->index == frame->index + frame->duration)
                    ensureMorph(const_cast<Frame&>(*frame), *end);
            }
        }
        writeFrame(*frame, frames);
    }
    node->InsertEndChild(frames);
    for (const std::string& xml : layer.extraChildren)
        appendRawXml(xml, node);

    parent->InsertEndChild(node);
}

void XFLWriter::writeTimeline(const Timeline& timeline, XMLElement* parent)
{
    XMLDocument* doc = parent->GetDocument();
    XMLElement* node = doc->NewElement("DOMTimeline");

    setString(node, "name", timeline.name);
    setBool(node, "layerDepthEnabled", timeline.layerDepthEnabled, false);
    writeKept(node, timeline.extraAttributes);
    if (!timeline.guidesX.empty() || !timeline.guidesY.empty())
    {
        // The FLA's own form: XML held in the attribute, a guideline per
        // guide, "v" for a vertical one at its x and "h" for a horizontal
        // one at its y.
        std::string guides = "<guidelines>";
        const auto add = [&guides](const char* direction, double position) {
            char number[64];
            std::snprintf(number, sizeof(number), "%.2f", position);
            std::string text = number;
            while (!text.empty() && text.back() == '0')
                text.pop_back();
            if (!text.empty() && text.back() == '.')
                text.pop_back();
            if (text == "-0")
                text = "0";
            guides += std::string("<guideline direction=\"") + direction + "\">" + text + "</guideline>";
        };
        for (double x : timeline.guidesX)
            add("v", x);
        for (double y : timeline.guidesY)
            add("h", y);
        guides += "</guidelines>";
        node->SetAttribute("guides", guides.c_str());
    }

    XMLElement* layers = doc->NewElement("layers");
    for (const Layer* layer : timeline.layers)
    {
        if (layer)
            writeLayer(*layer, layers);
    }
    node->InsertEndChild(layers);
    for (const std::string& xml : timeline.extraChildren)
        appendRawXml(xml, node);

    parent->InsertEndChild(node);
}

std::string XFLWriter::writeDocument(const Document& document)
{
    XMLDocument doc;
    doc.InsertEndChild(doc.NewDeclaration());

    XMLElement* root = doc.NewElement("DOMDocument");
    root->SetAttribute("xmlns", "http://ns.adobe.com/xfl/2008/");
    root->SetAttribute("xmlns:xsi", "http://www.w3.org/2001/XMLSchema-instance");
    PresentScope present(root, document.presentAttributes);

    setString(root, "filetypeGUID", document.filetypeGUID);
    setString(root, "fileGUID", document.fileGUID);
    setInt(root, "width", document.width, 550);
    setInt(root, "height", document.height, 400);
    setDouble(root, "frameRate", document.frameRate, 24.0);
    // The reference app refuses a document without an XFL version, so one
    // read from an older file or another format gets the version Phoenix
    // writes for a new document.
    setString(root, "currentTimeline", document.currentTimeline.empty() ? "1" : document.currentTimeline);
    setString(root, "xflVersion", document.xflVersion.empty() ? "23.0" : document.xflVersion);
    setString(root, "creatorInfo", document.creatorInfo.empty() ? "Phoenix" : document.creatorInfo);
    setString(root, "platform", document.platform);
    setString(root, "versionInfo", document.versionInfo);
    setInt(root, "majorVersion", document.majorVersion, 0);
    setInt(root, "buildNumber", document.buildNumber, 0);
    setDouble(root, "viewAngle3D", document.viewAngle3D, 0.0);
    setColor(root, "backgroundColor", "phoenixStageAlpha", document.backgroundColor);
    setColor(root, "gridColor", nullptr, document.gridColor);
    setInt(root, "gridSpacingX", document.gridSpacingX, 18);
    setInt(root, "gridSpacingY", document.gridSpacingY, 18);
    setBool(root, "objectsSnapTo", document.objectsSnapTo, true);
    setBool(root, "guidesSnapTo", document.guidesSnapTo, true);
    setBool(root, "guidesLocked", document.guidesLocked, false);
    setString(root, "phoenixDrawingGuides", document.drawingGuides);
    setString(root, "phoenixSymmetry", document.symmetry);
    setInt(root, "snapAlignBorderSpacing", document.snapAlignBorderSpacing, 18);
    setColor(root, "guidesColor", nullptr, document.guidesColor);
    setDouble(root, "vanishingPoint3DX", document.vanishingPoint3DX, 0.0);
    setDouble(root, "vanishingPoint3DY", document.vanishingPoint3DY, 0.0);
    setInt(root, "nextSceneIdentifier", document.nextSceneIdentifier, 0);
    setBool(root, "playOptionsPlayLoop", document.playOptionsPlayLoop, true);
    setBool(root, "playOptionsPlayPages", document.playOptionsPlayPages, true);
    setBool(root, "playOptionsPlayFrameActions", document.playOptionsPlayFrameActions, true);
    writeKept(root, document.extraAttributes);

    if (!document.folders.empty())
    {
        XMLElement* folders = doc.NewElement("folders");
        for (const Folder* folder : document.folders)
        {
            if (!folder)
                continue;
            XMLElement* node = doc.NewElement("DOMFolderItem");
            PresentScope folderPresent(node, folder->presentAttributes);
            setString(node, "name", folder->name);
            setString(node, "itemID", folder->itemId);
            setBool(node, "isExpanded", folder->isExpanded, false);
            writeKept(node, folder->extraAttributes);
            folders->InsertEndChild(node);
        }
        root->InsertEndChild(folders);
    }

    // Font items go between the folders and the media, where FLA files put
    // them.
    const auto isFonts = [](const std::string& xml) {
        const size_t start = xml.find_first_not_of(" \t\r\n");
        return start != std::string::npos && xml.compare(start, 6, "<fonts") == 0;
    };
    for (const Document::RawSection& section : document.extraSections)
    {
        if (isFonts(section.xml))
            appendRawXml(section.xml, root);
    }

    if (!document.resources.empty() || !document.extraMedia.empty())
    {
        XMLElement* media = doc.NewElement("media");
        for (const Resource* resource : document.resources)
        {
            if (!resource || resource->resourceType() != Resource::Type::Bitmap)
            {
                if (resource)
                    note("non-bitmap library resource");
                continue;
            }

            const Bitmap* bitmap = static_cast<const Bitmap*>(resource);
            XMLElement* node = doc.NewElement("DOMBitmapItem");
            PresentScope bitmapPresent(node, bitmap->presentAttributes);
            setString(node, "name", bitmap->name);
            setString(node, "itemID", bitmap->itemId);
            setString(node, "sourceExternalFilepath", bitmap->sourceExternalFilepath);
            if (bitmap->sourceLastImported != 0)
                setString(node, "sourceLastImported", std::to_string(bitmap->sourceLastImported));
            setBool(node, "allowSmoothing", bitmap->allowSmoothing, false);
            setInt(node, "quality", bitmap->quality, 0);
            setString(node, "href", bitmap->href.empty() ? bitmap->href : fileSafeHref(bitmap->href));
            setString(node, "bitmapDataHRef", bitmap->bitmapDataHRef);
            setInt(node, "frameRight", bitmap->frameRight, 0);
            setInt(node, "frameBottom", bitmap->frameBottom, 0);
            writeKept(node, bitmap->extraAttributes);
            for (const std::string& xml : bitmap->extraChildren)
                appendRawXml(xml, node);
            media->InsertEndChild(node);
        }
        for (const std::string& xml : document.extraMedia)
            appendRawXml(xml, media);
        root->InsertEndChild(media);
    }

    if (document.symbolList && !document.symbolList->symbols.empty())
    {
        XMLElement* symbols = doc.NewElement("symbols");
        for (const Symbol* symbol : document.symbolList->symbols)
        {
            if (!symbol)
                continue;
            XMLElement* include = doc.NewElement("Include");
            include->SetAttribute("href", symbolHref(*symbol).c_str());
            writeKept(include, symbol->includeAttributes);
            symbols->InsertEndChild(include);
        }
        root->InsertEndChild(symbols);
    }

    for (const Document::RawSection& section : document.extraSections)
    {
        if (section.beforeTimelines && !isFonts(section.xml))
            appendRawXml(section.xml, root);
    }

    XMLElement* timelines = doc.NewElement("timelines");
    for (const Timeline* timeline : document.timelines)
    {
        if (timeline)
            writeTimeline(*timeline, timelines);
    }
    root->InsertEndChild(timelines);

    // Document metadata is read whole and written back as it was, in the
    // order FLA files store it. Anything that came without its text (a
    // document made here) is simply left out.
    const auto appendRaw = [&doc, root](const std::string& xml, XMLElement* under) {
        if (xml.empty())
            return false;
        XMLDocument fragment;
        if (fragment.Parse(xml.c_str(), xml.size()) != tinyxml2::XML_SUCCESS || !fragment.RootElement())
            return false;
        tinyxml2::XMLNode* copy = fragment.RootElement()->DeepClone(&doc);
        if (!copy)
            return false;
        (under ? under : root)->InsertEndChild(copy);
        return true;
    };
    if (document.printerSettings && !appendRaw(document.printerSettings->xml, nullptr))
        note("printer settings");
    if (document.publishHistory && !appendRaw(document.publishHistory->xml, nullptr))
        note("publish history");
    if (!document.swatchLists.empty())
    {
        XMLElement* lists = doc.NewElement("swatchLists");
        bool any = false;
        for (const SwatchList* list : document.swatchLists)
        {
            if (list && appendRaw(list->xml, lists))
                any = true;
            else
                note("swatch lists");
        }
        if (any)
            root->InsertEndChild(lists);
    }
    if (document.scriptList && !appendRaw(document.scriptList->xml, nullptr))
        note("document scripts");
    for (const Document::RawSection& section : document.extraSections)
    {
        if (!section.beforeTimelines)
            appendRawXml(section.xml, root);
    }

    doc.InsertEndChild(root);
    encodePendingTextures();
    return toText(doc);
}

std::string XFLWriter::writeSymbol(const Symbol& symbol)
{
    XMLDocument doc;
    doc.InsertEndChild(doc.NewDeclaration());

    XMLElement* root = doc.NewElement(symbol.itemElement.empty() ? "DOMSymbolItem" : symbol.itemElement.c_str());
    root->SetAttribute("xmlns", "http://ns.adobe.com/xfl/2008/");
    root->SetAttribute("xmlns:xsi", "http://www.w3.org/2001/XMLSchema-instance");
    PresentScope present(root, symbol.presentAttributes);

    setString(root, "name", symbol.name);
    setString(root, "itemID", symbol.itemId);
    setString(root, "lastModified", symbol.lastModified);
    if (!symbol.otherSymbolType.empty())
        root->SetAttribute("symbolType", symbol.otherSymbolType.c_str());
    else if (symbol.symbolType != SymbolType::MovieClip || wasPresent(root, "symbolType"))
        root->SetAttribute("symbolType", symbolTypeName(symbol.symbolType));
    writeKept(root, symbol.extraAttributes);
    if (symbol.scale9)
    {
        root->SetAttribute("scaleGridLeft", symbol.scaleGridLeft);
        root->SetAttribute("scaleGridTop", symbol.scaleGridTop);
        root->SetAttribute("scaleGridRight", symbol.scaleGridRight);
        root->SetAttribute("scaleGridBottom", symbol.scaleGridBottom);
    }

    // The reader expects a <timeline> wrapper holding DOMTimeline children.
    XMLElement* timeline = doc.NewElement("timeline");
    for (const Timeline* t : symbol.timelines)
    {
        if (t)
            writeTimeline(*t, timeline);
    }
    root->InsertEndChild(timeline);
    for (const std::string& xml : symbol.extraChildren)
        appendRawXml(xml, root);

    doc.InsertEndChild(root);
    encodePendingTextures();
    return toText(doc);
}

} // namespace fla
