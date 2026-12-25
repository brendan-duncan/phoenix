#pragma once

#include "../data/layer.h"
#include "../edit/adjustments.h"
#include "../edit/camera.h"
#include "../edit/color_art.h"
#include "../edit/frame_sound.h"
#include "../edit/layer_effects.h"
#include "../edit/review_notes.h"
#include "../edit/scene3d.h"

/// The role shown beside a layer's name. Several roles share a layer type
/// in the document, especially guides. A layer's name has no bearing on it.
enum class LayerRole
{
    Artwork, Folder, Camera, Adjustment, Matte, Effect, Notes, ColorArt,
    Mask, Masked, Guide, Guided, Sound, Labels, Scene3D
};

inline LayerRole layerRole(const fla::Layer& layer)
{
    using Type = fla::Layer::Type;
    if (layer.layerType == Type::Folder)
        return LayerRole::Folder;
    if (fla::camera::isCamera(layer) || fla::camera::isFileCamera(layer))
        return LayerRole::Camera;
    if (fla::compositing::isAdjustment(layer))
        return LayerRole::Adjustment;
    if (fla::compositing::matteOf(layer) != fla::compositing::Matte::None)
        return LayerRole::Matte;
    if (fla::effects::isEffect(layer))
        return LayerRole::Effect;
    if (fla::review::isNotesLayer(layer))
        return LayerRole::Notes;
    if (fla::scene3d::isScene(layer) && layer.layerType == Type::Normal)
        return LayerRole::Scene3D;
    if (layer.layerType == Type::Guide)
        return LayerRole::Guide;
    if (layer.layerType == Type::Mask)
        return LayerRole::Mask;
    if (layer.layerType == Type::Masked || (layer.parentLayer && layer.parentLayer->layerType == Type::Mask))
        return LayerRole::Masked;
    if (layer.parentLayer && layer.parentLayer->layerType == Type::Guide)
        return LayerRole::Guided;
    if (fla::colorart::isColorArt(layer))
        return LayerRole::ColorArt;

    // Dedicated sound and label tracks are regular layers. Stop at the
    // first drawing so artwork with a cue or a frame label keeps its icon.
    bool sound = false, labels = false;
    for (const fla::Frame* frame : layer.frames)
    {
        if (!frame)
            continue;
        if (!frame->elements.empty() || frame->actionScript)
            return LayerRole::Artwork;
        labels |= !frame->name.empty();
        if (!sound && !frame->extraAttributes.empty())
            sound = !fla::frame_sound::read(*frame).name.empty();
    }
    if (sound)
        return LayerRole::Sound;
    return labels ? LayerRole::Labels : LayerRole::Artwork;
}
