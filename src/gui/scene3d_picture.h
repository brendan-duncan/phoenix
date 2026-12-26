#pragma once

#include "../edit/scene3d.h"

#include <QColor>
#include <QImage>
#include <QPainterPath>

#include <memory>
#include <utility>
#include <vector>

class QPainter;
class QString;

namespace painted3d {
class CardPicture;
}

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

/// A picture to put on the stage: on the graphics card, or an image.
struct Shown
{
    QImage image;
    std::shared_ptr<painted3d::CardPicture> card;
    bool isNull() const { return !card && image.isNull(); }
    int width() const;
    int height() const;
};

/// Whether what is painted with \a painter now is drawn by the graphics card
/// that draws \a scene, so that its pictures can stay there.
bool onCard(const QPainter& painter, fla::scene3d::Scene& scene);
/// The scene as \a camera sees it, over nothing, left on the graphics card
/// with \a card.
Shown show(fla::scene3d::Scene& scene, const painted3d::Pose& pose, const painted3d::Camera& camera, const painted3d::RenderSettings& air,
    const painted3d::PictureOptions& options, bool card);
/// The lines along the edges of the scene's models, as \a camera sees them,
/// in its picture's pixels.
using Lines = std::vector<std::pair<QPainterPath, QColor>>;
Lines linesOf(const fla::Document& document, fla::scene3d::Scene& scene, const painted3d::Pose& pose, const painted3d::Camera& camera,
    const fla::scene3d::LineStyle& style, const painted3d::RenderSettings& settings);
/// Puts \a shown in \a rect.
void put(QPainter& painter, const QRectF& rect, const Shown& shown);

} // namespace scene3d_picture
