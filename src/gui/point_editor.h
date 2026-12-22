#pragma once

#include "../edit/point_edit.h"

#include <QObject>
#include <QTransform>
#include <QRectF>
#include <QPointer>
#include <optional>
#include <functional>

class PhoenixView;
class QMenu;
class QPainter;
class SubselectionTool;
namespace fla
{
class Shape;
class CommandStack;
} // namespace fla

/// Point tools share one set of options, one live gesture and one undo transaction.
class PointEditor : public QObject
{
  public:
    using Part = fla::points::Part;
    using Locations = std::vector<fla::Point>;
    PointEditor(PhoenixView& view, SubselectionTool& sub, fla::CommandStack& stack);
    void addOptions(QMenu& menu, QWidget* panel);
    void context(QMenu& menu, fla::Shape& shape, const fla::Point& position);
    bool specialPress(const QPointF& doc);
    void begin(fla::Shape& shape, const QTransform& map, const Locations& selected, const QPointF& doc,
               const char* label);
    bool active() const { return _shape != nullptr; }
    void startHandle(fla::Shape& shape, const QTransform& map, fla::Edge* edge, size_t pathIndex, size_t anchorIndex,
                     bool incoming, const QPointF& doc);
    void insert(fla::Shape& shape, const QTransform& map, fla::Edge* edge, size_t pathIndex, size_t segment, double t,
                const QPointF& doc);
    void drag(const QPointF& doc, bool breakTangent = false);
    void finish();
    void cancel();
    void paint(QPainter& painter, double scale, fla::Shape* shown);
    bool escape();
    bool eventFilter(QObject* watched, QEvent* event) override;
    bool constrain = false;

  private:
    enum class Operation
    {
        Move,
        Handle,
        Brush,
        Scale,
        Rotate,
        Skew,
        Round,
        Preview
    };
    enum class Action
    {
        Inspect,
        Relax,
        Simplify,
        Round,
        Slide,
        Transform
    };
    void dialog(Action action, fla::Shape& shape, Locations selection);
    void drawAnimation(QPainter& painter, fla::Shape& shape, double scale);
    void preview();
    void reset();
    void apply(const char* label);
    void configure();
    void buildControls(QWidget& panel);
    std::function<void()> _refreshControls = [] {};
    void message(const QString& text);
    PhoenixView& _view;
    SubselectionTool& _sub;
    fla::CommandStack& _stack;
    fla::points::Options _options;
    fla::points::Brush _brush = fla::points::Brush::Move;
    double _strength = 0.35;
    bool _reference = false, _comb = false, _trails = false, _pairs = false;
    bool _temporal = true, _box = false, _roundGrip = false;
    fla::Shape* _shape = nullptr;
    std::vector<Part> _parts;
    Operation _op = Operation::Move;
    QTransform _map;
    QPointF _press, _last;
    QRectF _bounds;
    QPointF _origin;
    bool _moved = false;
    const char* _label = "";
    QPointer<QMenu> _optionsMenu;
    size_t _focus = 0, _anchor = 0;
    bool _incoming = false;
    std::optional<fla::EditablePath> _unsplit;
    std::vector<bool> _dirty;
    void moveHandle(const QPointF& delta, bool breakTangent);
    void restoreUnsplit();
};
