#include "frame_picker_panel.h"

#include "../data/frame.h"
#include "../data/layer.h"
#include "../data/symbol.h"
#include "../data/symbol_instance.h"

#include <QBuffer>
#include <QHelpEvent>
#include <QToolTip>
#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QListWidget>
#include <QLineEdit>
#include <QSettings>
#include <QMenu>
#include "modal.h"
#include <QPixmap>
#include <QTimer>
#include <QVBoxLayout>

#include <map>

namespace {

const QSize kThumbnail(72, 72);

/// The looping choices, as the Properties panel lists them.
const fla::LoopType kLoops[6] = {fla::LoopType::Loop, fla::LoopType::PlayOnce, fla::LoopType::SingleFrame,
    fla::LoopType::LoopReverse, fla::LoopType::PlayOnceReverse, fla::LoopType::PingPong};

} // namespace

FramePickerPanel::FramePickerPanel(QWidget* parent)
    : QWidget(parent)
{
    _title = new QLabel(this);
    _title->setContentsMargins(4, 4, 4, 0);

    _loop = new QComboBox(this);
    _loop->addItems({"Loop", "Play Once", "Single Frame", "Loop Reverse", "Play Once Reverse", "Ping Pong"});
    _loop->setToolTip("How the instance plays from the frame picked");
    connect(_loop, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (!_updating && index >= 0 && index < 6)
            emit loopChosen(static_cast<int>(kLoops[index]));
    });

    _createKeyframe = new QCheckBox("Create Keyframe", this);
    _createKeyframe->setToolTip("Set the frame picked on a new keyframe at the playhead");

    _search = new QLineEdit(this);
    _search->setPlaceholderText("Find a frame number, label or tag");
    _favorites = new QCheckBox("Favorites", this);
    _favorites->setToolTip("Right-click a drawing to add or remove a favorite");
    _scope = new QComboBox(this);
    _scope->addItems({"Current drawing", "Selected frame range", "Matching drawings on this layer"});
    _scope->setToolTip("Batch changes affect single-frame graphic holds on a layer with one part per drawing.");
    connect(_scope, &QComboBox::currentIndexChanged, this, [this](int index) {
        _createKeyframe->setEnabled(index == 0);
    });
    _frames = new QListWidget(this);
    _frames->viewport()->installEventFilter(this);
    connect(_search, &QLineEdit::textChanged, this, &FramePickerPanel::filter);
    connect(_favorites, &QCheckBox::toggled, this, &FramePickerPanel::filter);
    _frames->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(_frames, &QListWidget::customContextMenuRequested, this, [this](QPoint point) {
        auto* item = _frames->itemAt(point);
        if (!_instance || !item)
            return;
        const auto key = "framePicker/favorites/" + QString::fromStdString(_instance->libraryItemName);
        const QString frame = QString::number(_frames->row(item));
        const bool favorite = QSettings().value(key).toStringList().contains(frame);
        auto* menu = new QMenu(this);
        menu->addAction(favorite ? "Remove Favorite" : "Add Favorite", this, [=]() {
            auto list = QSettings().value(key).toStringList();
            list.removeAll(frame);
            if (!favorite)
                list.append(frame);
            QSettings().setValue(key, list);
            filter();
        });
        const auto tagsKey = "framePicker/tags/" + QString::fromStdString(_instance->libraryItemName);
        menu->addAction("Edit Tags...", this, [=]() {
            const QString current = QSettings().value(tagsKey).toMap().value(frame).toString();
            modal::getText(this, "Drawing Tags", "Searchable tags for this drawing", current, [=](QString value) {
                auto tags = QSettings().value(tagsKey).toMap();
                if (value.trimmed().isEmpty())
                    tags.remove(frame);
                else
                    tags[frame] = value.trimmed();
                QSettings().setValue(tagsKey, tags);
                filter();
            });
        });
        modal::popup(menu, _frames->viewport()->mapToGlobal(point));
    });
    _frames->setViewMode(QListView::IconMode);
    _frames->setIconSize(kThumbnail);
    _frames->setGridSize(kThumbnail + QSize(16, 24));
    _frames->setResizeMode(QListView::Adjust);
    _frames->setMovement(QListView::Static);
    _frames->setUniformItemSizes(true);
    connect(_frames, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        if (item && _scope->currentIndex() != 0)
            emit substitute(_frames->row(item), _scope->currentIndex() == 2);
        else if (item)
            emit frameChosen(_frames->row(item), _createKeyframe->isChecked());
    });

    // Pictures are drawn a few at a time, so a long symbol does not hold up
    // the window.
    _renderTimer = new QTimer(this);
    _renderTimer->setInterval(0);
    connect(_renderTimer, &QTimer::timeout, this, &FramePickerPanel::renderSome);

    QHBoxLayout* options = new QHBoxLayout();
    options->addWidget(_loop);
    options->addWidget(_createKeyframe);
    options->addStretch();

    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->addWidget(_title);
    layout->addLayout(options);
    layout->addWidget(_scope);
    auto* filters = new QHBoxLayout;
    filters->addWidget(_search);
    filters->addWidget(_favorites);
    layout->addLayout(filters);
    layout->addWidget(_frames, 1);

    setInstance(nullptr, 0);
}

void FramePickerPanel::setInstance(const fla::SymbolInstance* instance, int frameCount)
{
    const bool graphic = instance && instance->symbol && instance->symbolType == fla::SymbolType::Graphic;
    const fla::SymbolInstance* shown = graphic ? instance : nullptr;
    if (shown == _instance && (!shown || _frames->count() == frameCount))
    {
        refresh();
        return;
    }
    _instance = shown;
    _renderTimer->stop();
    _frames->clear();
    _loop->setEnabled(shown != nullptr);
    _createKeyframe->setEnabled(shown && _scope->currentIndex() == 0);
    if (!shown)
    {
        _title->setText("Select an instance of a graphic symbol to pick its frames.");
        return;
    }
    _title->setText(QString::fromStdString(instance->libraryItemName));
    QPixmap blank(kThumbnail);
    blank.fill(Qt::transparent);
    // Each picture is captioned with its frame, and the label set on it if
    // any (a mouth chart's "A", "B" ...); comments are left out.
    std::map<int, QString> labels;
    if (!shown->symbol->timelines.empty() && shown->symbol->timelines.front())
        for (const fla::Layer* layer : shown->symbol->timelines.front()->layers)
            if (layer)
                for (const fla::Frame* frame : layer->frames)
                    if (frame && !frame->name.empty() && frame->labelType != "comment" && !labels.count(frame->index))
                        labels[frame->index] = QString::fromStdString(frame->name);
    for (int i = 0; i < frameCount; ++i)
    {
        const auto label = labels.find(i);
        QListWidgetItem* item = new QListWidgetItem(QIcon(blank),
            label == labels.end() ? QString::number(i + 1) : QString("%1 %2").arg(i + 1).arg(label->second));
        _frames->addItem(item);
    }
    filter();
    _nextToRender = 0;
    _renderTimer->start();
    refresh();
}

void FramePickerPanel::filter()
{
    if (!_instance)
        return;
    const auto symbol = QString::fromStdString(_instance->libraryItemName);
    const auto favorites = QSettings().value("framePicker/favorites/" + symbol).toStringList();
    const auto tags = QSettings().value("framePicker/tags/" + symbol).toMap();
    const auto query = _search->text().trimmed();
    for (int i = 0; i < _frames->count(); ++i)
    {
        auto* item = _frames->item(i);
        const bool favorite = favorites.contains(QString::number(i));
        const auto group = tags.value(QString::number(i)).toString();
        QString hint = "Frame " + item->text();
        if (!group.isEmpty())
            hint += "  " + group;
        hint += favorite ? " (favorite)" : "  Right-click for tags and favorites";
        item->setToolTip(hint);
        item->setHidden((_favorites->isChecked() && !favorite) ||
            (!item->text().contains(query, Qt::CaseInsensitive) && !group.contains(query, Qt::CaseInsensitive)));
    }
}

bool FramePickerPanel::eventFilter(QObject* watched, QEvent* event)
{
    // Only render the larger image after the system hover delay.
    if (event->type() == QEvent::ToolTip && watched == _frames->viewport() && _instance && _preview)
    {
        auto* help = static_cast<QHelpEvent*>(event);
        if (auto* item = _frames->itemAt(help->pos()))
        {
            const auto image = _preview(QString::fromStdString(_instance->libraryItemName), _frames->row(item),
                QSize(220, 220));
            QBuffer buffer;
            buffer.open(QIODevice::WriteOnly);
            if (!image.isNull() && image.save(&buffer, "PNG"))
            {
                QString html = QString("<img src='data:image/png;base64,%1'><br>%2")
                    .arg(QString::fromLatin1(buffer.data().toBase64()), item->toolTip().toHtmlEscaped());
                QToolTip::showText(help->globalPos(), html, _frames->viewport(), _frames->visualItemRect(item));
                return true;
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void FramePickerPanel::refresh()
{
    if (!_instance)
        return;
    _updating = true;
    for (int i = 0; i < 6; ++i)
    {
        if (kLoops[i] == _instance->loopType)
            _loop->setCurrentIndex(i);
    }
    if (_instance->firstFrame >= 0 && _instance->firstFrame < _frames->count())
        _frames->setCurrentRow(_instance->firstFrame);
    _updating = false;
}

void FramePickerPanel::renderSome()
{
    if (!_instance || !_preview || _nextToRender >= _frames->count())
    {
        _renderTimer->stop();
        return;
    }
    const QString name = QString::fromStdString(_instance->libraryItemName);
    for (int n = 0; n < 4 && _nextToRender < _frames->count(); ++n, ++_nextToRender)
    {
        const QImage picture = _preview(name, _nextToRender, kThumbnail);
        if (!picture.isNull())
            _frames->item(_nextToRender)->setIcon(QIcon(QPixmap::fromImage(picture)));
    }
}
