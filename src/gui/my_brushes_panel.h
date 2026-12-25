#pragma once

#include "brush_properties_dialog.h"

#include "../edit/my_brushes.h"

#include <QObject>
#include <QWidget>

#include <functional>
#include <optional>
#include <vector>

class QListWidget;
class QMenu;
class QPushButton;
class QToolButton;

/// The brushes in My Brushes, kept between runs and shared by every window.
class MyBrushesStore : public QObject
{
    Q_OBJECT

public:
    static MyBrushesStore& shared();

    const std::vector<fla::mybrushes::Brush>& brushes() const { return _brushes; }
    void set(std::vector<fla::mybrushes::Brush> brushes);

signals:
    void changed();

private:
    MyBrushesStore();
    std::vector<fla::mybrushes::Brush> _brushes;
};

/// What the My Brushes panel asks of its window.
struct MyBrushesLinks
{
    /// The brush in hand, as it would be kept; none when the tool in hand
    /// is not a brush. \a problem says why a brush cannot be kept.
    std::function<std::optional<fla::mybrushes::Brush>(QString* problem)> current;
    /// Paints with a brush: its tool, its settings and its color.
    std::function<void(const fla::mybrushes::Brush&)> choose;
    /// An art or pattern brush's picture, by its guid.
    std::function<QPixmap(const std::string& guid, const QSize& size, const QColor& color)> paintPreview;
    /// Opens Brush Properties.
    std::function<void()> properties;
    /// The document's bitmaps, for tips and textures made of them.
    BrushPropertiesDialog::Library library;
};

/// The My Brushes panel: the brushes a person uses, of every kind, each
/// with a picture of its stroke. A click paints with one: it picks the tool
/// and sets everything about it. A brush that remembers its color is drawn
/// in it, and brings it along; the others use the color in hand. Drag to
/// put them in order.
class MyBrushesPanel : public QWidget
{
    Q_OBJECT

public:
    explicit MyBrushesPanel(MyBrushesLinks links, QWidget* parent = nullptr);

    /// The tool in hand changed: the brush marked is the one in use.
    void toolChanged();
    /// Asks for a name and keeps the brush in hand; \a name is the one
    /// offered, empty to make one up.
    void addCurrent(const QString& name = QString());

    /// Room for the brushes there are to start with.
    QSize sizeHint() const override { return QSize(260, 380); }

protected:
    void changeEvent(QEvent* event) override;

private:
    void rebuild();
    void choose(int index);
    int selected() const;
    /// Changes the brush at \a index and keeps the list.
    void edit(int index, const std::function<void(fla::mybrushes::Brush&)>& change);
    void move(int index, int by);
    /// Takes the order the rows were dragged into.
    void takeOrder();
    void fillMenu(QMenu* menu);
    void importBrushes();
    void exportBrushes();
    QPixmap picture(const fla::mybrushes::Brush& brush, const QSize& size) const;

    MyBrushesLinks _links;
    QListWidget* _list = nullptr;
    QPushButton* _add = nullptr;
    QToolButton* _menu = nullptr;
    /// The brush chosen last, while its tool is in hand; -1 for none.
    int _active = -1;
    bool _names = true;
    bool _rebuilding = false;
};
