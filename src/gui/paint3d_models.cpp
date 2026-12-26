#include "paint3d_models.h"

#include "paint3d_canvas.h"

#include <QHeaderView>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QStyledItemDelegate>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace {

constexpr int kNameColumn = 0;
constexpr int kEyeColumn = 1;
constexpr int kLockColumn = 2;

/// Keeps what is typed in a field from the window's keys, which are plain
/// letters, arrows and Delete.
class Typing : public QObject
{
public:
    using QObject::QObject;

    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::ShortcutOverride
            && !(static_cast<QKeyEvent*>(event)->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)))
            event->accept();
        return QObject::eventFilter(watched, event);
    }
};

class RowDelegate : public QStyledItemDelegate
{
public:
    explicit RowDelegate(QObject* parent)
        : QStyledItemDelegate(parent)
        , _typing(new Typing(this))
    {}

    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        QWidget* editor = QStyledItemDelegate::createEditor(parent, option, index);
        if (editor)
        {
            editor->setObjectName("paint3DModelName");
            editor->installEventFilter(_typing);
        }
        return editor;
    }

protected:
    void initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const override
    {
        QStyledItemDelegate::initStyleOption(option, index);
        if (!(option->state & QStyle::State_Selected))
            return;
        // Plain to see, as the list never has the focus.
        option->state &= ~QStyle::State_Selected;
        QColor color = option->palette.color(QPalette::Active, QPalette::Highlight);
        color.setAlpha(110);
        option->backgroundBrush = color;
    }

private:
    Typing* _typing;
};

size_t itemOf(const QTreeWidgetItem* row)
{
    return static_cast<size_t>(row->data(kNameColumn, Qt::UserRole).toULongLong());
}

} // namespace

/// The rows. The eye and the padlock are pressed without picking the row.
class Paint3DModels::Tree : public QTreeWidget
{
public:
    explicit Tree(QWidget* canvas)
        : _canvas(canvas)
    {}

    std::function<void(QTreeWidgetItem*, int column)> toggled;

protected:
    void mousePressEvent(QMouseEvent* event) override
    {
        if (toggles(event))
            return;
        const QModelIndex index = indexAt(event->position().toPoint());
        const bool left = event->button() == Qt::LeftButton && index.isValid();
        if (left && event->modifiers() == Qt::ShiftModifier && _from.isValid())
        {
            // All from the one clicked before to this, in place of the rest.
            const int first = std::min(_from.row(), index.row());
            const int last = std::max(_from.row(), index.row());
            QItemSelection all;
            for (int row = first; row <= last; ++row)
                if (const QTreeWidgetItem* at = topLevelItem(row); !at->isHidden() && at->flags() & Qt::ItemIsSelectable)
                    all.select(model()->index(row, 0), model()->index(row, columnCount() - 1));
            selectionModel()->setCurrentIndex(index, QItemSelectionModel::NoUpdate);
            selectionModel()->select(all, QItemSelectionModel::ClearAndSelect);
            event->accept();
            return;
        }
        if (left)
            _from = index;
        QTreeWidget::mousePressEvent(event);
    }
    void mouseDoubleClickEvent(QMouseEvent* event) override
    {
        if (!toggles(event))
            QTreeWidget::mouseDoubleClickEvent(event);
    }
    void closeEditor(QWidget* editor, QAbstractItemDelegate::EndEditHint hint) override
    {
        QTreeWidget::closeEditor(editor, hint);
        if (hint != QAbstractItemDelegate::EditNextItem && hint != QAbstractItemDelegate::EditPreviousItem)
            _canvas->setFocus();
    }

private:
    bool toggles(QMouseEvent* event)
    {
        const QModelIndex index = indexAt(event->position().toPoint());
        if (event->button() != Qt::LeftButton || !index.isValid() || index.column() == kNameColumn)
            return false;
        toggled(itemFromIndex(index), index.column());
        event->accept();
        return true;
    }

    QWidget* _canvas;
    QPersistentModelIndex _from;
};

Paint3DModels::Paint3DModels(Paint3DCanvas* canvas, std::function<Signs()> signs, QWidget* parent)
    : QDockWidget("Models", parent)
    , _canvas(canvas)
    , _makeSigns(std::move(signs))
    , _signs(_makeSigns())
{
    setObjectName("paint3DModelsDock");
    setFeatures(DockWidgetClosable | DockWidgetMovable);
    setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    auto* body = new QWidget;
    auto* layout = new QVBoxLayout(body);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(4);
    _find = new QLineEdit;
    _find->setObjectName("paint3DFindModel");
    _find->setPlaceholderText("Find a model");
    _find->setClearButtonEnabled(true);
    _find->setFocusPolicy(Qt::ClickFocus);
    _find->installEventFilter(new Typing(this));
    connect(_find, &QLineEdit::textChanged, this, [this] { filter(); });
    connect(_find, &QLineEdit::returnPressed, _canvas, [this] { _canvas->setFocus(); });
    layout->addWidget(_find);
    _tree = new Tree(canvas);
    _tree->setObjectName("paint3DModels");
    _tree->viewport()->setObjectName("paint3DModelRows");
    _tree->setColumnCount(3);
    _tree->setHeaderHidden(true);
    _tree->setRootIsDecorated(false);
    _tree->setIndentation(0);
    _tree->setUniformRowHeights(true);
    _tree->setAllColumnsShowFocus(true);
    _tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    _tree->setEditTriggers(QAbstractItemView::DoubleClicked);
    _tree->setItemDelegate(new RowDelegate(_tree));
    // The canvas keeps the keys, so that W, R and the rest go on working.
    _tree->setFocusPolicy(Qt::NoFocus);
    _tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    _tree->header()->setStretchLastSection(false);
    _tree->header()->setMinimumSectionSize(22);
    _tree->header()->setSectionResizeMode(kNameColumn, QHeaderView::Stretch);
    for (const int column : {kEyeColumn, kLockColumn})
    {
        _tree->header()->setSectionResizeMode(column, QHeaderView::Fixed);
        _tree->header()->resizeSection(column, 24);
    }
    layout->addWidget(_tree);
    setWidget(body);
    _tree->toggled = [this](QTreeWidgetItem* row, int column) { toggle(row, column); };
    connect(_tree, &QTreeWidget::itemSelectionChanged, this, [this] { selected(); });
    connect(_tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* row, int column) {
        if (_filling || column != kNameColumn)
            return;
        const size_t item = itemOf(row);
        const QString name = row->text(kNameColumn).trimmed();
        if (!name.isEmpty() && item < _rows.size() && name.toStdString() != _rows[item].name && renamed)
            renamed(item, name.toStdString());
        // What it is called now, whether that was taken or not.
        _filling = true;
        if (item < _rows.size() && _rows[item].row == row)
            row->setText(kNameColumn, QString::fromStdString(_rows[item].name));
        _filling = false;
    });
}

void Paint3DModels::changeEvent(QEvent* event)
{
    QDockWidget::changeEvent(event);
    if (event->type() != QEvent::PaletteChange || !_tree)
        return;
    // All the rows again, in the new colors.
    _signs = _makeSigns();
    _filling = true;
    _tree->clear();
    _filling = false;
    _rows.clear();
    refresh();
}

void Paint3DModels::refresh()
{
    const fla::scene3d::ScenePtr& scene = _canvas->scene();
    _filling = true;
    if (_scene != scene.get())
    {
        _tree->clear();
        _rows.clear();
        _scene = scene.get();
    }
    static const std::vector<painted3d::Item> kNone;
    const std::vector<painted3d::Item>& items = scene ? scene->model->items : kNone;
    for (size_t i = items.size(); i < _rows.size(); ++i)
        delete _rows[i].row;
    _rows.resize(items.size());
    std::vector<size_t> sharing(items.size(), 0);
    const auto whose = [&](size_t i) { return items[i].like < 0 ? i : static_cast<size_t>(items[i].like); };
    for (size_t i = 0; i < items.size(); ++i)
        if (painted3d::present(items[i]))
            ++sharing[whose(i)];
    std::vector<bool> locked(items.size(), false);
    for (const size_t item : _canvas->locked())
        if (item < locked.size())
            locked[item] = true;
    const painted3d::Pose& pose = _canvas->pose();
    int at = 0;
    bool names = false;
    for (size_t i = 0; i < items.size(); ++i)
    {
        Row& row = _rows[i];
        if (!painted3d::present(items[i]))
        {
            delete row.row;
            row = {};
            continue;
        }
        const Row now{row.row, items[i].name, i >= pose.size() || pose[i].place.shown, locked[i], sharing[whose(i)] - 1};
        const bool made = !row.row;
        if (made)
        {
            row.row = new QTreeWidgetItem;
            row.row->setData(kNameColumn, Qt::UserRole, static_cast<qulonglong>(i));
            _tree->insertTopLevelItem(at, row.row);
        }
        ++at;
        QTreeWidgetItem& line = *row.row;
        if (made || now.name != row.name)
        {
            line.setText(kNameColumn, QString::fromStdString(now.name));
            names = true;
        }
        if (made || now.shown != row.shown)
        {
            line.setIcon(kEyeColumn, now.shown ? _signs.shown : _signs.hidden);
            line.setToolTip(kEyeColumn, now.shown ? "Hide it with the paint on it" : "Show it again");
            line.setForeground(kNameColumn, now.shown ? QBrush() : palette().brush(QPalette::Disabled, QPalette::Text));
        }
        if (made || now.locked != row.locked)
        {
            line.setIcon(kLockColumn, now.locked ? _signs.locked : _signs.unlocked);
            line.setToolTip(kLockColumn, now.locked ? "Unlock it, so that it can be picked" : "Lock it, so that clicks pass it by");
            Qt::ItemFlags flags = Qt::ItemIsEnabled | Qt::ItemIsEditable;
            line.setFlags(now.locked ? flags : flags | Qt::ItemIsSelectable);
        }
        if (made || now.name != row.name || now.sharing != row.sharing)
            line.setToolTip(kNameColumn, QString::fromStdString(now.name)
                    + (now.sharing == 0 ? QString() : now.sharing == 1 ? QString("\nShares its paint with 1 other")
                                                                       : QString("\nShares its paint with %1 others").arg(now.sharing)));
        QTreeWidgetItem* const kept = row.row;
        row = now;
        row.row = kept;
    }
    if (names)
        filter();
    // What is picked, when that isn't what is already.
    const std::vector<size_t>& picked = _canvas->picked();
    std::vector<bool> isPicked(items.size(), false);
    for (const size_t item : picked)
        if (item < isPicked.size())
            isPicked[item] = true;
    bool other = false;
    for (size_t i = 0; i < _rows.size(); ++i)
        if (_rows[i].row && _rows[i].row->isSelected() != isPicked[i])
        {
            _rows[i].row->setSelected(isPicked[i]);
            other = true;
        }
    if (other && !picked.empty() && picked.back() < _rows.size() && _rows[picked.back()].row)
    {
        QTreeWidgetItem* last = _rows[picked.back()].row;
        _tree->selectionModel()->setCurrentIndex(_tree->indexFromItem(last), QItemSelectionModel::NoUpdate);
        _tree->scrollToItem(last);
    }
    _filling = false;
}

void Paint3DModels::filter()
{
    const QString text = _find->text().trimmed();
    for (const Row& row : _rows)
        if (row.row)
            row.row->setHidden(!text.isEmpty() && !row.row->text(kNameColumn).contains(text, Qt::CaseInsensitive));
}

void Paint3DModels::edit(size_t item)
{
    if (item >= _rows.size() || !_rows[item].row)
        return;
    show();
    raise();
    if (_rows[item].row->isHidden())
        _find->clear();
    _tree->scrollToItem(_rows[item].row);
    _tree->editItem(_rows[item].row, kNameColumn);
}

void Paint3DModels::toggle(QTreeWidgetItem* row, int column)
{
    const size_t item = itemOf(row);
    if (item >= _rows.size())
        return;
    // On one of those picked it is for all of them.
    std::vector<size_t> items{item};
    if (row->isSelected())
        items = _canvas->picked();
    if (column == kEyeColumn && shown)
        shown(items, !_rows[item].shown);
    else if (column == kLockColumn && locked)
        locked(items, !_rows[item].locked);
}

void Paint3DModels::selected()
{
    if (_filling || !picked)
        return;
    // In the order they were picked, which sharing paint goes by.
    std::vector<size_t> items;
    const auto on = [&](size_t i) { return i < _rows.size() && _rows[i].row && _rows[i].row->isSelected(); };
    for (const size_t item : _canvas->picked())
        if (on(item))
            items.push_back(item);
    for (size_t i = 0; i < _rows.size(); ++i)
        if (on(i) && std::find(items.begin(), items.end(), i) == items.end())
            items.push_back(i);
    if (QTreeWidgetItem* current = _tree->currentItem(); current && current->isSelected())
    {
        const auto it = std::find(items.begin(), items.end(), itemOf(current));
        if (it != items.end())
            std::rotate(it, it + 1, items.end());
    }
    picked(std::move(items));
}
