#include "layers_panel.h"
#include "layer_role.h"
#include "tool_icons.h"
#include "modal.h"
#include "../edit/depth_sort.h"
#include "../edit/motion_blur.h"
#include "../edit/adjustments.h"
#include "../edit/layer_effects.h"
#include "../edit/node_graph.h"
#include "node_graph_style.h"

#include "theme.h"

#include <QCheckBox>
#include <QColor>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDropEvent>
#include <QFormLayout>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include "hot_text.h"
#include "swatch_popup.h"
#include <cstdlib>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QFont>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHelpEvent>
#include <QRadialGradient>
#include <QStyledItemDelegate>
#include <QToolTip>
#include <QApplication>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPixmap>
#include <QSize>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QScrollBar>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>

namespace {

/// The layer a layer follows by layer parenting, from its first keyframe:
/// the frame names the parent by its rigging index.
const fla::Layer* parentLayerOf(const fla::Layer& layer)
{
    const fla::Timeline* timeline = dynamic_cast<const fla::Timeline*>(layer.parent);
    if (!timeline || layer.frames.empty() || !layer.frames.front())
        return nullptr;
    int rig = -1;
    for (const auto& attribute : layer.frames.front()->extraAttributes)
        if (attribute.first == "parentLayerIndex")
            rig = std::atoi(attribute.second.c_str());
    if (rig < 0)
        return nullptr;
    for (const fla::Layer* candidate : timeline->layers)
    {
        if (!candidate || candidate == &layer)
            continue;
        for (const auto& attribute : candidate->extraAttributes)
            if (attribute.first == "layerRiggingIndex" && std::atoi(attribute.second.c_str()) == rig)
                return candidate;
    }
    return nullptr;
}

} // namespace

namespace {

/// The layers list, with its viewport margins open to the panel: a bottom
/// margin lets it scroll as far as the frame grid does.
/// Where a dragged row was let go, relative to the row under it.
enum DropAt
{
    DropOnto,
    DropAbove,
    DropBelow,
    DropOnEmpty
};

class LayerTree : public QTreeWidget
{
public:
    using QTreeWidget::QTreeWidget;

    void setBottomMargin(int margin) { setViewportMargins(0, 0, 0, margin); }

    /// Drawn over the rows once they are painted.
    std::function<void(QPainter&)> overlay;

    /// Called with the row dragged, the row it was dropped at (null for
    /// empty space) and where on it (a DropAt). The list does
    /// not move the rows itself: the drop becomes an edit of the document,
    /// and the list is rebuilt from that.
    std::function<void(QTreeWidgetItem*, QTreeWidgetItem*, int)> dropped;

protected:
    void paintEvent(QPaintEvent* event) override
    {
        QTreeWidget::paintEvent(event);
        if (overlay)
        {
            QPainter painter(viewport());
            overlay(painter);
        }
    }

    void dropEvent(QDropEvent* event) override
    {
        QTreeWidgetItem* dragged = currentItem();
        QTreeWidgetItem* target = itemAt(event->position().toPoint());
        int position = DropOnEmpty;
        switch (dropIndicatorPosition())
        {
        case QAbstractItemView::OnItem: position = DropOnto; break;
        case QAbstractItemView::AboveItem: position = DropAbove; break;
        case QAbstractItemView::BelowItem: position = DropBelow; break;
        case QAbstractItemView::OnViewport: position = DropOnEmpty; break;
        }
        event->setDropAction(Qt::IgnoreAction);
        event->accept();
        if (dragged && dropped)
            dropped(dragged, target, position);
    }
};

/// The glyphs' ink, from the theme.
QColor ink()
{
    return theme::color("icon");
}

// Badges: small chips at the end of a layer's name, one for each effect the
// layer has on (motion blur, echo, a layer mode...), each with its tip.
const int kBadgeKinds = Qt::UserRole + 2;
const int kBadgeTips = Qt::UserRole + 3;
constexpr int kBadgeSize = 14;
constexpr int kBadgeGap = 3;

struct Badge
{
    QString kind;
    QString tip;
};

std::vector<Badge> badgesOf(const fla::Layer& layer, const fla::Timeline* timeline)
{
    std::vector<Badge> badges;
    if (layer.layerType == fla::Layer::Type::Folder)
        return badges;
    if (fla::frame_sound::sounds(layer))
    {
        const fla::frame_sound::LayerMix mix = fla::frame_sound::mixOf(layer);
        const QString volume = mix.volume == 100 ? QString() : QString(" at %1%").arg(mix.volume);
        badges.push_back(mix.muted ? Badge{"muted", "Sound muted here and in exports. Click to hear it, Alt-click to solo"}
            : layer.soundSolo      ? Badge{"solo", "Sound soloed" + volume + ": played alone while you work. Alt-click to end it"}
                                   : Badge{"sound", "Sound" + volume + ". Click to mute it, Alt-click to solo"});
    }
    if (fla::motionblur::on(layer))
        badges.push_back({"blur", "Motion blur: what moves fast on this layer smears along its path"});
    const fla::motionblur::LayerTime time = fla::motionblur::layerTimeOf(layer);
    if (time.any())
    {
        QStringList parts;
        if (time.echoes > 0)
            parts << QString("echo, %1 earlier pose%2 every %3 frame%4")
                         .arg(time.echoes)
                         .arg(time.echoes == 1 ? "" : "s")
                         .arg(time.interval)
                         .arg(time.interval == 1 ? "" : "s");
        if (time.posterize > 1)
            parts << QString("posterize time, each pose held %1 frames").arg(time.posterize);
        badges.push_back({"time", "Time: " + parts.join("; ") + ". Click to change it"});
    }
    const fla::compositing::LayerMode mode = fla::compositing::layerModeOf(layer);
    if (mode != fla::compositing::LayerMode::Normal)
    {
        const char* what = mode == fla::compositing::LayerMode::Stencil      ? "Stencil: what is under shows only where this has art"
                           : mode == fla::compositing::LayerMode::Silhouette ? "Silhouette: what is under is cut out where this has art"
                                                                             : "Preserve Transparency: drawn only over what is under";
        badges.push_back({"mode", QString("Layer mode, ") + what});
    }
    if (layer.layerType == fla::Layer::Type::Mask)
    {
        const fla::compositing::MaskEdge edge = fla::compositing::maskEdgeOf(layer);
        if (!edge.plain())
        {
            QStringList parts;
            if (edge.feather > 0.0)
                parts << QString("feathered %1 px").arg(edge.feather);
            if (edge.expand > 0.0)
                parts << QString("grown %1 px").arg(edge.expand);
            else if (edge.expand < 0.0)
                parts << QString("shrunk %1 px").arg(-edge.expand);
            if (edge.invert)
                parts << "inverted";
            badges.push_back({"edge", "Mask edge: " + parts.join(", ") + ". Click to change it"});
        }
    }
    if (fla::effects::isEffect(layer))
        badges.push_back({"effect", "Effect layer: a tone, highlight or glow over the layer below. Click for its settings"});
    if (timeline && fla::nodegraph::active(*timeline))
        if (const std::shared_ptr<const fla::nodegraph::Graph> graph = fla::nodegraph::of(*timeline))
            for (int id : graph->reaching())
            {
                const fla::nodegraph::Node* node = graph->node(id);
                if (node && node->type() == "layer" && node->applied.valueAt("layer", 0, std::string()) == layer.name)
                {
                    badges.push_back({"graph", "In the node graph: a Layer node takes this layer out of the stack"});
                    break;
                }
            }
    return badges;
}

/// Room kept in a name cell for its icon and the start of the name.
constexpr int kNameRoom = 72;

/// How far apart badges are in \a cell: side by side when they fit, or
/// overlapping like a fanned hand, the name keeping its room.
int badgeStep(const QRect& cell, int count)
{
    if (count <= 1)
        return kBadgeSize + kBadgeGap;
    const int room = cell.width() - kNameRoom - 4 - kBadgeSize;
    return std::clamp(room / (count - 1), 6, kBadgeSize + kBadgeGap);
}

/// Where each of \a count badges sits at the right end of a name cell.
std::vector<QRect> badgeRects(const QRect& cell, int count)
{
    std::vector<QRect> rects;
    const int step = badgeStep(cell, count);
    int right = cell.right() - 4;
    const int top = cell.top() + (cell.height() - kBadgeSize) / 2;
    for (int i = 0; i < count; ++i)
    {
        rects.insert(rects.begin(), QRect(right - kBadgeSize + 1, top, kBadgeSize, kBadgeSize));
        right -= step;
    }
    return rects;
}

void drawBadge(QPainter& painter, const QRectF& box, const QString& kind)
{
    static const std::map<QString, const char*> categories = {{"blur", "Blur"}, {"time", "Transition"},
        {"mode", "Combine"}, {"edge", "Input"}, {"effect", "Generate"}, {"graph", "Output"},
        {"sound", "Input"}, {"solo", "Transition"}};
    const auto found = categories.find(kind);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(Qt::NoPen);
    painter.setBrush(nodestyle::categoryColor(found == categories.end() ? "Utility" : found->second));
    painter.drawRoundedRect(box, 3.5, 3.5);
    const QColor white(255, 255, 255, 240);
    const QPointF c = box.center();
    const double u = box.width() / 14.0;
    const auto at = [&](double x, double y) { return QPointF(c.x() + x * u, c.y() + y * u); };
    QPen pen(white, 1.3 * u, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    if (kind == "blur")
    {
        // Speed lines behind a ball.
        painter.setPen(pen);
        painter.drawLine(at(-4.5, -2.5), at(-0.5, -2.5));
        painter.drawLine(at(-5.0, 0.0), at(-0.5, 0.0));
        painter.drawLine(at(-4.5, 2.5), at(-0.5, 2.5));
        painter.setPen(Qt::NoPen);
        painter.setBrush(white);
        painter.drawEllipse(at(2.3, 0.0), 2.6 * u, 2.6 * u);
    }
    else if (kind == "time")
    {
        // Poses one after another, fading.
        painter.setPen(Qt::NoPen);
        for (int i = 0; i < 3; ++i)
        {
            QColor faded = white;
            faded.setAlphaF(0.3 + 0.35 * i);
            painter.setBrush(faded);
            painter.drawEllipse(at(-3.2 + i * 3.2, 0.0), 2.2 * u, 2.2 * u);
        }
    }
    else if (kind == "sound" || kind == "solo" || kind == "muted")
    {
        // A speaker, with a wave or crossed out.
        painter.setPen(Qt::NoPen);
        painter.setBrush(white);
        painter.drawPolygon(QPolygonF({at(-5, -1.6), at(-3, -1.6), at(0, -4.4), at(0, 4.4), at(-3, 1.6), at(-5, 1.6)}));
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        if (kind == "muted")
        {
            painter.drawLine(at(2, -1.7), at(5, 1.7));
            painter.drawLine(at(5, -1.7), at(2, 1.7));
        }
        else
            painter.drawArc(QRectF(at(-1.5, -3.2), at(4.0, 3.2)), -55 * 16, 110 * 16);
    }
    else if (kind == "mode")
    {
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(QRectF(at(-4.0, -4.0), at(4.0, 4.0)));
        painter.setPen(Qt::NoPen);
        painter.setBrush(white);
        painter.drawRect(QRectF(at(-1.6, -1.6), at(1.6, 1.6)));
    }
    else if (kind == "edge")
    {
        // A soft-edged spot.
        QRadialGradient soft(c, 5.0 * u);
        soft.setColorAt(0.0, white);
        soft.setColorAt(0.45, white);
        soft.setColorAt(1.0, QColor(255, 255, 255, 0));
        painter.setPen(Qt::NoPen);
        painter.setBrush(soft);
        painter.drawEllipse(c, 5.0 * u, 5.0 * u);
    }
    else if (kind == "effect")
    {
        QPainterPath star;
        star.moveTo(at(0, -5));
        star.quadTo(at(0.6, -0.6), at(5, 0));
        star.quadTo(at(0.6, 0.6), at(0, 5));
        star.quadTo(at(-0.6, 0.6), at(-5, 0));
        star.quadTo(at(-0.6, -0.6), at(0, -5));
        painter.setPen(Qt::NoPen);
        painter.setBrush(white);
        painter.drawPath(star);
    }
    else if (kind == "graph")
    {
        // Two nodes, linked.
        painter.setPen(QPen(white, 1.1 * u));
        QPainterPath link(at(-1.5, -2.0));
        link.cubicTo(at(1.0, -2.0), at(-1.0, 2.0), at(1.5, 2.0));
        painter.drawPath(link);
        painter.setPen(Qt::NoPen);
        painter.setBrush(white);
        painter.drawRoundedRect(QRectF(at(-5.0, -3.6), at(-1.5, -0.4)), u, u);
        painter.drawRoundedRect(QRectF(at(1.5, 0.4), at(5.0, 3.6)), u, u);
    }
    painter.restore();
}

/// The name column: the name, cut short where it would run under the
/// layer's badges, and the badges.
class BadgeDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        const QStringList kinds = index.data(kBadgeKinds).toStringList();
        if (kinds.isEmpty())
        {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }
        QStyleOptionViewItem o(option);
        initStyleOption(&o, index);
        const QWidget* widget = option.widget;
        QStyle* style = widget ? widget->style() : QApplication::style();
        const QRect text = style->subElementRect(QStyle::SE_ItemViewItemText, &o, widget);
        const std::vector<QRect> rects = badgeRects(option.rect, static_cast<int>(kinds.size()));
        const int room = std::max(0, std::min(text.width(), rects.front().left() - 4 - text.left()));
        o.text = o.fontMetrics.elidedText(o.text, Qt::ElideRight, room);
        style->drawControl(QStyle::CE_ItemViewItem, &o, painter, widget);
        // Overlapping, each is edged so the one under it still reads.
        const bool overlapping = badgeStep(option.rect, static_cast<int>(kinds.size())) < kBadgeSize + kBadgeGap;
        for (int i = 0; i < kinds.size(); ++i)
        {
            const QRect& box = rects[static_cast<size_t>(i)];
            if (overlapping)
            {
                painter->save();
                painter->setRenderHint(QPainter::Antialiasing, true);
                painter->setPen(Qt::NoPen);
                painter->setBrush(QColor(0, 0, 0, 110));
                painter->drawRoundedRect(QRectF(box).adjusted(-1.2, -1.2, 1.2, 1.2), 4.5, 4.5);
                painter->restore();
            }
            drawBadge(*painter, box, kinds[i]);
        }
    }

    bool helpEvent(QHelpEvent* event, QAbstractItemView* view, const QStyleOptionViewItem& option,
        const QModelIndex& index) override
    {
        const QStringList kinds = index.data(kBadgeKinds).toStringList();
        const QStringList tips = index.data(kBadgeTips).toStringList();
        const std::vector<QRect> rects = badgeRects(option.rect, static_cast<int>(kinds.size()));
        // Overlapping, any of them tells of all of them.
        const bool overlapping = badgeStep(option.rect, static_cast<int>(kinds.size())) < kBadgeSize + kBadgeGap;
        for (int i = static_cast<int>(rects.size()) - 1; i >= 0 && i < tips.size(); --i)
            if (rects[static_cast<size_t>(i)].adjusted(-1, -1, 1, 1).contains(event->pos()))
            {
                const QRect area = overlapping ? rects.front().united(rects.back()) : rects[static_cast<size_t>(i)];
                QToolTip::showText(event->globalPos(), overlapping ? tips.join("\n") : tips[i], view, area);
                return true;
            }
        return QStyledItemDelegate::helpEvent(event, view, option, index);
    }
};

/// A drawn glyph, so the panel does not depend on an emoji font.
QIcon glyph(void (*draw)(QPainter&))
{
    QPixmap pixmap(16, 16);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    draw(painter);
    return QIcon(pixmap);
}

void drawEye(QPainter& painter)
{
    painter.setPen(QPen(ink(), 1.2));
    painter.setBrush(Qt::NoBrush);
    QPainterPath eye;
    eye.moveTo(2.0, 8.0);
    eye.quadTo(8.0, 1.5, 14.0, 8.0);
    eye.quadTo(8.0, 14.5, 2.0, 8.0);
    painter.drawPath(eye);
    painter.setBrush(ink());
    painter.drawEllipse(QPointF(8.0, 8.0), 2.2, 2.2);
}

void drawFadedEye(QPainter& painter)
{
    // A transparent layer: the eye, half there.
    painter.setOpacity(0.45);
    drawEye(painter);
    painter.setOpacity(1.0);
}

void drawHiddenCross(QPainter& painter)
{
    // A hidden layer is marked with a red cross in the eye column.
    painter.setPen(QPen(QColor(230, 70, 70), 2.0));
    painter.drawLine(QPointF(4.0, 4.0), QPointF(12.0, 12.0));
    painter.drawLine(QPointF(12.0, 4.0), QPointF(4.0, 12.0));
}

void drawUnlockedDot(QPainter& painter)
{
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(150, 150, 150));
    painter.drawEllipse(QPointF(8.0, 8.0), 1.8, 1.8);
}

void drawPadlock(QPainter& painter)
{
    painter.setPen(QPen(ink(), 1.4));
    painter.setBrush(Qt::NoBrush);
    QPainterPath shackle;
    shackle.moveTo(5.0, 8.0);
    shackle.lineTo(5.0, 5.5);
    shackle.quadTo(5.0, 2.5, 8.0, 2.5);
    shackle.quadTo(11.0, 2.5, 11.0, 5.5);
    shackle.lineTo(11.0, 8.0);
    painter.drawPath(shackle);
    painter.setBrush(ink());
    painter.drawRoundedRect(QRectF(3.5, 7.5, 9.0, 6.5), 1.0, 1.0);
}

void drawOutlineSquare(QPainter& painter)
{
    painter.setPen(QPen(ink(), 1.2));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(QRectF(3.5, 3.5, 9.0, 9.0));
}

void drawPencil(QPainter& painter)
{
    // The current-layer marker: a pencil leaning to the right.
    painter.setPen(QPen(ink(), 1.2));
    painter.setBrush(theme::withAlpha(ink(), 90));
    QPainterPath body;
    body.moveTo(3.0, 13.0);
    body.lineTo(4.0, 9.5);
    body.lineTo(10.5, 3.0);
    body.lineTo(13.0, 5.5);
    body.lineTo(6.5, 12.0);
    body.closeSubpath();
    painter.drawPath(body);
    painter.drawLine(QPointF(4.0, 9.5), QPointF(6.5, 12.0));
}

void drawLayerSheet(QPainter& painter)
{
    painter.setPen(QPen(ink(), 1.1));
    painter.setBrush(theme::withAlpha(ink(), 50));
    painter.drawRect(QRectF(3.5, 2.5, 9.0, 11.0));
    painter.setPen(QPen(ink(), 0.9));
    painter.drawLine(QPointF(5.5, 6.0), QPointF(10.5, 6.0));
    painter.drawLine(QPointF(5.5, 8.5), QPointF(10.5, 8.5));
    painter.drawLine(QPointF(5.5, 11.0), QPointF(8.5, 11.0));
}

void drawAdjustmentSheet(QPainter& painter)
{
    // An adjustment layer: a circle half filled, as for contrast.
    painter.setPen(QPen(ink(), 1.1));
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(QPointF(8.0, 8.0), 5.5, 5.5);
    QPainterPath half;
    half.moveTo(8.0, 2.5);
    half.arcTo(QRectF(2.5, 2.5, 11.0, 11.0), 90.0, 180.0);
    half.closeSubpath();
    painter.setBrush(ink());
    painter.drawPath(half);
}

void drawMattedSheet(QPainter& painter)
{
    // A layer shown through a track matte: the sheet with a window in it.
    painter.setPen(QPen(ink(), 1.1));
    QPainterPath sheet;
    sheet.addRect(QRectF(3.5, 2.5, 9.0, 11.0));
    QPainterPath window;
    window.addEllipse(QPointF(8.0, 8.0), 2.8, 2.8);
    painter.setBrush(theme::withAlpha(ink(), 110));
    painter.drawPath(sheet.subtracted(window));
}

void drawFilmCamera(QPainter& painter)
{
    // The Camera tool's two reels, with a solid body at timeline size.
    painter.setPen(QPen(ink(), 1.35));
    painter.drawEllipse(QPointF(4.4, 4.4), 2.05, 2.05);
    painter.drawEllipse(QPointF(9.6, 4.4), 2.05, 2.05);
    painter.setPen(Qt::NoPen);
    painter.setBrush(ink());
    painter.drawRoundedRect(QRectF(1, 7, 9.5, 6.5), 1.25, 1.25);
    painter.drawPolygon(QPolygonF{{11.5, 8.8}, {15, 7}, {15, 13.5}, {11.5, 11.7}});
}

void drawScene3D(QPainter& painter)
{
    // A box with a stroke of paint on its side.
    painter.setPen(QPen(ink(), 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPolygon(QPolygonF{{8, 1.5}, {14, 4.5}, {14, 11}, {8, 14.5}, {2, 11}, {2, 4.5}});
    painter.drawPolyline(QPolygonF{{2, 4.5}, {8, 7.7}, {14, 4.5}});
    painter.drawLine(QPointF(8, 7.7), QPointF(8, 14.5));
    painter.setPen(QPen(ink(), 2.4, Qt::SolidLine, Qt::RoundCap));
    painter.drawLine(QPointF(4.2, 8.6), QPointF(5.9, 10.4));
}

void drawMaskPair(QPainter& painter, bool masked)
{
    // Fill the mask itself on the parent, the visible area on a child.
    QPainterPath sheet, mask;
    sheet.addRect(QRectF(5.5, 5.5, 8, 8));
    mask.addEllipse(QPointF(6, 6), 4.5, 4.5);
    painter.setPen(QPen(ink(), 1.1));
    painter.drawPath(sheet);
    painter.drawPath(mask);
    painter.fillPath(masked ? sheet.intersected(mask) : mask, ink());
}

void drawGuided(QPainter& painter)
{
    painter.setPen(QPen(ink(), 1.3, Qt::DotLine, Qt::RoundCap));
    QPainterPath path(QPointF(2, 12));
    path.cubicTo(3, 2, 12, 1, 14, 9);
    painter.drawPath(path);
    painter.setPen(Qt::NoPen);
    painter.setBrush(ink());
    painter.drawEllipse(QPointF(8, 4.7), 2.6, 2.6);
}

void drawEffect(QPainter& painter)
{
    painter.setPen(Qt::NoPen);
    painter.setBrush(ink());
    const auto sparkle = [&](double x, double y, double r) {
        const double d = r * 0.28;
        painter.drawPolygon(QPolygonF{{x, y - r}, {x + d, y - d}, {x + r, y}, {x + d, y + d},
                                      {x, y + r}, {x - d, y + d}, {x - r, y}, {x - d, y - d}});
    };
    sparkle(6.5, 9, 6);
    sparkle(12, 4, 3.5);
}

void drawNotes(QPainter& painter)
{
    painter.setPen(QPen(ink(), 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(theme::withAlpha(ink(), 40));
    painter.drawPolygon(QPolygonF{{2, 2.5}, {14, 2.5}, {14, 11}, {8, 11}, {4, 14}, {4, 11}, {2, 11}});
    painter.drawLine(QPointF(5, 5.5), QPointF(11, 5.5));
    painter.drawLine(QPointF(5, 8), QPointF(9, 8));
}

void drawSound(QPainter& painter)
{
    painter.setPen(QPen(ink(), 1.5, Qt::SolidLine, Qt::RoundCap));
    const double heights[] = {1.5, 4, 6, 2, 4, 1};
    for (int i = 0; i < 6; ++i)
    {
        const double x = 2 + 2.4 * i;
        painter.drawLine(QPointF(x, 8 - heights[i]), QPointF(x, 8 + heights[i]));
    }
}

void drawLabels(QPainter& painter)
{
    painter.setPen(QPen(ink(), 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawLine(QPointF(3, 2), QPointF(3, 14));
    painter.setBrush(theme::withAlpha(ink(), 100));
    painter.drawPolygon(QPolygonF{{3, 2.5}, {13.5, 2.5}, {11, 6}, {13.5, 9.5}, {3, 9.5}});
}

void drawFolderClosed(QPainter& painter)
{
    painter.setPen(QPen(theme::color("folder"), 1.1));
    painter.setBrush(theme::withAlpha(theme::color("folder"), 120));
    QPainterPath folder;
    folder.moveTo(2.0, 4.5);
    folder.lineTo(6.0, 4.5);
    folder.lineTo(7.5, 6.0);
    folder.lineTo(14.0, 6.0);
    folder.lineTo(14.0, 13.0);
    folder.lineTo(2.0, 13.0);
    folder.closeSubpath();
    painter.drawPath(folder);
}

void drawFolderOpen(QPainter& painter)
{
    painter.setPen(QPen(theme::color("folder"), 1.1));
    painter.setBrush(theme::withAlpha(theme::color("folder"), 120));
    QPainterPath back;
    back.moveTo(2.0, 4.5);
    back.lineTo(6.0, 4.5);
    back.lineTo(7.5, 6.0);
    back.lineTo(13.0, 6.0);
    back.lineTo(13.0, 8.0);
    back.lineTo(2.0, 8.0);
    back.closeSubpath();
    painter.drawPath(back);
    QPainterPath front;
    front.moveTo(1.0, 8.0);
    front.lineTo(14.5, 8.0);
    front.lineTo(13.0, 13.0);
    front.lineTo(2.0, 13.0);
    front.closeSubpath();
    painter.drawPath(front);
}

void drawNewLayer(QPainter& painter)
{
    drawLayerSheet(painter);
    painter.setPen(QPen(QColor(120, 220, 120), 1.6));
    painter.drawLine(QPointF(12.0, 10.0), QPointF(12.0, 15.0));
    painter.drawLine(QPointF(9.5, 12.5), QPointF(14.5, 12.5));
}

void drawNewFolder(QPainter& painter)
{
    drawFolderClosed(painter);
    painter.setPen(QPen(QColor(120, 220, 120), 1.6));
    painter.drawLine(QPointF(12.0, 10.0), QPointF(12.0, 15.0));
    painter.drawLine(QPointF(9.5, 12.5), QPointF(14.5, 12.5));
}

void drawParentLink(QPainter& painter)
{
    // Two nodes joined: a parent and the layer that follows it.
    painter.setPen(QPen(ink(), 1.3));
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(QPointF(4.5, 4.5), 2.5, 2.5);
    painter.drawEllipse(QPointF(11.5, 11.5), 2.5, 2.5);
    painter.drawLine(QPointF(4.5, 7.0), QPointF(4.5, 11.5));
    painter.drawLine(QPointF(4.5, 11.5), QPointF(9.0, 11.5));
}

void drawTrash(QPainter& painter)
{
    painter.setPen(QPen(ink(), 1.2));
    painter.setBrush(Qt::NoBrush);
    painter.drawLine(QPointF(3.0, 4.5), QPointF(13.0, 4.5));
    painter.drawLine(QPointF(6.5, 2.5), QPointF(9.5, 2.5));
    painter.drawRect(QRectF(4.5, 4.5, 7.0, 9.0));
    painter.drawLine(QPointF(7.0, 7.0), QPointF(7.0, 11.5));
    painter.drawLine(QPointF(9.0, 7.0), QPointF(9.0, 11.5));
}

/// The layer's outline color: a filled square in the normal view, a hollow
/// one when the layer is in outline view.
QIcon swatchIcon(const uint8_t rgba[4], bool outline)
{
    QPixmap pixmap(16, 16);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    const QColor color(rgba[0], rgba[1], rgba[2]);
    painter.setPen(QPen(outline ? color : theme::withAlpha(ink(), 140), outline ? 1.6 : 1.0));
    painter.setBrush(outline ? QBrush(Qt::NoBrush) : QBrush(color));
    painter.drawRect(QRectF(3.5, 3.5, 9.0, 9.0));
    return QIcon(pixmap);
}

QToolButton* smallButton(QWidget* parent, const QIcon& icon, const QString& tip)
{
    QToolButton* button = new QToolButton(parent);
    button->setIcon(icon);
    button->setIconSize(QSize(16, 16));
    button->setAutoRaise(true);
    button->setToolTip(tip);
    button->setFixedSize(24, 22);
    return button;
}

} // namespace

QIcon layericons::visible()
{
    return glyph(drawEye);
}

QIcon layericons::hidden()
{
    return glyph(drawHiddenCross);
}

QIcon layericons::locked()
{
    return glyph(drawPadlock);
}

QIcon layericons::unlocked()
{
    return glyph(drawUnlockedDot);
}

LayersPanel::LayersPanel(QWidget *parent)
    : QWidget(parent)
    , _flaDocument(nullptr)
    , _folderIcon(glyph(drawFolderClosed))
    , _openFolderIcon(glyph(drawFolderOpen))
    , _visibleIcon(glyph(drawEye))
    , _hiddenIcon(glyph(drawHiddenCross))
    , _fadedIcon(glyph(drawFadedEye))
    , _unlockedIcon(glyph(drawUnlockedDot))
    , _lockedIcon(glyph(drawPadlock))
    , _pencilIcon(glyph(drawPencil))
{
    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // The header: the three column toggles, over their columns, that act on
    // every layer at once. Its height matches the timeline's ruler strip.
    QWidget* header = new QWidget(this);
    header->setAutoFillBackground(true);
    header->setFixedHeight(50);
    _header = header;
    // The buttons sit over their columns (see alignHeader).
    _allVisible = smallButton(header, _visibleIcon, "Show or hide all layers");
    _allLocked = smallButton(header, _lockedIcon, "Lock or unlock all layers");
    _allOutline = smallButton(header, glyph(drawOutlineSquare), "Show all layers as outlines");
    theme::themedIcon(_allVisible, []() { return glyph(drawEye); });
    theme::themedIcon(_allLocked, []() { return glyph(drawPadlock); });
    theme::themedIcon(_allOutline, []() { return glyph(drawOutlineSquare); });
    _parenting = smallButton(header, glyph(drawParentLink), "Show the parenting view: drag from a layer's handle to the layer it should follow");
    _parenting->setCheckable(true);
    theme::themedIcon(_parenting, []() { return glyph(drawParentLink); });
    layout->addWidget(header);
    connect(_parenting, &QToolButton::toggled, this, [this](bool on) {
        _treeWidget->setColumnHidden(ParentColumn, !on);
        _treeWidget->viewport()->update();
        QTimer::singleShot(0, this, [this]() { alignHeader(); });
    });

    connect(_allVisible, &QToolButton::clicked, this, [this]() {
        // Hide everything if anything shows, else show everything.
        bool anyVisible = false;
        for (const fla::Timeline* timeline : shownTimelines())
            for (const fla::Layer* layer : timeline->layers)
                anyVisible = anyVisible || (layer && layer->visible);
        for (fla::Timeline* timeline : shownTimelines())
            for (fla::Layer* layer : timeline->layers)
                if (layer)
                    layer->visible = !anyVisible;
        for (QTreeWidgetItemIterator it(_treeWidget); *it; ++it)
            refreshRow(*it);
        emit layersChanged();
    });
    connect(_allLocked, &QToolButton::clicked, this, [this]() {
        bool anyUnlocked = false;
        for (const fla::Timeline* timeline : shownTimelines())
            for (const fla::Layer* layer : timeline->layers)
                anyUnlocked = anyUnlocked || (layer && !layer->locked);
        for (fla::Timeline* timeline : shownTimelines())
            for (fla::Layer* layer : timeline->layers)
                if (layer)
                    layer->locked = anyUnlocked;
        for (QTreeWidgetItemIterator it(_treeWidget); *it; ++it)
            refreshRow(*it);
        emit layersChanged();
    });
    connect(_allOutline, &QToolButton::clicked, this, [this]() {
        bool anyFilled = false;
        for (const fla::Timeline* timeline : shownTimelines())
            for (const fla::Layer* layer : timeline->layers)
                anyFilled = anyFilled || (layer && !layer->outline);
        for (fla::Timeline* timeline : shownTimelines())
            for (fla::Layer* layer : timeline->layers)
                if (layer)
                    layer->outline = anyFilled;
        for (QTreeWidgetItemIterator it(_treeWidget); *it; ++it)
            refreshRow(*it);
        emit layersChanged();
    });

    _treeWidget = new LayerTree(this);
    _treeWidget->setHeaderHidden(true);
    _treeWidget->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    _treeWidget->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    _treeWidget->setIndentation(15);
    _treeWidget->setColumnCount(ColumnCount);
    _treeWidget->header()->setStretchLastSection(false);
    _treeWidget->header()->setSectionResizeMode(NameColumn, QHeaderView::Stretch);
    for (int column = CurrentColumn; column < ColumnCount; ++column)
    {
        _treeWidget->header()->setSectionResizeMode(column, QHeaderView::Fixed);
        _treeWidget->header()->resizeSection(column, column == CurrentColumn ? 20 : column == ParentColumn ? 32 : 24);
    }
    _treeWidget->header()->setHidden(true);
    _treeWidget->setItemDelegateForColumn(NameColumn, new BadgeDelegate(_treeWidget));
    _treeWidget->setSelectionMode(QAbstractItemView::ExtendedSelection);
    _treeWidget->viewport()->installEventFilter(this);
    _treeWidget->setEditTriggers(QAbstractItemView::NoEditTriggers);
    // Rows are dragged to reorder layers and to move them into and out of
    // folders, masks and guides; a right-click offers the layer commands.
    _treeWidget->setDragEnabled(true);
    _treeWidget->setAcceptDrops(true);
    _treeWidget->setDropIndicatorShown(true);
    _treeWidget->setDragDropMode(QAbstractItemView::InternalMove);
    _treeWidget->setColumnHidden(ParentColumn, true);
    static_cast<LayerTree*>(_treeWidget)->overlay = [this](QPainter& painter) { drawParenting(painter); };
    static_cast<LayerTree*>(_treeWidget)->dropped = [this](QTreeWidgetItem* dragged, QTreeWidgetItem* target, int position) {
        dropLayer(dragged, target, position);
    };
    _treeWidget->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(_treeWidget, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        if (QTreeWidgetItem* item = _treeWidget->itemAt(pos))
            showLayerMenu(item, _treeWidget->viewport()->mapToGlobal(pos));
    });
    layout->addWidget(_treeWidget, 1);

    // Under the list: New Layer, New Folder, Delete.
    QWidget* buttons = new QWidget(this);
    buttons->setAutoFillBackground(true);
    _buttonRow = buttons;
    buttons->setFixedHeight(26);
    QHBoxLayout* buttonLayout = new QHBoxLayout(buttons);
    buttonLayout->setContentsMargins(4, 2, 4, 2);
    buttonLayout->setSpacing(2);
    QToolButton* newLayer = smallButton(buttons, glyph(drawNewLayer), "New Layer");
    QToolButton* newFolder = smallButton(buttons, glyph(drawNewFolder), "New Folder");
    QToolButton* remove = smallButton(buttons, glyph(drawTrash), "Delete the current layer");
    newLayer->setObjectName("layerNew");
    newFolder->setObjectName("layerNewFolder");
    remove->setObjectName("layerDelete");
    theme::themedIcon(newLayer, []() { return glyph(drawNewLayer); });
    theme::themedIcon(newFolder, []() { return glyph(drawNewFolder); });
    theme::themedIcon(remove, []() { return glyph(drawTrash); });
    connect(newLayer, &QToolButton::clicked, this, [this]() { emit addLayerRequested(false); });
    connect(newFolder, &QToolButton::clicked, this, [this]() { emit addLayerRequested(true); });
    connect(remove, &QToolButton::clicked, this, [this]() { emit deleteLayerRequested(); });
    buttonLayout->addWidget(newLayer);
    buttonLayout->addWidget(newFolder);
    buttonLayout->addStretch();
    buttonLayout->addWidget(remove);
    layout->addWidget(buttons);

    connect(_treeWidget, &QTreeWidget::itemExpanded, this, &LayersPanel::onItemExpanded);
    connect(_treeWidget, &QTreeWidget::itemCollapsed, this, &LayersPanel::onItemCollapsed);
    connect(_treeWidget, &QTreeWidget::itemClicked, this, &LayersPanel::onItemClicked);
    connect(_treeWidget, &QTreeWidget::itemDoubleClicked, this, &LayersPanel::onItemDoubleClicked);
    connect(_treeWidget, &QTreeWidget::itemChanged, this, &LayersPanel::onItemChanged);
    connect(_treeWidget, &QTreeWidget::itemSelectionChanged, this, [this]() {
        // A rebuild ends with rowsChanged, which carries the selection.
        if (!_refreshing)
            emit rowSelectionChanged();
    });

    applyTheme();
    connect(theme::notifier(), &theme::Notifier::changed, this, [this]() {
        applyTheme();
        refresh();
    });
}

void LayersPanel::alignHeader()
{
    // Each header button over its column of toggles; the parenting button
    // over its column when shown, at the right edge when not.
    const int top = _header->height() - 24;
    // A row's icon sits at the left of its cell, past the item margin.
    const int iconCenter = _treeWidget->style()->pixelMetric(QStyle::PM_FocusFrameHMargin, nullptr, _treeWidget) + 1 + 8;
    const auto place = [this, top, iconCenter](QToolButton* button, int column) {
        const int x = _treeWidget->viewport()->mapTo(this, QPoint(_treeWidget->columnViewportPosition(column), 0)).x() - _header->x();
        const int center = column == ParentColumn ? _treeWidget->columnWidth(column) / 2 : iconCenter;
        button->move(x + center - button->width() / 2, top);
    };
    place(_allVisible, VisibleColumn);
    place(_allLocked, LockColumn);
    place(_allOutline, ColorColumn);
    if (_parenting->isChecked())
        place(_parenting, ParentColumn);
    else
        _parenting->move(_header->width() - _parenting->width() - 2, 2);
}

void LayersPanel::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    // Once the list has its new width.
    QTimer::singleShot(0, this, [this]() { alignHeader(); });
}

void LayersPanel::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    QTimer::singleShot(0, this, [this]() { alignHeader(); });
}

void LayersPanel::applyTheme()
{
    QPalette headerPalette = _header->palette();
    headerPalette.setColor(QPalette::Window, theme::color("panelHeader"));
    _header->setPalette(headerPalette);
    _buttonRow->setPalette(headerPalette);
    // Build each icon once per theme, shared by every row of that kind.
    _layerMarks = {
        {LayerRole::Artwork, {glyph(drawLayerSheet), {}}},
        {LayerRole::Camera, {glyph(drawFilmCamera), "Camera layer — press C to pan, zoom or rotate the shot"}},
        {LayerRole::Adjustment, {glyph(drawAdjustmentSheet), "Adjustment layer — applies effects to the layers below"}},
        {LayerRole::Matte, {glyph(drawMattedSheet), "Track matte — shown through the layer above"}},
        {LayerRole::Effect, {glyph(drawEffect), "Effect layer — adds tone, highlight or glow"}},
        {LayerRole::Notes, {glyph(drawNotes), "Review notes"}},
        {LayerRole::ColorArt, {ToolIcons::icon(ToolIcons::Tool::PaintBucket), "Color art layer"}},
        {LayerRole::Mask, {glyph([](QPainter& p) { drawMaskPair(p, false); }), "Mask layer — controls which parts of its children are visible"}},
        {LayerRole::Masked, {glyph([](QPainter& p) { drawMaskPair(p, true); }), "Masked layer"}},
        {LayerRole::Guide, {ToolIcons::icon(ToolIcons::Tool::DrawingGuides), "Guide layer"}},
        {LayerRole::Guided, {glyph(drawGuided), "Guided layer"}},
        {LayerRole::Sound, {glyph(drawSound), "Sound track"}},
        {LayerRole::Labels, {glyph(drawLabels), "Frame labels"}},
        {LayerRole::Scene3D, {glyph(drawScene3D), "3D scene — press C to move its camera, and paint it with Insert > 3D Scene > Paint"}},
    };
    _folderIcon = glyph(drawFolderClosed);
    _openFolderIcon = glyph(drawFolderOpen);
    _visibleIcon = glyph(drawEye);
    _hiddenIcon = glyph(drawHiddenCross);
    _fadedIcon = glyph(drawFadedEye);
    _unlockedIcon = glyph(drawUnlockedDot);
    _lockedIcon = glyph(drawPadlock);
    _pencilIcon = glyph(drawPencil);
}

void LayersPanel::setDocument(const fla::FLADocument* document)
{
    _flaDocument = document;
    _timeline = nullptr;
    _expanded.clear();
    refresh();
}

void LayersPanel::setTimeline(fla::Timeline* timeline)
{
    _timeline = timeline;
    refresh();
}

std::vector<fla::Timeline*> LayersPanel::shownTimelines() const
{
    std::vector<fla::Timeline*> timelines;
    if (_timeline)
    {
        timelines.push_back(_timeline);
        return timelines;
    }
    if (_flaDocument && _flaDocument->document)
    {
        if (fla::Timeline* scene = _flaDocument->document->currentScene())
            timelines.push_back(scene);
    }
    return timelines;
}

fla::Timeline* LayersPanel::timelineFor(const QTreeWidgetItem* item) const
{
    if (!item || !_flaDocument || !_flaDocument->document)
        return nullptr;
    const int timelineIndex = item->data(NameColumn, Qt::UserRole + 1).toInt();
    const std::vector<fla::Timeline*> timelines = shownTimelines();
    if (timelineIndex < 0 || timelineIndex >= static_cast<int>(timelines.size()))
        return nullptr;
    return timelines[timelineIndex];
}

fla::Layer* LayersPanel::layerFor(const QTreeWidgetItem* item) const
{
    fla::Timeline* timeline = timelineFor(item);
    if (!timeline)
        return nullptr;
    const int layerIndex = item->data(NameColumn, Qt::UserRole).toInt();
    if (layerIndex < 0 || layerIndex >= static_cast<int>(timeline->layers.size()))
        return nullptr;
    return timeline->layers[layerIndex];
}

QScrollBar* LayersPanel::verticalScrollBar() const
{
    return _treeWidget->verticalScrollBar();
}

int LayersPanel::rowsViewportHeight() const
{
    return _treeWidget->viewport()->height() + _bottomMargin;
}

void LayersPanel::setRowHeight(int height)
{
    if (height == _rowHeight)
        return;
    _rowHeight = height;
    refresh();
}

void LayersPanel::setBottomMargin(int margin)
{
    if (margin == _bottomMargin)
        return;
    _bottomMargin = margin;
    static_cast<LayerTree*>(_treeWidget)->setBottomMargin(margin);
}

std::vector<LayerRow> LayersPanel::visibleRows() const
{
    std::vector<LayerRow> rows;
    const std::vector<fla::Timeline*> timelines = shownTimelines();

    // Walk the tree in display order, going into a folder only when it is
    // open, which is what the list shows.
    std::function<void(QTreeWidgetItem*)> visit = [&](QTreeWidgetItem* item) {
        const int timelineIndex = item->data(NameColumn, Qt::UserRole + 1).toInt();
        const int layerIndex = item->data(NameColumn, Qt::UserRole).toInt();
        if (timelineIndex >= 0 && timelineIndex < static_cast<int>(timelines.size()))
        {
            const fla::Timeline* timeline = timelines[timelineIndex];
            if (layerIndex >= 0 && layerIndex < static_cast<int>(timeline->layers.size()))
                rows.push_back({timeline, layerIndex, timeline->layers[layerIndex], item->sizeHint(0).height(),
                    item->isSelected()});
        }
        if (!item->isExpanded())
            return;
        for (int i = 0; i < item->childCount(); ++i)
            visit(item->child(i));
    };
    for (int i = 0; i < _treeWidget->topLevelItemCount(); ++i)
        visit(_treeWidget->topLevelItem(i));
    return rows;
}

bool LayersPanel::currentLayer(fla::Timeline*& timeline, int& layerIndex) const
{
    for (fla::Timeline* candidate : shownTimelines())
    {
        for (size_t i = 0; i < candidate->layers.size(); ++i)
        {
            const fla::Layer* layer = candidate->layers[i];
            if (layer && layer->selected)
            {
                timeline = candidate;
                layerIndex = static_cast<int>(i);
                return true;
            }
        }
    }
    return false;
}

void LayersPanel::setCurrentLayer(const fla::Timeline* timeline, int layerIndex)
{
    const std::vector<fla::Timeline*> timelines = shownTimelines();
    int timelineIndex = -1;
    for (size_t i = 0; i < timelines.size(); ++i)
    {
        if (timelines[i] == timeline)
            timelineIndex = static_cast<int>(i);
    }
    if (timelineIndex < 0 || layerIndex < 0 || layerIndex >= static_cast<int>(timeline->layers.size()))
        return;

    fla::Timeline* target = timelines[timelineIndex];
    fla::Layer* layer = target->layers[layerIndex];
    if (!layer || layer->layerType == fla::Layer::Type::Folder)
        return;
    if (layer->selected)
        return;

    for (fla::Layer* other : target->layers)
    {
        if (other)
            other->selected = other == layer;
    }

    for (QTreeWidgetItemIterator it(_treeWidget); *it; ++it)
    {
        QTreeWidgetItem* item = *it;
        if (item->data(NameColumn, Qt::UserRole).toInt() == layerIndex &&
            item->data(NameColumn, Qt::UserRole + 1).toInt() == timelineIndex)
        {
            _treeWidget->setCurrentItem(item);
            break;
        }
    }
    markCurrent();

    emit currentLayerChanged(QString::fromStdString(target->name), layerIndex);
}

void LayersPanel::markCurrent()
{
    for (QTreeWidgetItemIterator it(_treeWidget); *it; ++it)
    {
        const fla::Layer* layer = layerFor(*it);
        (*it)->setIcon(CurrentColumn, layer && layer->selected ? _pencilIcon : QIcon());
    }
}

std::vector<int> LayersPanel::selectedLayers(fla::Timeline*& timeline) const
{
    std::vector<int> indices;
    timeline = nullptr;
    for (QTreeWidgetItem* item : _treeWidget->selectedItems())
    {
        fla::Timeline* of = timelineFor(item);
        if (!of || !layerFor(item) || (timeline && of != timeline))
            continue;
        timeline = of;
        indices.push_back(item->data(NameColumn, Qt::UserRole).toInt());
    }
    int current = 0;
    fla::Timeline* currentTimeline = nullptr;
    if (indices.empty() && currentLayer(currentTimeline, current))
    {
        timeline = currentTimeline;
        indices.push_back(current);
    }
    std::sort(indices.begin(), indices.end());
    return indices;
}

bool LayersPanel::toggleOf(const fla::Layer& layer, int column)
{
    return column == VisibleColumn ? layer.visible : column == LockColumn ? layer.locked : layer.outline;
}

void LayersPanel::setToggle(QTreeWidgetItem* item, int column, bool value)
{
    fla::Layer* layer = layerFor(item);
    fla::Timeline* timeline = timelineFor(item);
    if (!layer || !timeline || toggleOf(*layer, column) == value)
        return;
    const int layerIndex = item->data(NameColumn, Qt::UserRole).toInt();
    const QString timelineName = QString::fromStdString(timeline->name);
    if (column == VisibleColumn)
    {
        layer->visible = value;
        refreshRow(item);
        emit layerVisibilityChanged(timelineName, layerIndex, value);
        // A folder's eye shows or hides everything in it.
        if (layer->layerType == fla::Layer::Type::Folder)
        {
            for (int i = 0; i < static_cast<int>(timeline->layers.size()); ++i)
            {
                fla::Layer* inside = timeline->layers[static_cast<size_t>(i)];
                bool within = false;
                int guard = 0;
                for (const fla::Layer* up = inside ? inside->parentLayer : nullptr; up && !within && guard < 256;
                     up = up->parentLayer, ++guard)
                    within = up == layer;
                if (!within || inside->visible == value)
                    continue;
                inside->visible = value;
                emit layerVisibilityChanged(timelineName, i, value);
            }
            for (QTreeWidgetItemIterator it(_treeWidget); *it; ++it)
                refreshRow(*it);
        }
    }
    else if (column == LockColumn)
    {
        layer->locked = value;
        refreshRow(item);
        emit layerLockChanged(timelineName, layerIndex, value);
    }
    else
    {
        layer->outline = value;
        refreshRow(item);
        emit layersChanged();
    }
}

bool LayersPanel::eventFilter(QObject* watched, QEvent* event)
{
    if (watched != _treeWidget->viewport())
        return QWidget::eventFilter(watched, event);
    const auto* mouse = dynamic_cast<QMouseEvent*>(event);
    if (!mouse)
        return QWidget::eventFilter(watched, event);
    const QPoint at = mouse->position().toPoint();
    if (event->type() == QEvent::MouseButtonPress && mouse->button() == Qt::LeftButton)
    {
        QTreeWidgetItem* item = _treeWidget->itemAt(at);
        const int column = _treeWidget->columnAt(at.x());
        fla::Layer* layer = layerFor(item);
        if (layer && column == ParentColumn && layer->layerType != fla::Layer::Type::Folder)
        {
            // A drag from the handle to the layer to follow.
            _pressTaken = true;
            _parentDrag = item;
            _parentDragAt = at;
            _treeWidget->viewport()->update();
            return true;
        }
        // A badge clicked: the settings of its effect, where it has some.
        if (layer && column == NameColumn)
        {
            const QStringList kinds = item->data(NameColumn, kBadgeKinds).toStringList();
            QRect cell = _treeWidget->visualItemRect(item);
            cell.setLeft(_treeWidget->header()->sectionViewportPosition(NameColumn));
            cell.setWidth(_treeWidget->header()->sectionSize(NameColumn));
            const std::vector<QRect> rects = badgeRects(cell, static_cast<int>(kinds.size()));
            // The topmost first, where they overlap.
            for (int i = static_cast<int>(rects.size()) - 1; i >= 0; --i)
            {
                if (!rects[static_cast<size_t>(i)].adjusted(-1, -1, 1, 1).contains(at))
                    continue;
                const QString kind = kinds[i];
                if (kind == "sound" || kind == "solo" || kind == "muted")
                    emit compositingRequested(layer, mouse->modifiers() & Qt::AltModifier ? "sound:solo" : "sound:mute");
                else if (kind == "time")
                    emit compositingRequested(layer, "time");
                else if (kind == "edge")
                    emit compositingRequested(layer, "maskedge");
                else if (kind == "effect")
                    emit effectSettingsRequested(layer);
                else
                    break;
                _pressTaken = true;
                return true;
            }
        }
        if (!layer || (column != VisibleColumn && column != LockColumn && column != ColorColumn))
            return false;
        _pressTaken = true;
        fla::Timeline* timeline = timelineFor(item);
        if (column == VisibleColumn && (mouse->modifiers() & Qt::ShiftModifier))
        {
            // Shift on the eye: the layer shows faded, or in full again.
            layer->extraAttributes = fla::layers::withTransparency(*layer, fla::layers::transparencyOf(*layer) > 0 ? 0 : 50);
            layer->visible = true;
            refreshRow(item);
            emit layersChanged();
            return true;
        }
        if (mouse->modifiers() & Qt::AltModifier)
        {
            // Alt: every other layer, all one way. If any other is still
            // on, they all go off; otherwise they all come back.
            bool anyOn = false;
            for (const fla::Layer* other : timeline->layers)
                if (other && other != layer)
                    anyOn = anyOn || toggleOf(*other, column) == (column == VisibleColumn);
            const bool value = column == VisibleColumn ? !anyOn : anyOn;
            for (QTreeWidgetItemIterator it(_treeWidget); *it; ++it)
                if (layerFor(*it) && layerFor(*it) != layer && timelineFor(*it) == timeline)
                    setToggle(*it, column, value);
            emit layersChanged();
            return true;
        }
        _dragColumn = column;
        _dragY = at.y();
        _dragValue = !toggleOf(*layer, column);
        setToggle(item, column, _dragValue);
        return true;
    }
    if (event->type() == QEvent::MouseMove && _parentDrag)
    {
        _parentDragAt = at;
        _treeWidget->viewport()->update();
        return true;
    }
    if (event->type() == QEvent::MouseButtonRelease && _parentDrag)
    {
        QTreeWidgetItem* dragged = _parentDrag;
        _parentDrag = nullptr;
        _pressTaken = false;
        _treeWidget->viewport()->update();
        fla::Layer* layer = layerFor(dragged);
        fla::Timeline* timeline = timelineFor(dragged);
        QTreeWidgetItem* target = _treeWidget->itemAt(at);
        fla::Layer* parent = layerFor(target);
        if (!layer || !timeline || target == dragged)
            return true;
        if (!target)
        {
            // Let go below the rows: it follows nothing.
            if (parentLayerOf(*layer))
                emit parentLayerRequested(timeline, layer, nullptr);
            return true;
        }
        if (!parent || timelineFor(target) != timeline || parent->layerType == fla::Layer::Type::Folder ||
            parent->layerType == fla::Layer::Type::Guide)
            return true;
        // Not onto one that follows this one, which would go round in a circle.
        // A step limit too, as a damaged file can already hold a circle.
        int guard = 0;
        for (const fla::Layer* up = parent; up; up = parentLayerOf(*up))
            if (up == layer || ++guard > 256)
                return true;
        if (parentLayerOf(*layer) != parent)
            emit parentLayerRequested(timeline, layer, parent);
        return true;
    }
    if (_dragColumn >= 0 && (event->type() == QEvent::MouseMove || event->type() == QEvent::MouseButtonRelease))
    {
        // A fast drag can skip entire rows between pointer events. Walk
        // their visible rectangles, including a final jump on release.
        const int x = _treeWidget->columnViewportPosition(_dragColumn) + 4;
        const int last = std::max(0, _treeWidget->viewport()->height() - 1);
        const int end = std::clamp(at.y(), 0, last);
        const int step = end >= _dragY ? 1 : -1;
        for (int y = _dragY; step * (end - y) >= 0;)
        {
            QTreeWidgetItem* item = _treeWidget->itemAt(QPoint(x, y));
            if (!item)
            {
                if (step > 0)
                    break;
                --y;
                continue;
            }
            const QRect row = _treeWidget->visualItemRect(item);
            setToggle(item, _dragColumn, _dragValue);
            y = (step > 0 ? row.bottom() : row.top()) + step;
        }
        _dragY = end;
        if (event->type() == QEvent::MouseMove)
            return true;
    }
    if (event->type() == QEvent::MouseButtonRelease && _pressTaken)
    {
        _pressTaken = false;
        _dragColumn = -1;
        return true;
    }
    if (event->type() == QEvent::MouseButtonDblClick)
    {
        const int column = _treeWidget->columnAt(at.x());
        if (column == VisibleColumn || column == LockColumn || column == ColorColumn || column == ParentColumn)
            return true;
    }
    return false;
}

void LayersPanel::drawParenting(QPainter& painter)
{
    if (!_parenting || !_parenting->isChecked())
        return;
    painter.setRenderHint(QPainter::Antialiasing, true);
    const int columnX = _treeWidget->columnViewportPosition(ParentColumn);
    const int columnWidth = _treeWidget->columnWidth(ParentColumn);
    std::map<const fla::Layer*, QPoint> handles;
    for (QTreeWidgetItemIterator it(_treeWidget); *it; ++it)
    {
        const fla::Layer* layer = layerFor(*it);
        const QRect row = _treeWidget->visualItemRect(*it);
        if (!layer || row.isEmpty() || layer->layerType == fla::Layer::Type::Folder)
            continue;
        handles[layer] = QPoint(columnX + columnWidth / 2, row.center().y());
    }
    // A line from each layer round to the layer it follows, in the
    // parent's color, then the handles over them.
    int lane = 0;
    for (const auto& [layer, at] : handles)
    {
        const fla::Layer* parent = parentLayerOf(*layer);
        const auto to = parent ? handles.find(parent) : handles.end();
        if (to == handles.end())
            continue;
        const QColor color(parent->color[0], parent->color[1], parent->color[2]);
        const int out = at.x() + 5 + (lane++ % 3) * 3;
        painter.setPen(QPen(color, 1.6));
        painter.setBrush(Qt::NoBrush);
        QPainterPath path(at);
        path.lineTo(out, at.y());
        path.lineTo(out, to->second.y());
        path.lineTo(to->second);
        painter.drawPath(path);
    }
    for (const auto& [layer, at] : handles)
    {
        const QColor color(layer->color[0], layer->color[1], layer->color[2]);
        painter.setPen(QPen(theme::color("text"), 1.0));
        painter.setBrush(color);
        painter.drawEllipse(QPointF(at), 4.0, 4.0);
    }
    if (_parentDrag)
    {
        const auto from = handles.find(layerFor(_parentDrag));
        if (from != handles.end())
        {
            painter.setPen(QPen(theme::color("playhead"), 1.6, Qt::DashLine));
            painter.drawLine(from->second, _parentDragAt);
        }
    }
}

void LayersPanel::refreshRow(QTreeWidgetItem* item)
{
    const fla::Layer* layer = layerFor(item);
    if (!layer)
        return;
    if (layer->visible && fla::layers::transparencyOf(*layer) > 0)
        item->setIcon(VisibleColumn, _fadedIcon);
    else
        item->setIcon(VisibleColumn, layer->visible ? _visibleIcon : _hiddenIcon);
    item->setIcon(LockColumn, layer->locked ? _lockedIcon : _unlockedIcon);
    item->setIcon(ColorColumn, swatchIcon(layer->color, layer->outline));
    item->setIcon(CurrentColumn, layer->selected ? _pencilIcon : QIcon());
}

std::vector<LayersPanel::Built> LayersPanel::snapshot() const
{
    std::vector<Built> built;
    for (const fla::Timeline* timeline : shownTimelines())
    {
        for (const fla::Layer* layer : timeline->layers)
        {
            std::string badges;
            if (layer)
                for (const Badge& badge : badgesOf(*layer, timeline))
                    badges += badge.tip.toStdString() + "\n";
            built.push_back({layer, layer ? layer->name : std::string(), layer && layer->selected,
                layer ? layer->parentLayer : nullptr, layer ? layer->layerType : fla::Layer::Type::Normal,
                layer ? layerRole(*layer) : LayerRole::Artwork, badges});
        }
    }
    return built;
}

void LayersPanel::refreshIfStale()
{
    const std::vector<Built> now = snapshot();
    bool same = now.size() == _built.size();
    for (size_t i = 0; same && i < now.size(); ++i)
    {
        same = now[i].layer == _built[i].layer && now[i].name == _built[i].name &&
            now[i].selected == _built[i].selected && now[i].parent == _built[i].parent &&
            now[i].type == _built[i].type && now[i].role == _built[i].role && now[i].badges == _built[i].badges;
    }
    if (!same)
        refresh();
}

void LayersPanel::refresh()
{
    _refreshing = true;
    _treeWidget->clear();

    if (!_flaDocument || !_flaDocument->document)
    {
        _built.clear();
        _refreshing = false;
        emit rowsChanged();
        return;
    }

    _built = snapshot();
    size_t row = 0;
    int timelineIndex = 0;
    for (const fla::Timeline* timeline : shownTimelines())
    {
        QList<QTreeWidgetItem*> layerIndexMap;
        QTreeWidgetItem* currentItem = nullptr;

        for (const fla::Layer* layer : timeline->layers)
        {
            QString layerName = QString::fromStdString(layer->name);
            if (layerName.isEmpty())
            {
                if (layer->layerType == fla::Layer::Type::Folder)
                    layerName = QString("Folder %1").arg(layerIndexMap.size());
                else
                    layerName = QString("Layer %1").arg(layerIndexMap.size());
            }

            QTreeWidgetItem* item = new QTreeWidgetItem();
            const LayerRole role = _built[row++].role;
            const int height = _rowHeight + (role == LayerRole::Sound ? 10 : 0);
            // No icon or default delegate may raise a short row above its lane.
            for (int column = 0; column < ColumnCount; ++column)
                item->setSizeHint(column, QSize(column == NameColumn ? 100 : 20, height));
            item->setFlags(item->flags() | Qt::ItemIsEditable);

            layerIndexMap.push_back(item);

            item->setText(NameColumn, layerName);
            const bool folder = role == LayerRole::Folder;
            QStringList description;
            if (!folder)
            {
                const LayerMark& mark = _layerMarks.at(role);
                item->setIcon(NameColumn, mark.icon);
                if (!mark.tip.isEmpty())
                    description << mark.tip;
            }
            if (const fla::Layer* parent = parentLayerOf(*layer))
                description << QString("Follows %1").arg(QString::fromStdString(parent->name));
            item->setToolTip(NameColumn, description.join("\n"));
            QStringList kinds, tips;
            for (const Badge& badge : badgesOf(*layer, timeline))
            {
                kinds << badge.kind;
                tips << badge.tip;
            }
            item->setData(NameColumn, kBadgeKinds, kinds);
            item->setData(NameColumn, kBadgeTips, tips);
            item->setToolTip(VisibleColumn, "Show or hide the layer");
            item->setToolTip(LockColumn, "Lock or unlock the layer");
            item->setToolTip(ColorColumn, "Outline color; click to view the layer as outlines");
            item->setToolTip(CurrentColumn, "The current layer, where new drawings go");
            item->setToolTip(ParentColumn, "Drag to the layer this one should follow; let go below the layers for none");

            item->setData(NameColumn, Qt::UserRole, QVariant::fromValue(layerIndexMap.size() - 1));
            item->setData(NameColumn, Qt::UserRole + 1, timelineIndex);

            QTreeWidgetItem* parent = layer->parentLayerIndex == -1 ? nullptr
                : layerIndexMap.value(layer->parentLayerIndex, nullptr);
            if (parent)
                parent->addChild(item);
            else
                _treeWidget->addTopLevelItem(item);

            refreshRow(item);

            if (folder || layer->layerType == fla::Layer::Type::Mask || layer->layerType == fla::Layer::Type::Guide)
            {
                const auto known = _expanded.find(layer);
                const bool open = known == _expanded.end() ? folder : known->second;
                item->setExpanded(open);
                if (folder)
                    item->setIcon(NameColumn, open ? _openFolderIcon : _folderIcon);
            }

            if (layer->selected && !currentItem)
                currentItem = item;
        }

        if (currentItem)
            _treeWidget->setCurrentItem(currentItem);

        ++timelineIndex;
    }

    _refreshing = false;
    emit rowsChanged();
}

void LayersPanel::onItemExpanded(QTreeWidgetItem* item)
{
    if (const fla::Layer* layer = layerFor(item))
    {
        if (layer->layerType == fla::Layer::Type::Folder)
            item->setIcon(NameColumn, _openFolderIcon);
        _expanded[layer] = true;
    }
    if (!_refreshing)
        emit rowsChanged();
}

void LayersPanel::onItemCollapsed(QTreeWidgetItem* item)
{
    if (const fla::Layer* layer = layerFor(item))
    {
        if (layer->layerType == fla::Layer::Type::Folder)
            item->setIcon(NameColumn, _folderIcon);
        _expanded[layer] = false;
    }
    if (!_refreshing)
        emit rowsChanged();
}

void LayersPanel::onItemDoubleClicked(QTreeWidgetItem* item, int column)
{
    // Only the name is typed into; the other columns are toggles.
    if (column == NameColumn && layerFor(item))
        _treeWidget->editItem(item, NameColumn);
}

void LayersPanel::finishRename()
{
    // Enter can leave the delegate's commit queued. Focus loss commits the
    // text synchronously. Only deliver work posted to this panel, so the
    // rename below runs after the tree handler and before serialization.
    auto* edit = qobject_cast<QLineEdit*>(QApplication::focusWidget());
    if (edit && _treeWidget->isAncestorOf(edit))
        edit->clearFocus();
    QCoreApplication::sendPostedEvents(this, QEvent::MetaCall);
}

void LayersPanel::onItemChanged(QTreeWidgetItem* item, int column)
{
    if (_refreshing || column != NameColumn)
        return;
    fla::Timeline* timeline = timelineFor(item);
    const fla::Layer* layer = layerFor(item);
    if (!timeline || !layer)
        return;
    const QString name = item->text(NameColumn).trimmed();
    if (name.isEmpty() || name == QString::fromStdString(layer->name))
    {
        item->setText(NameColumn, QString::fromStdString(layer->name));
        return;
    }
    // After the tree is done with the item: the rename rebuilds the list,
    // which would delete the item while the tree is still in its handler.
    const int index = item->data(NameColumn, Qt::UserRole).toInt();
    QTimer::singleShot(0, this, [this, timeline, index, name]() { emit layerRenamed(timeline, index, name); });
}

void LayersPanel::onItemClicked(QTreeWidgetItem* item, int column)
{
    fla::Layer* layer = layerFor(item);
    fla::Timeline* timeline = timelineFor(item);
    if (!layer || !timeline)
        return;

    const int layerIndex = item->data(NameColumn, Qt::UserRole).toInt();
    const QString timelineName = QString::fromStdString(timeline->name);

    switch (column)
    {
    case VisibleColumn:
    case LockColumn:
    case ColorColumn:
    case ParentColumn:
        // The toggles act on the press (see eventFilter).
        break;

    default:
        // Clicking the name makes this the current layer, the one new drawings
        // go into. Only one layer in a timeline is current.
        if (layer->layerType == fla::Layer::Type::Folder)
            break;
        for (fla::Layer* other : timeline->layers)
        {
            if (other)
                other->selected = other == layer;
        }
        _treeWidget->setCurrentItem(item);
        markCurrent();
        _built = snapshot();
        emit currentLayerChanged(timelineName, layerIndex);
        break;
    }
}

fla::Layer* LayersPanel::layerAfterBlock(QTreeWidgetItem* item) const
{
    // The next row once the item's own rows are passed: its next sibling, or
    // its parent's, and so on up.
    for (QTreeWidgetItem* at = item; at; at = at->parent())
    {
        QTreeWidgetItem* parent = at->parent();
        const int index = parent ? parent->indexOfChild(at) : _treeWidget->indexOfTopLevelItem(at);
        const int count = parent ? parent->childCount() : _treeWidget->topLevelItemCount();
        if (index + 1 < count)
            return layerFor(parent ? parent->child(index + 1) : _treeWidget->topLevelItem(index + 1));
    }
    return nullptr;
}

void LayersPanel::dropLayer(QTreeWidgetItem* dragged, QTreeWidgetItem* target, int position)
{
    fla::Timeline* timeline = timelineFor(dragged);
    fla::Layer* layer = layerFor(dragged);
    if (!timeline || !layer || (target && timelineFor(target) != timeline))
        return;

    fla::LayerSnapshot after = fla::snapshotLayers(*timeline);
    fla::Layer* before = nullptr;
    fla::Layer* parent = nullptr;
    fla::Layer* onto = layerFor(target);
    const auto holds = [](const fla::Layer* candidate) {
        return candidate && (candidate->layerType == fla::Layer::Type::Folder ||
            candidate->layerType == fla::Layer::Type::Mask || candidate->layerType == fla::Layer::Type::Guide);
    };
    const auto firstInside = [&](const fla::Layer* owner) -> fla::Layer* {
        for (size_t i = 0; i + 1 < after.size(); ++i)
        {
            if (after[i].layer == owner)
                return after[i + 1].layer;
        }
        return nullptr;
    };
    switch (position)
    {
    case DropOnto:
        if (holds(onto))
        {
            // Into it, as its first layer.
            parent = onto;
            before = firstInside(onto);
            break;
        }
        [[fallthrough]];
    case DropAbove:
        before = onto;
        parent = onto ? onto->parentLayer : nullptr;
        break;
    case DropBelow:
        if (holds(onto) && target->isExpanded() && target->childCount() > 0)
        {
            parent = onto;
            before = firstInside(onto);
        }
        else
        {
            before = target ? layerAfterBlock(target) : nullptr;
            parent = onto ? onto->parentLayer : nullptr;
        }
        break;
    default:
        break;
    }
    if (before == layer)
    {
        // Already in that place: only what holds it can change, as for a layer
        // just below a guide dropped onto it.
        if (parent == layer->parentLayer)
            return;
        before = layerAfterBlock(dragged);
    }
    if (!fla::layers::moveLayer(after, layer, before, parent))
        return;
    emit layerEditRequested(timeline, after, "Move Layer");
}

void LayersPanel::showLayerMenu(QTreeWidgetItem* item, const QPoint& globalPos)
{
    fla::Timeline* timeline = timelineFor(item);
    fla::Layer* layer = layerFor(item);
    if (!timeline || !layer)
        return;
    const int layerIndex = item->data(NameColumn, Qt::UserRole).toInt();
    const bool folder = layer->layerType == fla::Layer::Type::Folder;
    const fla::LayerSnapshot now = fla::snapshotLayers(*timeline);
    const fla::layers::Kind kind = fla::layers::kindOf(now, layer);

    QMenu* menu = new QMenu(this);
    // The commands that add or remove act at the row clicked.
    const auto atRow = [this, timeline, layerIndex, folder]() {
        if (!folder)
            setCurrentLayer(timeline, layerIndex);
    };
    menu->addAction("Insert Layer", this, [=, this]() { atRow(); emit addLayerRequested(false); });
    menu->addAction("Insert Folder", this, [=, this]() { atRow(); emit addLayerRequested(true); });
    QAction* remove = menu->addAction("Delete Layer", this, [=, this]() { atRow(); emit deleteLayerRequested(); });
    remove->setEnabled(!folder || timeline->layers.size() > 1);
    menu->addSeparator();
    // On the layers picked, or this one.
    const auto onPicked = [this, item](int action) {
        if (!item->isSelected())
        {
            _treeWidget->clearSelection();
            item->setSelected(true);
        }
        emit layerClipboardRequested(action);
    };
    menu->addAction("Cut Layers", this, [=]() { onPicked(0); });
    menu->addAction("Copy Layers", this, [=]() { onPicked(1); });
    menu->addAction("Paste Layers", this, [=, this]() { atRow(); emit layerClipboardRequested(2); });
    menu->addAction("Duplicate Layers", this, [=]() { onPicked(3); });
    menu->addSeparator();

    if (fla::frame_sound::sounds(*layer))
    {
        const fla::frame_sound::LayerMix mix = fla::frame_sound::mixOf(*layer);
        QAction* mute = menu->addAction("Mute Sound", this, [=, this]() { emit compositingRequested(layer, "sound:mute"); });
        mute->setCheckable(true);
        mute->setChecked(mix.muted);
        mute->setStatusTip("Silence this layer's sounds, here and in exports");
        QAction* solo = menu->addAction("Solo Sound", this, [=, this]() { emit compositingRequested(layer, "sound:solo"); });
        solo->setCheckable(true);
        solo->setChecked(layer->soundSolo);
        solo->setStatusTip("Hear only this layer, and others soloed, while you work. Exports are not affected");
        menu->addAction(QString("Sound Volume (%1%)...").arg(mix.volume), this,
                [=, this]() { emit compositingRequested(layer, "sound:volume"); })
            ->setStatusTip("How loud this layer's sounds are, here and in exports");
        menu->addSeparator();
    }

    if (!folder)
    {
        QAction* guide = menu->addAction("Guide", this, [=, this]() {
            fla::LayerSnapshot after = fla::snapshotLayers(*timeline);
            fla::layers::setKind(after, layer,
                kind == fla::layers::Kind::Guide ? fla::layers::Kind::Normal : fla::layers::Kind::Guide);
            emit layerEditRequested(timeline, after, "Guide");
        });
        guide->setCheckable(true);
        guide->setChecked(kind == fla::layers::Kind::Guide);

        QAction* mask = menu->addAction("Mask", this, [=, this]() {
            fla::LayerSnapshot after = fla::snapshotLayers(*timeline);
            if (kind == fla::layers::Kind::Mask)
            {
                fla::layers::setKind(after, layer, fla::layers::Kind::Normal);
            }
            else
            {
                // The layer masks the one just below it, and
                // both are locked so the mask shows.
                fla::layers::setKind(after, layer, fla::layers::Kind::Mask);
                fla::Layer* below = nullptr;
                for (size_t i = 0; i + 1 < after.size(); ++i)
                {
                    if (after[i].layer == layer)
                        below = after[i + 1].layer;
                }
                if (below && fla::layers::kindOf(after, below) == fla::layers::Kind::Normal &&
                    below->parentLayer == layer->parentLayer)
                {
                    fla::layers::setKind(after, below, fla::layers::Kind::Masked);
                    for (fla::LayerState& state : after)
                    {
                        if (state.layer == below)
                            state.locked = true;
                    }
                }
                for (fla::LayerState& state : after)
                {
                    if (state.layer == layer)
                        state.locked = true;
                }
            }
            emit layerEditRequested(timeline, after, "Mask");
        });
        mask->setCheckable(true);
        mask->setChecked(kind == fla::layers::Kind::Mask);

        if (fla::effects::isEffect(*layer))
            menu->addAction("Effect Settings...", this, [=, this]() { emit effectSettingsRequested(layer); });

        // Compositing: shown through the layer above, or changing all below.
        QMenu* matteMenu = menu->addMenu("Track Matte");
        const fla::compositing::Matte matte = fla::compositing::matteOf(*layer);
        const std::pair<fla::compositing::Matte, const char*> mattes[] = {{fla::compositing::Matte::None, "None"},
            {fla::compositing::Matte::Alpha, "Alpha Matte (the layer above)"},
            {fla::compositing::Matte::AlphaInverted, "Alpha Inverted Matte"},
            {fla::compositing::Matte::Luma, "Luma Matte (the layer above)"},
            {fla::compositing::Matte::LumaInverted, "Luma Inverted Matte"}};
        for (const auto& [kind, label] : mattes)
        {
            const QString what = QString("matte:%1").arg(kind == fla::compositing::Matte::None ? "none" : fla::compositing::matteName(kind));
            QAction* choice = matteMenu->addAction(label, this, [=, this]() { emit compositingRequested(layer, what); });
            choice->setCheckable(true);
            choice->setChecked(kind == matte);
        }
        QAction* adjustment = menu->addAction("Adjustment Layer", this, [=, this]() {
            emit compositingRequested(layer, fla::compositing::isAdjustment(*layer) ? "adjustment:off" : "adjustment:on");
        });
        adjustment->setCheckable(true);
        adjustment->setChecked(fla::compositing::isAdjustment(*layer));
        adjustment->setStatusTip("Blur, color-correct or tint everything below this layer; its settings are in the Behaviors panel");
        QMenu* modeMenu = menu->addMenu("Layer Mode");
        const fla::compositing::LayerMode mode = fla::compositing::layerModeOf(*layer);
        const std::pair<fla::compositing::LayerMode, const char*> modes[] = {{fla::compositing::LayerMode::Normal, "Normal"},
            {fla::compositing::LayerMode::Stencil, "Stencil (show what is under only where this has art)"},
            {fla::compositing::LayerMode::Silhouette, "Silhouette (cut what is under out where this has art)"},
            {fla::compositing::LayerMode::Preserve, "Preserve Transparency (draw only over what is under)"}};
        for (const auto& [kind, label] : modes)
        {
            const QString what = QString("mode:%1").arg(kind == fla::compositing::LayerMode::Normal ? "normal" : fla::compositing::layerModeName(kind));
            QAction* choice = modeMenu->addAction(label, this, [=, this]() { emit compositingRequested(layer, what); });
            choice->setCheckable(true);
            choice->setChecked(kind == mode);
        }
        if (layer->layerType == fla::Layer::Type::Mask)
            menu->addAction("Mask Edge...", this, [=, this]() { emit compositingRequested(layer, "maskedge"); })
                ->setStatusTip("Feather, grow or shrink this mask's edge, or invert it; or feather the selected objects on it");
        // Several masks: the other mask layers of the timeline, each added
        // to the layer's own mask, cut out of it or overlapped with it.
        if (layer->layerType == fla::Layer::Type::Masked)
        {
            QMenu* moreMenu = menu->addMenu("Also Masked By");
            const std::vector<fla::compositing::MoreMask> more = fla::compositing::moreMasksOf(*layer);
            const std::pair<const char*, const char*> modes[] = {{"none", "None"}, {"add", "Add (shows where either mask is)"},
                {"subtract", "Subtract (cut out where it is)"}, {"intersect", "Intersect (only where both are)"}};
            for (size_t i = 0; i < timeline->layers.size(); ++i)
            {
                const fla::Layer* other = timeline->layers[i];
                if (!other || other->layerType != fla::Layer::Type::Mask || static_cast<int>(i) == layer->parentLayerIndex)
                    continue;
                QString current = "none";
                for (const fla::compositing::MoreMask& each : more)
                    if (each.layer == other->name)
                        current = fla::compositing::maskCombineName(each.mode);
                QMenu* otherMenu = moreMenu->addMenu(QString::fromStdString(other->name));
                for (const auto& entry : modes)
                {
                    const auto& mode = entry.first;
                    const auto& label = entry.second;
                    QAction* choice = otherMenu->addAction(label, this, [=, this]() {
                        emit compositingRequested(layer, QString("maskwith:%1:%2").arg(i).arg(mode));
                    });
                    choice->setCheckable(true);
                    choice->setChecked(current == mode);
                }
            }
            if (moreMenu->isEmpty())
                moreMenu->addAction("No other mask layers")->setEnabled(false);
            moreMenu->setStatusTip("Mask this layer by other mask layers too, added, subtracted or intersected");
        }
        menu->addAction("Echo and Posterize Time...", this, [=, this]() { emit compositingRequested(layer, "time"); })
            ->setStatusTip("A trail of earlier poses behind the layer, or each pose held for some frames");
        QAction* blur = menu->addAction("Motion Blur", this, [=, this]() {
            emit compositingRequested(layer, fla::motionblur::on(*layer) ? "motionblur:off" : "motionblur:on");
        });
        blur->setCheckable(true);
        blur->setChecked(fla::motionblur::on(*layer));
        blur->setStatusTip("Smear what moves fast on this layer along its path; the shutter is on the Properties panel's Doc tab");
        QAction* depth = menu->addAction("Sort by Depth", this, [=, this]() {
            emit compositingRequested(layer, fla::depthsort::sorts(*layer) ? "depthsort:off" : "depthsort:on");
        });
        depth->setCheckable(true);
        depth->setChecked(fla::depthsort::sorts(*layer));
        depth->setStatusTip("Draw this layer's movie clips by their Z, the furthest behind, as they move in 3D");

        // Layer parenting: the layer follows another's object, as a forearm
        // its arm.
        QMenu* parentMenu = menu->addMenu("Parent Layer");
        const fla::Layer* current = parentLayerOf(*layer);
        QAction* none = parentMenu->addAction("None", this, [=, this]() { emit parentLayerRequested(timeline, layer, nullptr); });
        none->setCheckable(true);
        none->setChecked(!current);
        parentMenu->addSeparator();
        for (fla::Layer* other : timeline->layers)
        {
            if (!other || other == layer || other->layerType == fla::Layer::Type::Folder ||
                other->layerType == fla::Layer::Type::Guide)
                continue;
            // Not one that follows this one, which would go round in a circle.
            bool loops = false;
            for (const fla::Layer* up = other; up && !loops; up = parentLayerOf(*up))
                loops = up == layer;
            QAction* choice = parentMenu->addAction(QString::fromStdString(other->name), this,
                [=, this]() { emit parentLayerRequested(timeline, layer, other); });
            choice->setCheckable(true);
            choice->setChecked(other == current);
            choice->setEnabled(!loops);
        }
        menu->addSeparator();
    }

    // View state, as the column toggles are.
    const auto everyOther = [this, timeline, layer](const std::function<void(fla::Layer&, bool)>& set) {
        for (fla::Layer* other : timeline->layers)
        {
            if (other)
                set(*other, other == layer);
        }
        for (QTreeWidgetItemIterator it(_treeWidget); *it; ++it)
            refreshRow(*it);
        emit layersChanged();
    };
    menu->addAction("Show All", this, [=]() { everyOther([](fla::Layer& l, bool) { l.visible = true; }); });
    menu->addAction("Hide Others", this, [=]() { everyOther([](fla::Layer& l, bool self) { l.visible = self; }); });
    menu->addAction("Lock Others", this, [=]() { everyOther([](fla::Layer& l, bool self) { l.locked = !self; }); });
    menu->addSeparator();
    menu->addAction("Properties...", this, [=, this]() { showLayerProperties(item); });
    modal::popup(menu, globalPos);
}

void LayersPanel::showLayerProperties(QTreeWidgetItem* item)
{
    fla::Timeline* timeline = timelineFor(item);
    fla::Layer* layer = layerFor(item);
    if (!timeline || !layer)
        return;
    const fla::LayerSnapshot now = fla::snapshotLayers(*timeline);
    const fla::layers::Kind kind = fla::layers::kindOf(now, layer);

    QDialog* dialog = new QDialog(this);
    dialog->setWindowTitle("Layer Properties");
    QFormLayout* form = new QFormLayout(dialog);
    QLineEdit* name = new QLineEdit(QString::fromStdString(layer->name), dialog);
    form->addRow("Name:", name);
    QCheckBox* show = new QCheckBox("Show", dialog);
    show->setChecked(layer->visible);
    QCheckBox* lock = new QCheckBox("Lock", dialog);
    lock->setChecked(layer->locked);
    QHBoxLayout* flags = new QHBoxLayout();
    flags->addWidget(show);
    flags->addWidget(lock);
    flags->addStretch();
    form->addRow("", flags);
    // Transparent: shown faded while editing, so what is under shows.
    QHBoxLayout* fadeRow = new QHBoxLayout();
    QCheckBox* fade = new QCheckBox("Transparent, shown at", dialog);
    HotSpinBox* fadePercent = new HotSpinBox(dialog);
    fadePercent->setRange(5, 95);
    fadePercent->setSuffix("%");
    const int transparency = fla::layers::transparencyOf(*layer);
    fade->setChecked(transparency > 0);
    fadePercent->setValue(transparency > 0 ? transparency : 50);
    fadeRow->addWidget(fade);
    fadeRow->addWidget(fadePercent);
    fadeRow->addStretch();
    form->addRow("", fadeRow);

    // The kinds, those a folder cannot become (or a layer become a folder)
    // offered but not chosen.
    const std::pair<fla::layers::Kind, const char*> kinds[] = {
        {fla::layers::Kind::Normal, "Normal"}, {fla::layers::Kind::Guide, "Guide"},
        {fla::layers::Kind::Guided, "Guided"}, {fla::layers::Kind::Mask, "Mask"},
        {fla::layers::Kind::Masked, "Masked"}, {fla::layers::Kind::Folder, "Folder"}};
    std::vector<std::pair<fla::layers::Kind, QRadioButton*>> buttons;
    QVBoxLayout* typeLayout = new QVBoxLayout();
    for (const auto& [value, label] : kinds)
    {
        QRadioButton* button = new QRadioButton(label, dialog);
        button->setChecked(value == kind);
        const bool folderEither = value == fla::layers::Kind::Folder || kind == fla::layers::Kind::Folder;
        button->setEnabled(value == kind || !folderEither);
        typeLayout->addWidget(button);
        buttons.emplace_back(value, button);
    }
    form->addRow("Type:", typeLayout);

    // Shared with the dialog's answer, which comes after this function has
    // returned where nothing can wait for it.
    const auto color = std::make_shared<QColor>(layer->color[0], layer->color[1], layer->color[2]);
    QPushButton* colorButton = new QPushButton(dialog);
    const auto showColor = [colorButton](const QColor& c) {
        colorButton->setStyleSheet(QString("background-color: %1; min-width: 48px;").arg(c.name()));
    };
    showColor(*color);
    connect(colorButton, &QPushButton::clicked, dialog, [colorButton, color, showColor]() {
        SwatchPopup::getColor(colorButton, nullptr, *color, "Outline Color", false,
            [color, showColor](const QColor& chosen) {
                *color = chosen;
                showColor(*color);
            });
    });
    form->addRow("Outline color:", colorButton);
    QCheckBox* outline = new QCheckBox("View layer as outlines", dialog);
    outline->setChecked(layer->outline);
    form->addRow("", outline);

    // Layer parenting: the parts of the parent's transform this layer takes
    // on. Position and rotation always do.
    const fla::layers::ParentPropagation propagation = fla::layers::propagationOf(*layer);
    QCheckBox* parentScale = new QCheckBox("Scale", dialog);
    parentScale->setChecked(propagation.scale);
    QCheckBox* parentSkew = new QCheckBox("Skew", dialog);
    parentSkew->setChecked(propagation.skew);
    QCheckBox* parentFlip = new QCheckBox("Flip", dialog);
    parentFlip->setChecked(propagation.flip);
    QHBoxLayout* propagationRow = new QHBoxLayout();
    for (QCheckBox* check : {parentScale, parentSkew, parentFlip})
    {
        check->setToolTip("Whether this layer follows its parent layer's " + check->text().toLower() +
            ". It always follows the parent's position and rotation.");
        propagationRow->addWidget(check);
    }
    propagationRow->addStretch();
    form->addRow("Follow parent's:", propagationRow);

    QDialogButtonBox* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    connect(box, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    form->addRow(box);
    modal::open(dialog, [=, this](int result) {
        if (result != QDialog::Accepted)
            return;
        fla::LayerSnapshot after = now;
        fla::layers::Kind chosenKind = kind;
        for (const auto& [value, button] : buttons)
        {
            if (button->isChecked())
                chosenKind = value;
        }
        if (!fla::layers::setKind(after, layer, chosenKind))
        {
            modal::information(this, "Layer Properties",
                chosenKind == fla::layers::Kind::Masked ? "There is no mask layer above this one to mask it."
                : chosenKind == fla::layers::Kind::Guided ? "There is no guide layer above this one to guide it."
                : "A layer cannot become a folder, or a folder a layer.");
            return;
        }
        for (fla::LayerState& state : after)
        {
            if (state.layer != layer)
                continue;
            const std::string typed = name->text().trimmed().toStdString();
            if (!typed.empty() && typed != state.name)
            {
                state.name = typed;
                state.autoNamed = false;
            }
            state.visible = show->isChecked();
            state.locked = lock->isChecked();
            state.outline = outline->isChecked();
            state.color[0] = static_cast<uint8_t>(color->red());
            state.color[1] = static_cast<uint8_t>(color->green());
            state.color[2] = static_cast<uint8_t>(color->blue());
            fla::layers::ParentPropagation follows;
            follows.scale = parentScale->isChecked();
            follows.skew = parentSkew->isChecked();
            follows.flip = parentFlip->isChecked();
            state.extraAttributes = fla::layers::withPropagation(
                fla::layers::withTransparency(*layer, fade->isChecked() ? fadePercent->value() : 0), follows);
        }
        emit layerEditRequested(timeline, after, "Layer Properties");
    });
}
