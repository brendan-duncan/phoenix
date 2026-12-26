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

/// Goes up when pictures drawn before may be wrong: in a browser a graphics
/// card is there, or fails, some time after it was drawn with.
int epoch();

/// The scene as \a camera sees it, over nothing, or over \a paper. Null
/// when it can't be, or not yet: the widgets are then updated once it can.
QImage draw(fla::scene3d::Scene& scene, const painted3d::Pose& pose, const painted3d::Camera& camera, const painted3d::RenderSettings& air,
    const painted3d::PictureOptions& options, const painted3d::Color* paper = nullptr, painted3d::PictureStats* stats = nullptr);

} // namespace scene3d_picture
