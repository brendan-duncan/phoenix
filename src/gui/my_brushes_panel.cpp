#include "my_brushes_panel.h"

#include "file_pick.h"
#include "modal.h"

#include "../edit/brush_presets.h"

#include <QAbstractItemModel>
#include <QEvent>
#include <QFile>
#include <QHBoxLayout>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QSettings>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace my = fla::mybrushes;

namespace {

const char* const kSetting = "myBrushes/list";

QString kindName(const my::Brush& brush)
{
    if (brush.tool == my::kPaint)
        return "Paint Brush";
    if (brush.erase)
        return "Bitmap eraser";
    if (brush.bitmap)
        return "Bitmap brush";
    if (brush.tool == fla::brushpresets::kNib)
        return "Nib Brush";
    if (brush.tool == fla::brushpresets::kInk)
        return "Ink Brush";
    return "Brush";
}

QString describe(const my::Brush& brush)
{
    return QString("%1, %2 px").arg(kindName(brush)).arg(my::sizeOf(brush), 0, 'g', 4);
}

} // namespace

MyBrushesStore& MyBrushesStore::shared()
{
    static MyBrushesStore* store = new MyBrushesStore;
    return *store;
}

MyBrushesStore::MyBrushesStore()
{
    // A list emptied on purpose stays empty.
    const QSettings settings;
    _brushes = settings.contains(kSetting) ? my::fromText(settings.value(kSetting).toString().toStdString())
                                           : my::starters();
}

void MyBrushesStore::set(std::vector<my::Brush> brushes)
{
    _brushes = std::move(brushes);
    QSettings().setValue(kSetting, QString::fromStdString(my::toText(_brushes)));
    emit changed();
}

MyBrushesPanel::MyBrushesPanel(MyBrushesLinks links, QWidget* parent)
    : QWidget(parent)
    , _links(std::move(links))
    , _names(QSettings().value("myBrushes/names", true).toBool())
{
    _list = new QListWidget(this);
    _list->setObjectName("myBrushesList");
    _list->setMovement(QListView::Snap);
    _list->setResizeMode(QListView::Adjust);
    _list->setDragDropMode(QAbstractItemView::InternalMove);
    _list->setDefaultDropAction(Qt::MoveAction);
    _list->setContextMenuPolicy(Qt::CustomContextMenu);
    _list->setSelectionMode(QAbstractItemView::SingleSelection);
    connect(_list, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) { choose(_list->row(item)); });
    connect(_list, &QListWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        if (QListWidgetItem* item = _list->itemAt(at))
            _list->setCurrentItem(item);
        QMenu* menu = new QMenu(this);
        fillMenu(menu);
        modal::popup(menu, _list->viewport()->mapToGlobal(at));
    });
    // Once the drop is done with the rows.
    const auto moved = [this]() {
        if (!_rebuilding)
            QTimer::singleShot(0, this, [this]() { takeOrder(); });
    };
    connect(_list->model(), &QAbstractItemModel::rowsMoved, this, moved);
    connect(_list->model(), &QAbstractItemModel::rowsRemoved, this, moved);

    _add = new QPushButton("Add Brush...", this);
    _add->setObjectName("myBrushesAdd");
    connect(_add, &QPushButton::clicked, this, [this]() { addCurrent(); });
    _menu = new QToolButton(this);
    _menu->setObjectName("myBrushesMenu");
    _menu->setText(QString::fromUtf8("\xE2\x98\xB0"));
    _menu->setToolTip("Change the chosen brush, or the list");
    _menu->setPopupMode(QToolButton::InstantPopup);
    QMenu* menu = new QMenu(_menu);
    connect(menu, &QMenu::aboutToShow, this, [this, menu]() {
        menu->clear();
        fillMenu(menu);
    });
    _menu->setMenu(menu);

    QHBoxLayout* footer = new QHBoxLayout;
    footer->addWidget(_add);
    footer->addStretch(1);
    footer->addWidget(_menu);
    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->addWidget(_list, 1);
    layout->addLayout(footer);

    connect(&MyBrushesStore::shared(), &MyBrushesStore::changed, this, &MyBrushesPanel::rebuild);
    rebuild();
    toolChanged();
}

QPixmap MyBrushesPanel::picture(const my::Brush& brush, const QSize& size) const
{
    const qreal ratio = devicePixelRatioF();
    QPixmap pixmap(size * ratio);
    pixmap.fill(Qt::white);
    const QColor ink = brush.hasColor ? QColor(brush.color[0], brush.color[1], brush.color[2]) : QColor(40, 40, 40);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    if (brush.tool == my::kPaint)
    {
        const QPixmap art = _links.paintPreview ? _links.paintPreview(brush.guid, size, ink) : QPixmap();
        if (!art.isNull())
            painter.drawPixmap(pixmap.rect(), art);
    }
    else
    {
        fla::DrawingStyle style;
        my::apply(brush, style);
        style.fillColor[0] = static_cast<uint8_t>(ink.red());
        style.fillColor[1] = static_cast<uint8_t>(ink.green());
        style.fillColor[2] = static_cast<uint8_t>(ink.blue());
        const fla::BrushSettings& settings = brush.tool == fla::brushpresets::kNib ? style.classicBrush
            : brush.tool == fla::brushpresets::kInk                                ? style.inkBrush
                                                                                   : style.fluidBrush;
        painter.drawImage(pixmap.rect(),
            BrushPropertiesDialog::strokePreview(settings, style, size, brush.bitmap, _links.library));
    }
    painter.end();
    pixmap.setDevicePixelRatio(ratio);
    return pixmap;
}

void MyBrushesPanel::rebuild()
{
    _rebuilding = true;
    _list->clear();
    const QSize thumb = _names ? QSize(110, 36) : QSize(76, 36);
    _list->setIconSize(thumb);
    _list->setFlow(_names ? QListView::TopToBottom : QListView::LeftToRight);
    _list->setWrapping(!_names);
    _list->setGridSize(_names ? QSize() : thumb + QSize(10, 8));
    const std::vector<my::Brush>& brushes = MyBrushesStore::shared().brushes();
    for (size_t i = 0; i < brushes.size(); ++i)
    {
        const QString name = QString::fromStdString(brushes[i].name);
        QListWidgetItem* item = new QListWidgetItem(QIcon(picture(brushes[i], thumb)),
            _names ? name + "\n" + describe(brushes[i]) : QString(), _list);
        item->setData(Qt::UserRole, static_cast<int>(i));
        item->setData(Qt::AccessibleTextRole, name);
        item->setToolTip(name + "\n" + describe(brushes[i]) +
            (brushes[i].hasColor ? "\nPaints in its own color" : ""));
        // Dropped between the others, never onto one.
        item->setFlags(item->flags() & ~Qt::ItemIsDropEnabled);
    }
    if (_active >= _list->count())
        _active = -1;
    _list->setCurrentRow(_active);
    _rebuilding = false;
}

int MyBrushesPanel::selected() const
{
    const int row = _list->currentRow();
    return row >= 0 && row < static_cast<int>(MyBrushesStore::shared().brushes().size()) ? row : -1;
}

void MyBrushesPanel::choose(int index)
{
    const std::vector<my::Brush>& brushes = MyBrushesStore::shared().brushes();
    if (index < 0 || index >= static_cast<int>(brushes.size()) || !_links.choose)
        return;
    const my::Brush brush = brushes[static_cast<size_t>(index)];
    // Before the tool changes, which would otherwise unmark it.
    _active = index;
    _links.choose(brush);
    toolChanged();
}

void MyBrushesPanel::toolChanged()
{
    const std::optional<my::Brush> brush = _links.current ? _links.current(nullptr) : std::nullopt;
    _add->setEnabled(brush.has_value());
    _add->setToolTip(brush ? "Keep the brush as it is now, with all its settings"
                           : "Choose a brush tool first, then keep it here");
    const std::vector<my::Brush>& brushes = MyBrushesStore::shared().brushes();
    if (_active < 0 || _active >= static_cast<int>(brushes.size()))
        return;
    const my::Brush& active = brushes[static_cast<size_t>(_active)];
    if (!brush || brush->tool != active.tool || brush->bitmap != active.bitmap)
    {
        _active = -1;
        _list->setCurrentRow(-1);
    }
    else if (_list->currentRow() != _active)
        _list->setCurrentRow(_active);
}

void MyBrushesPanel::addCurrent(const QString& offered)
{
    QString problem;
    const std::optional<my::Brush> brush = _links.current ? _links.current(&problem) : std::nullopt;
    if (!brush || !problem.isEmpty())
    {
        modal::information(this, "Add Brush",
            problem.isEmpty() ? QString("Choose a brush tool first, then keep it here.") : problem);
        return;
    }
    const QString name = !offered.isEmpty() ? offered
        : !brush->name.empty()              ? QString::fromStdString(brush->name)
                                            : kindName(*brush) + QString(" %1 px").arg(my::sizeOf(*brush), 0, 'g', 4);
    modal::getText(this, "Add Brush", "Name", name, [this, brush](const QString& typed) {
        const QString given = typed.trimmed();
        if (given.isEmpty())
            return;
        my::Brush kept = *brush;
        kept.name = given.toStdString();
        std::vector<my::Brush> brushes = MyBrushesStore::shared().brushes();
        brushes.push_back(kept);
        _active = static_cast<int>(brushes.size()) - 1;
        MyBrushesStore::shared().set(std::move(brushes));
        _list->scrollToBottom();
    });
}

void MyBrushesPanel::edit(int index, const std::function<void(my::Brush&)>& change)
{
    std::vector<my::Brush> brushes = MyBrushesStore::shared().brushes();
    if (index < 0 || index >= static_cast<int>(brushes.size()))
        return;
    change(brushes[static_cast<size_t>(index)]);
    MyBrushesStore::shared().set(std::move(brushes));
}

void MyBrushesPanel::move(int index, int by)
{
    std::vector<my::Brush> brushes = MyBrushesStore::shared().brushes();
    const int to = index + by;
    if (index < 0 || to < 0 || index >= static_cast<int>(brushes.size()) || to >= static_cast<int>(brushes.size()))
        return;
    std::swap(brushes[static_cast<size_t>(index)], brushes[static_cast<size_t>(to)]);
    if (_active == index)
        _active = to;
    else if (_active == to)
        _active = index;
    MyBrushesStore::shared().set(std::move(brushes));
    _list->setCurrentRow(to);
}

void MyBrushesPanel::takeOrder()
{
    const std::vector<my::Brush>& brushes = MyBrushesStore::shared().brushes();
    std::vector<my::Brush> ordered;
    std::vector<bool> taken(brushes.size(), false);
    bool changed = false;
    int active = -1;
    for (int row = 0; row < _list->count(); ++row)
    {
        const int from = _list->item(row)->data(Qt::UserRole).toInt();
        // Part way through a move, a row can be missing or there twice.
        if (from < 0 || from >= static_cast<int>(brushes.size()) || taken[static_cast<size_t>(from)])
            return;
        taken[static_cast<size_t>(from)] = true;
        changed = changed || from != row;
        if (from == _active)
            active = row;
        ordered.push_back(brushes[static_cast<size_t>(from)]);
    }
    if (!changed || ordered.size() != brushes.size())
        return;
    _active = active;
    MyBrushesStore::shared().set(std::move(ordered));
}

void MyBrushesPanel::fillMenu(QMenu* menu)
{
    const int index = selected();
    const std::vector<my::Brush>& brushes = MyBrushesStore::shared().brushes();
    const bool any = index >= 0;
    const auto add = [&](const QString& text, const std::function<void()>& run) {
        QAction* action = menu->addAction(text);
        action->setEnabled(any);
        connect(action, &QAction::triggered, this, run);
        return action;
    };
    add("Rename...", [this, index]() {
        modal::getText(this, "Rename Brush", "Name",
            QString::fromStdString(MyBrushesStore::shared().brushes()[static_cast<size_t>(index)].name),
            [this, index](const QString& typed) {
                const QString name = typed.trimmed();
                if (!name.isEmpty())
                    edit(index, [&name](my::Brush& brush) { brush.name = name.toStdString(); });
            });
    });
    const std::optional<my::Brush> now = _links.current ? _links.current(nullptr) : std::nullopt;
    QAction* update = add("Update with Current Settings", [this, index]() {
        QString problem;
        const std::optional<my::Brush> latest = _links.current(&problem);
        if (!latest || !problem.isEmpty())
        {
            if (!problem.isEmpty())
                modal::information(this, "Update Brush", problem);
            return;
        }
        _active = index;
        edit(index, [&latest](my::Brush& brush) {
            const std::string name = brush.name;
            const bool colored = brush.hasColor;
            brush = *latest;
            brush.name = name;
            brush.hasColor = colored;
        });
    });
    update->setEnabled(any && now.has_value());
    QAction* color = menu->addAction("Remember Color");
    color->setCheckable(true);
    color->setChecked(any && brushes[static_cast<size_t>(index)].hasColor);
    // The brush in use takes the color in use; another keeps the last it had.
    color->setEnabled(any && (color->isChecked() || index == _active));
    connect(color, &QAction::triggered, this, [this, index](bool on) {
        const std::optional<my::Brush> latest = _links.current ? _links.current(nullptr) : std::nullopt;
        edit(index, [&](my::Brush& brush) {
            brush.hasColor = on;
            if (on && latest)
                brush.color = latest->color;
        });
        if (index == _active)
            _links.choose(MyBrushesStore::shared().brushes()[static_cast<size_t>(index)]);
    });
    add("Move Up", [this, index]() { move(index, -1); })->setEnabled(index > 0);
    add("Move Down", [this, index]() { move(index, 1); })
        ->setEnabled(any && index + 1 < static_cast<int>(brushes.size()));
    add("Delete", [this, index]() {
        std::vector<my::Brush> left = MyBrushesStore::shared().brushes();
        left.erase(left.begin() + index);
        _active = _active == index ? -1 : _active > index ? _active - 1 : _active;
        MyBrushesStore::shared().set(std::move(left));
    });
    menu->addSeparator();
    QAction* names = menu->addAction("Show Names");
    names->setCheckable(true);
    names->setChecked(_names);
    connect(names, &QAction::triggered, this, [this](bool on) {
        _names = on;
        QSettings().setValue("myBrushes/names", on);
        rebuild();
    });
    if (_links.properties)
        connect(menu->addAction("Brush Properties and Presets..."), &QAction::triggered, this, _links.properties);
    menu->addSeparator();
    connect(menu->addAction("Import..."), &QAction::triggered, this, &MyBrushesPanel::importBrushes);
    connect(menu->addAction("Export..."), &QAction::triggered, this, &MyBrushesPanel::exportBrushes);
}

void MyBrushesPanel::importBrushes()
{
    file_pick::open(this, "Import Brushes", QString(), "Brushes (*.phxbrushes);;All Files (*)",
        [this](const QString& path) {
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly))
            {
                modal::warning(this, "Import Brushes", "The file could not be read.");
                return;
            }
            const std::vector<my::Brush> incoming = my::fromText(file.readAll().toStdString());
            if (incoming.empty())
            {
                modal::information(this, "Import Brushes", "That file holds no brushes.");
                return;
            }
            std::vector<my::Brush> brushes = MyBrushesStore::shared().brushes();
            brushes.insert(brushes.end(), incoming.begin(), incoming.end());
            MyBrushesStore::shared().set(std::move(brushes));
        });
}

void MyBrushesPanel::exportBrushes()
{
    file_pick::save(this, "Export Brushes", "my-brushes.phxbrushes", "Brushes (*.phxbrushes)",
        [this](const QString& path) {
            QFile file(path);
            const std::string text = my::toText(MyBrushesStore::shared().brushes());
            if (!file.open(QIODevice::WriteOnly) || file.write(text.data(), static_cast<qint64>(text.size())) < 0)
                modal::warning(this, "Export Brushes", "The brushes could not be written.");
        });
}

void MyBrushesPanel::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::DevicePixelRatioChange)
        rebuild();
    QWidget::changeEvent(event);
}
