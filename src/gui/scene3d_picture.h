#pragma once

#include "../edit/scene3d.h"

#include <QImage>

class QString;

/// Pictures of a document's painted 3D scenes, drawn by the graphics card
/// where there is one to use and by the processor otherwise.
namespace scene3d_picture {

/// Has models' textures read by Qt: JPEG and the rest beside PNG. Once, at
/// the start.
void readImages();

/// What draws \a scene, with every change to its strokes handed over. Never
/// null: the processor takes over from a graphics card that fails.
painted3d::Painter& painter(fla::scene3d::Scene& scene);

/// The scene as \a camera sees it, over nothing, or over \a paper.
QImage draw(fla::scene3d::Scene& scene, const painted3d::Pose& pose, const painted3d::Camera& camera, const painted3d::RenderSettings& air,
    const painted3d::PictureOptions& options, const painted3d::Color* paper = nullptr, painted3d::PictureStats* stats = nullptr);

} // namespace scene3d_picture
