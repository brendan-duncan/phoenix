#pragma once

#include <string>
#include <utility>
#include <vector>

namespace fla {

class Element;

enum class SymbolType
{
    MovieClip,
    Button,
    Graphic
};

enum class LoopType
{
    None,
    SingleFrame,
    Loop,
    PlayOnce,
    PingPong,
    /// The FLA's "loop reverse" and "play once reverse".
    LoopReverse,
    PlayOnceReverse
};

enum class TweenType
{
    None,
    Motion,
    Shape
};

class DOMElement
{
public:
    enum class DOMType
    {
        ActionScript,
        BitmapInstance,
        Bitmap,
        Document,
        Element,
        Resource,
        Edge,
        Path,
        PathSegment,
        FLADocument,
        Folder,
        Frame,
        Group,
        Layer,
        LinearGradient,
        OvalPrimitive,
        PrinterSettings,
        PublishHistory,
        RadialGradient,
        BitmapFill,
        RectanglePrimitive,
        ScriptList,
        Shape,
        SolidColor,
        StaticText,
        SolidStroke,
        DashedStroke,
        RaggedStroke,
        StippleStroke,
        HatchedStroke,
        DottedStroke,
        SwatchList,
        SolidSwatch,
        LinearGradientSwatch,
        RadialGradientSwatch,
        SymbolInstance,
        Symbol,
        SymbolList,
        Timeline,
        MorphShape,
        MorphSegment,
        MorphCurves,
        RawElement,
        PaintBrushStroke,
        VideoInstance,
    };

    bool visible = true;
    DOMElement* parent = nullptr;

    /// The element's attributes as read that Phoenix does not model (a
    /// symbol's linkage, a sound on a frame, a text field's isSelectable,
    /// whether a shape is selected...), written back as they came.
    std::vector<std::pair<std::string, std::string>> extraAttributes;

    /// The modeled attributes the file wrote. They are written back even at
    /// what Phoenix takes as their default, since FLA files leave out only
    /// the format's own defaults and carry some attributes always.
    std::vector<std::string> presentAttributes;

    /// Fields a .phx file had for this object that this Phoenix does not
    /// know, as they were encoded, written back on save so a newer Phoenix's
    /// data survives an older one (website/phx-format.html).
    std::string phxUnknown;

    DOMElement(DOMElement* parent)
        : parent(parent)
    {}

    virtual ~DOMElement() = default;

    virtual std::string domTypeName() const = 0;

    virtual DOMType domType() const = 0;

    bool isVisible() const
    {
        if (!visible)
            return false;
        if (parent)
            return parent->isVisible();
        return true;
    }

    bool isElementType() const
    {
        DOMType type = domType();
        return type == DOMType::BitmapInstance || type == DOMType::Shape || type == DOMType::Group ||
            type == DOMType::SymbolInstance || type == DOMType::OvalPrimitive ||
            type == DOMType::RectanglePrimitive || type == DOMType::StaticText || type == DOMType::RawElement ||
            type == DOMType::VideoInstance;
    }

    const Element* findParentElement() const;

    bool isFillStyleType() const
    {
        DOMType type = domType();
        return type == DOMType::SolidColor || type == DOMType::LinearGradient || type == DOMType::RadialGradient;
    }

    bool isStrokeStyleType() const
    {
        DOMType type = domType();
        return type == DOMType::SolidStroke || type == DOMType::DashedStroke || type == DOMType::RaggedStroke ||
            type == DOMType::StippleStroke || type == DOMType::DottedStroke || type == DOMType::HatchedStroke ||
            type == DOMType::PaintBrushStroke;
    }

    bool isSwatchType() const
    {
        DOMType type = domType();
        return type == DOMType::SolidSwatch || type == DOMType::LinearGradientSwatch || type == DOMType::RadialGradientSwatch;
    }

    bool isResource() const
    {
        DOMType type = domType();
        return type == DOMType::Bitmap || type == DOMType::Symbol;
    }

    template<typename T>
    const T* findAncestorOfType() const
    {
        const DOMElement* current = parent;
        while (current)
        {
            if (current->domType() == T::staticDomType())
            {
                return static_cast<const T*>(current);
            }
            current = current->parent;
        }
        return nullptr;
    }

    template<typename T>
    T* findAncestorOfType()
    {
        DOMElement* current = parent;
        while (current)
        {
            if (current->domType() == T::staticDomType())
            {
                return static_cast<T*>(current);
            }
            current = current->parent;
        }
        return nullptr;
    }
};

} // namespace fla
