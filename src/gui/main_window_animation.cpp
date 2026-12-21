#include "main_window.h"
#include "../data/bitmap_instance.h"
#include "../data/shape.h"
#include "../data/symbol.h"
#include "../data/symbol_instance.h"
#include "../edit/behaviors.h"
#include "../edit/color_art.h"
#include "../edit/deformers.h"
#include "../edit/element_commands.h"
#include "../edit/frame_commands.h"
#include "../edit/layer_commands.h"
#include "../edit/motion_object.h"
#include "../edit/node_graph.h"
#include "../edit/palettes.h"
#include "../edit/point_tracker.h"
#include "../edit/property_command.h"
#include "../edit/timeline_edit.h"
#include "../edit/transform_parts.h"
#include "../parser/fla_parser.h"
#include "lottie_export.h"
#include "modal.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSpinBox>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QXmlStreamReader>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <set>

namespace {

QString text(const std::string& value) { return QString::fromStdString(value); }

const char* const stacks[] = {"phoenixBehaviors", "phoenixEffects", "phoenixShapeOperators", "phoenixTextAnimators"};

fla::SymbolInstance* singlePart(const fla::Frame* frame)
{
    return frame && frame->elements.size() == 1 ? dynamic_cast<fla::SymbolInstance*>(frame->elements[0]) : nullptr;
}

QDialog* report(QWidget* parent, const QString& title, const QString& instructions)
{
    auto* dialog = new QDialog(parent);
    dialog->setWindowTitle(title);
    auto* layout = new QVBoxLayout(dialog);
    auto* note = new QLabel(instructions);
    note->setWordWrap(true);
    layout->addWidget(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    layout->addWidget(buttons);
    return dialog;
}

} // namespace

void MainWindow::inspectAnimation(int mode)
{
    auto* timeline = editedTimeline();
    if (!timeline || !_flaDocument || !_flaDocument->document || !_phoenixView || !_player)
        return;
    const QStringList titles{"Animated Properties", "Modified Properties", "Check Drawings", "Layer Rendering"};
    const QStringList notes{"Motion keys, classic tweens and procedural animation on this timeline.",
        "Non-default transforms, drawing choices, filters and procedural settings on this timeline.",
        "Review these possible continuity issues and marked retakes. No drawings have been changed.",
        "Isolated CPU renders at up to 960 pixels on the long edge. Each row includes image allocation. "
        "The second pass can reuse cached art. Layer times do not add up to playback time."};
    auto* dialog = report(this, titles[mode], notes[mode] + " Double-click a result to go to its frame.");
    auto* layout = static_cast<QVBoxLayout*>(dialog->layout());
    auto* search = new QLineEdit;
    search->setPlaceholderText("Filter by layer, frame or property");
    layout->insertWidget(1, search);
    auto* rows = new QTreeWidget;
    rows->setRootIsDecorated(false);
    rows->setHeaderLabels({"Layer", "Frame", mode == 3 ? "First pass" : "Property or finding",
        mode == 3 ? "Second pass" : "Details"});
    layout->insertWidget(2, rows);
    const auto& doc = *_flaDocument->document;
    const int current = _player->currentFrame();
    for (int i = 0; i < static_cast<int>(timeline->layers.size()); ++i)
    {
        auto* layer = timeline->layers[i];
        if (!layer)
            continue;
        auto add = [&](int frame, const QString& what, const QString& details = {}) {
            auto* row = new QTreeWidgetItem(rows, {text(layer->name), QString::number(frame + 1), what, details});
            row->setData(0, Qt::UserRole, i);
            row->setData(1, Qt::UserRole, frame);
        };
        if (mode == 3)
        {
            if (!fla::timeline::spanAt(*layer, current))
                continue;
            const QRectF area(0, 0, doc.width, doc.height);
            const double scale = std::min(1.0, 960.0 / std::max({1.0, area.width(), area.height()}));
            auto measure = [&]() -> QString {
                QElapsedTimer timer;
                timer.start();
                const auto image = _phoenixView->renderTimelinePart(timeline, i, i + 1, nullptr, current, area, scale);
                return image.isNull() ? QString("Unavailable") : QString::number(timer.nsecsElapsed() / 1e6, 'f', 2) + " ms";
            };
            const auto first = measure();
            add(current, first, measure());
            continue;
        }
        for (size_t j = 0; j < layer->frames.size(); ++j)
        {
            auto* frame = layer->frames[j];
            if (!frame)
                continue;
            const int at = frame->index;
            auto* prev = j ? layer->frames[j - 1] : nullptr;
            auto* next = j + 1 < layer->frames.size() ? layer->frames[j + 1] : nullptr;
            auto* part = singlePart(frame);
            if (mode == 2)
            {
                if (fla::drawingMark(*frame) == 3)
                    add(at, "Marked for retake");
                if (prev && next && prev->index + prev->duration == at && at + frame->duration == next->index)
                {
                    if (frame->duration == 1 && frame->elements.empty() && !prev->elements.empty() && !next->elements.empty())
                        add(at, "One-frame gap");
                    auto* a = singlePart(prev);
                    auto* b = singlePart(next);
                    if (a && part && b && a->libraryItemName == b->libraryItemName)
                    {
                        if (frame->duration == 1 && (a->libraryItemName != part->libraryItemName ||
                            (a->firstFrame == b->firstFrame && part->firstFrame != a->firstFrame)))
                            add(at, "One-frame substitution", text(part->libraryItemName));
                        if (part->libraryItemName == a->libraryItemName)
                        {
                            const auto speed = [](auto* x, auto* y, int frames) {
                                return std::hypot(x->transform.tx - y->transform.tx, x->transform.ty - y->transform.ty)
                                    / std::max(1, frames);
                            };
                            const double in = speed(a, part, prev->duration), out = speed(part, b, frame->duration);
                            if (std::max(in, out) > std::max(5.0, 4 * std::min(in, out)))
                                add(at, "Speed change", QString("%1 to %2 px/frame").arg(in, 0, 'f', 1).arg(out, 0, 'f', 1));
                        }
                    }
                }
                continue;
            }
            if (mode == 0)
            {
                if (frame->tweenType != fla::TweenType::None)
                    add(at, frame->tweenType == fla::TweenType::Shape ? "Shape tween" : "Classic tween");
                if (auto* xml = fla::timeline::motionOf(*frame))
                {
                    QXmlStreamReader reader(text(*xml));
                    while (!reader.atEnd())
                    {
                        reader.readNext();
                        if (reader.isStartElement() && reader.name() == QLatin1String("Property") &&
                            reader.attributes().value("enabled") != QLatin1String("0"))
                            add(at, reader.attributes().value("id").toString(), "Motion tween");
                    }
                }
            }
            for (auto* element : frame->elements)
            {
                if (!element)
                    continue;
                auto* instance = dynamic_cast<fla::SymbolInstance*>(element);
                if (instance && !instance->symbol && mode == 1)
                    add(at, "Missing symbol", text(instance->libraryItemName));
                if (mode == 1 || (prev && part && singlePart(prev) &&
                        part->libraryItemName == singlePart(prev)->libraryItemName))
                {
                    auto* base = mode == 0 ? singlePart(prev) : nullptr;
                    const auto& t = element->transform;
                    const auto before = base ? base->transform : fla::Transform();
                    const auto p = fla::TransformParts::of(t), q = fla::TransformParts::of(before);
                    auto value = [&](const char* name, double v, double old) {
                        if (std::abs(v - old) > 1e-4)
                            add(at, name, QString::number(v, 'g', 6));
                    };
                    value("X", t.tx, before.tx);
                    value("Y", t.ty, before.ty);
                    value("Rotation", p.skewY, q.skewY);
                    value("Skew", p.skewX - p.skewY, q.skewX - q.skewY);
                    value("Scale X", p.scaleX, q.scaleX);
                    value("Scale Y", p.scaleY, q.scaleY);
                    if (instance)
                    {
                        value("Alpha", instance->colorTransform.alphaMultiplier * 100,
                            base ? base->colorTransform.alphaMultiplier * 100 : 100);
                        value("Drawing", instance->firstFrame + 1, base ? base->firstFrame + 1 : 1);
                        if (mode == 1 && !instance->filters.empty())
                            add(at, "Filters", QString::number(instance->filters.size()));
                    }
                }
                for (auto* attribute : stacks)
                    for (const auto& entry : fla::behaviors::listOf(*element, attribute))
                    {
                        if (mode == 0 && !entry.enabled)
                            continue;
                        add(at, text(entry.type), attribute);
                        for (const auto& [name, data] : entry.params)
                            if (mode == 1 || entry.keyed(name))
                                add(at, text(entry.type + " / " + name), text(data));
                    }
            }
        }
    }
    if (!rows->topLevelItemCount())
        search->setPlaceholderText("No results on this timeline");
    connect(search, &QLineEdit::textChanged, dialog, [rows](const QString& query) {
        for (int i = 0; i < rows->topLevelItemCount(); ++i)
        {
            auto* row = rows->topLevelItem(i);
            bool show = false;
            for (int c = 0; c < 4; ++c)
                show |= row->text(c).contains(query, Qt::CaseInsensitive);
            row->setHidden(!show);
        }
    });
    connect(rows, &QTreeWidget::itemDoubleClicked, dialog, [=](QTreeWidgetItem* row, int) {
        const auto index = row->data(0, Qt::UserRole).toInt();
        if (editedTimeline() == timeline && index >= 0 && index < static_cast<int>(timeline->layers.size()))
        {
            _timelineView->setCurrentLayer(timeline->layers[index]);
            _player->setCurrentFrame(row->data(1, Qt::UserRole).toInt());
        }
        dialog->accept();
    });
    rows->setColumnWidth(2, 215);
    dialog->resize(680, 430);
    modal::open(dialog);
}

void MainWindow::previewExport(int format)
{
    if (!_flaDocument || !_flaDocument->document || !_phoenixView)
        return;
    QTemporaryDir folder;
    if (!folder.isValid())
        return modal::warning(this, "Export Preview", "Could not create a temporary folder.");
    auto& document = *_flaDocument->document;
    const QStringList formats{"FLA for Other Apps", "HTML5", "Lottie"};
    QStringList notes;
    QString error;
    bool ok = false;
    QImage source, result;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    if (format == 0)
    {
        int baked = 0;
        const auto path = folder.filePath("preview.fla");
        ok = writeForOtherApps(path, error, &baked, &notes);
        if (ok)
        {
            notes.prepend(QString("Layers baked by the behavior pass: %1").arg(baked));
            auto* timeline = editedTimeline();
            auto it = std::find(document.timelines.begin(), document.timelines.end(), timeline);
            if (timeline && it != document.timelines.end())
            {
                FLAParser parser;
                std::unique_ptr<fla::FLADocument> copy(parser.parse(path.toStdString()));
                size_t index = it - document.timelines.begin();
                if (copy && copy->document && index < copy->document->timelines.size())
                {
                    Player player;
                    PhoenixView view(&player);
                    view.setDocument(copy.get());
                    const QRectF area(0, 0, document.width, document.height);
                    const double scale = std::min(1.0, 360.0 / std::max({1.0, area.width(), area.height()}));
                    const int at = _player->currentFrame();
                    source = _phoenixView->renderTimelineFrame(timeline, at, area, scale);
                    result = view.renderTimelineFrame(copy->document->timelines[index], at, area, scale);
                    view.setDocument(nullptr);
                    if (!source.isNull() && source.size() == result.size())
                    {
                        int count = 0;
                        for (int y = 0; y < source.height(); ++y)
                            for (int x = 0; x < source.width(); ++x)
                                count += source.pixel(x, y) != result.pixel(x, y);
                        notes.append(QString("Frame %1. %2 preview pixels differ. Original on the left, "
                            "export reopened in Phoenix on the right. Other editors may render it differently.")
                            .arg(at + 1).arg(count));
                    }
                }
                else
                    notes.append("Could not reopen the converted scene for comparison.");
            }
        }
    }
    else if (format == 1)
    {
        Html5Publish::Settings settings;
        settings.page = folder.filePath("preview.html");
        settings.source = _documentPath;
        QStringList written;
        ok = publishHtml5(settings, written, notes, error);
    }
    else
        ok = LottieExport::write(*_phoenixView, document, folder.filePath("preview.json"), notes, error);
    QApplication::restoreOverrideCursor();
    _phoenixView->clearCaches();
    _phoenixView->update();
    if (!ok)
        return modal::warning(this, "Export Preview", error);
    QDirIterator files(folder.path(), QDir::Files, QDirIterator::Subdirectories);
    qint64 total = 0;
    int count = 0;
    while (files.hasNext())
    {
        files.next();
        total += files.fileInfo().size();
        ++count;
    }
    auto* dialog = report(this, formats.at(format) + " Preview",
        QString("Trial export with %1 file(s), %2 total. Temporary files are discarded.").arg(count)
            .arg(QLocale().formattedDataSize(total)));
    auto* layout = static_cast<QVBoxLayout*>(dialog->layout());
    if (!source.isNull() && !result.isNull())
    {
        auto* pair = new QHBoxLayout;
        for (const auto* image : {&source, &result})
        {
            auto* picture = new QLabel;
            picture->setPixmap(QPixmap::fromImage(*image));
            pair->addWidget(picture);
        }
        layout->insertLayout(1, pair);
    }
    auto* info = new QPlainTextEdit(notes.isEmpty() ? "The exporter reported no warnings." : notes.join("\n"));
    info->setReadOnly(true);
    layout->insertWidget(layout->count() - 1, info);
    dialog->resize(600, 340);
    modal::open(dialog);
}

void MainWindow::compareNodeImages()
{
    auto* timeline = editedTimeline();
    auto graph = timeline ? fla::nodegraph::of(*timeline) : nullptr;
    if (!_phoenixView || !graph || graph->nodes.empty())
        return modal::information(this, "Compare Nodes", "Create a node graph on this timeline first.");
    auto* dialog = report(this, "Compare Nodes", "Choose two stages of the composite at the current frame.");
    auto* pair = new QHBoxLayout;
    static_cast<QVBoxLayout*>(dialog->layout())->insertLayout(1, pair);
    QMap<int, QString> problems;
    const auto pictures = _phoenixView->nodePictures(timeline, *graph, QSize(360, 240), &problems);
    for (int i = 0; i < 2; ++i)
    {
        auto* side = new QVBoxLayout;
        auto* pick = new QComboBox;
        auto* image = new QLabel;
        image->setAlignment(Qt::AlignCenter);
        image->setMinimumSize(260, 160);
        for (const auto& node : graph->nodes)
            pick->addItem(QString("%1  %2").arg(node.id).arg(text(node.label.empty() ? node.type() : node.label)), node.id);
        side->addWidget(pick);
        side->addWidget(image);
        pair->addLayout(side);
        auto show = [=]() {
            const int id = pick->currentData().toInt();
            if (pictures.value(id).isNull())
                image->setText(problems.value(id, "No preview available"));
            else
                image->setPixmap(QPixmap::fromImage(pictures.value(id)));
        };
        connect(pick, &QComboBox::currentIndexChanged, dialog, show);
        if (i)
            pick->setCurrentIndex(std::max(0, pick->findData(graph->output())));
        show();
    }
    modal::open(dialog);
}

void MainWindow::stackPreset(bool save, bool graph)
{
    auto* timeline = editedTimeline();
    auto* item = _selection.single();
    if (!timeline)
        return;
    const bool symbol = dynamic_cast<fla::SymbolInstance*>(item) != nullptr;
    const bool shape = dynamic_cast<fla::Shape*>(item) != nullptr;
    if (!graph && !symbol && !shape && !dynamic_cast<fla::StaticText*>(item))
        return modal::information(this, "Animation Presets", "Select a symbol, shape or text field first.");
    const QString key = QString("animationPresets/") + (graph ? "graph" : symbol ? "symbol" : shape ? "shape" : "text");
    auto library = QSettings().value(key).toMap();
    if (save)
    {
        QVariantMap entry;
        if (graph)
        {
            if (const auto g = fla::nodegraph::of(*timeline))
                entry["phoenixNodeGraph"] = text(fla::nodegraph::encode(*g));
        }
        else
            for (const auto& [name, value] : item->extraAttributes)
                if (std::find(std::begin(stacks), std::end(stacks), name) != std::end(stacks))
                    entry[text(name)] = text(value);
        if (entry.isEmpty())
            return modal::information(this, "Animation Presets", "There is no stack or graph to save.");
        return modal::getText(this, "Save Preset", "New preset name", {}, [=](QString name) mutable {
            name = name.trimmed();
            if (name.isEmpty())
                return;
            if (library.contains(name))
                return modal::information(this, "Save Preset", "That name is already in use.");
            library.insert(name, entry);
            QSettings().setValue(key, library);
        });
    }
    if (library.isEmpty())
        return modal::information(this, "Animation Presets", "Save a preset of this type first.");
    modal::getItem(this, "Apply Preset", graph ? "Replace this timeline's graph (layer names must match)" :
        "Replace the selected stack (key times are preserved)", library.keys(), 0, false, [=](const QString& name) {
            if (editedTimeline() != timeline || (!graph && _selection.single() != item))
                return;
            auto& attributes = graph ? timeline->extraAttributes : item->extraAttributes;
            auto after = attributes;
            after.erase(std::remove_if(after.begin(), after.end(), [graph](const auto& a) {
                return graph ? a.first == "phoenixNodeGraph" :
                    std::find(std::begin(stacks), std::end(stacks), a.first) != std::end(stacks);
            }), after.end());
            const auto entry = library.value(name).toMap();
            for (auto it = entry.begin(); it != entry.end(); ++it)
                after.emplace_back(it.key().toStdString(), it.value().toString().toStdString());
            _editContext.commandStack().push(std::make_unique<fla::SetPropertyCommand<decltype(after)>>(
                attributes, attributes, after, "Apply Animation Preset"));
            _phoenixView->clearCaches();
            _phoenixView->update();
        });
}

void MainWindow::instanceOverrides()
{
    auto* item = dynamic_cast<fla::SymbolInstance*>(_selection.single());
    if (!item || !item->symbol || !_flaDocument || !_flaDocument->document)
        return modal::information(this, "Instance Overrides", "Select a symbol on the stage first.");
    if (const auto* frame = dynamic_cast<fla::Frame*>(item->parent))
        if (const auto* layer = dynamic_cast<fla::Layer*>(frame->parent); layer && layer->isLocked())
            return;
    auto* dialog = new QDialog(this);
    dialog->setWindowTitle("Instance Overrides");
    auto* form = new QFormLayout(dialog);
    auto* palette = new QComboBox;
    palette->addItem("Inherit palette", QString());
    auto values = fla::templates::valuesOf(*item);
    const auto colors = fla::palettes::load(*_flaDocument->document);
    for (const auto& p : colors.list)
        palette->addItem(text(p.name), text(p.name));
    auto previous = values.find(fla::templates::paletteKey);
    if (previous != values.end())
    {
        const QString p = text(previous->second);
        if (palette->findData(p) < 0)
            palette->addItem(p + " (missing)", p);
        palette->setCurrentIndex(palette->findData(p));
    }
    form->addRow("Linked colors", palette);
    auto* parts = new QComboBox;
    for (const auto& field : fla::templates::fieldsOf(*item->symbol))
        if (field.kind != fla::templates::Field::Kind::Text)
            parts->addItem(text(field.name));
    form->addRow("Named movie clip", parts);
    const QStringList keys{"x", "y", "scale", "angle"};
    const QStringList labels{"X offset", "Y offset", "Scale (%)", "Turn (degrees)"};
    QList<QDoubleSpinBox*> inputs;
    for (int i = 0; i < keys.size(); ++i)
    {
        auto* box = new QDoubleSpinBox;
        box->setRange(-1000000, 1000000);
        box->setEnabled(parts->count() > 0);
        inputs << box;
        form->addRow(labels[i], box);
    }
    auto* reset = new QPushButton("Reset This Part");
    reset->setEnabled(parts->count() > 0);
    form->addRow(reset);
    form->addRow(new QLabel("Offsets apply to matching clip names inside this instance.\n"
        "Name a movie clip inside the symbol to expose its transform."));
    auto fields = std::make_shared<fla::templates::Values>(values);
    for (int i = 0; i < keys.size(); ++i)
    {
        const double fallback = i == 2 ? 100.0 : 0.0;
        auto key = [=]() { return fla::templates::transformKey(parts->currentText().toStdString(),
            keys[i].toStdString().c_str()); };
        auto show = [=]() {
            const QSignalBlocker block(inputs[i]);
            auto it = fields->find(key());
            inputs[i]->setValue(it != fields->end() ? text(it->second).toDouble() : fallback);
        };
        connect(parts, &QComboBox::currentIndexChanged, dialog, show);
        connect(inputs[i], &QDoubleSpinBox::valueChanged, dialog, [=](double value) {
            if (value == fallback)
                fields->erase(key());
            else
                (*fields)[key()] = QString::number(value, 'g', 12).toStdString();
        });
        connect(reset, &QPushButton::clicked, dialog, [=]() { inputs[i]->setValue(fallback); });
        show();
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    modal::open(dialog, [=](int result) {
        if (result != QDialog::Accepted || _selection.single() != item)
            return;
        fields->erase(fla::templates::paletteKey);
        if (palette->currentIndex() > 0)
            (*fields)[fla::templates::paletteKey] = palette->currentData().toString().toStdString();
        const auto after = fla::templates::withValues(*item, *fields);
        if (item->extraAttributes == after)
            return;
        _editContext.commandStack().push(std::make_unique<fla::SetPropertyCommand<decltype(item->extraAttributes)>>(
            item->extraAttributes, item->extraAttributes, after, "Instance Overrides"));
        _phoenixView->clearCaches();
        _phoenixView->update();
    });
}

void MainWindow::editMotionPath(int command)
{
    fla::Timeline* timeline = nullptr;
    int index = 0;
    if (!_timelineView || !_timelineView->currentLayer(timeline, index) || !timeline ||
        index < 0 || index >= static_cast<int>(timeline->layers.size()))
        return;
    auto* layer = timeline->layers[index];
    auto* key = layer && !layer->isLocked() ? fla::timeline::spanAt(*layer, _player->currentFrame()) : nullptr;
    auto* xml = key ? fla::timeline::motionOf(*key) : nullptr;
    if (!xml)
        return modal::information(this, "Motion Path", "Select an unlocked motion tween first.");
    auto change = [=](double tolerance) {
        if (editedTimeline() != timeline || index >= static_cast<int>(timeline->layers.size()) ||
            timeline->layers[index] != layer || fla::timeline::spanAt(*layer, _player->currentFrame()) != key)
            return;
        auto children = key->extraChildren;
        auto* target = fla::timeline::motionOf(*key);
        if (!target)
            return;
        auto& data = children[target - key->extraChildren.data()];
        if (!fla::motion::editPath(data, static_cast<fla::motion::PathEdit>(command), tolerance))
            return modal::information(this, "Motion Path", "No eligible change. Use at least three position keys. "
                "Reduction needs straight segments. Distance spacing needs movement on each segment.");
        _editContext.commandStack().push(std::make_unique<fla::SetPropertyCommand<decltype(children)>>(
            key->extraChildren, key->extraChildren, children, "Edit Motion Path"));
        _phoenixView->clearCaches();
        _phoenixView->update();
        _timelineView->refreshFrames();
    };
    if (command == 2)
        modal::getDouble(this, "Reduce Position Keys", "Maximum error in pixels", 0.5, 0, 100, 2, change);
    else
        change(0);
}

void MainWindow::rigSetup(bool switchParent)
{
    fla::Timeline* timeline = nullptr;
    int index = 0;
    if (!_timelineView || !_timelineView->currentLayer(timeline, index) || !timeline ||
        index < 0 || index >= static_cast<int>(timeline->layers.size()))
        return;
    auto* current = timeline->layers[index];
    const int start = switchParent ? _player->currentFrame() : 0;
    if (!current || current->isLocked() || current->layerType != fla::Layer::Type::Normal ||
        (switchParent && !fla::InsertKeyframeCommand::keyframeAt(*current, start)))
        return modal::information(this, "Rigging", "Select an unlocked normal layer. Switch parents on a keyframe.");
    auto* dialog = new QDialog(this);
    dialog->setWindowTitle(switchParent ? "Switch Parent at Keyframe" : "Set Up Rig");
    auto* layout = new QVBoxLayout(dialog);
    layout->addWidget(new QLabel(switchParent ?
        "Change the parent from this keyframe onward. Existing key poses stay in place." :
        "Set the parent of each part. Start with one body part per layer.\n"
        "Adjust pivots with Free Transform, then capture poses in Controllers."));
    auto* scroll = new QScrollArea;
    auto* content = new QWidget;
    auto* form = new QFormLayout(content);
    scroll->setWidget(content);
    scroll->setWidgetResizable(true);
    layout->addWidget(scroll);
    std::map<fla::Layer*, QComboBox*> picks;
    for (auto* layer : timeline->layers)
    {
        if (!layer || layer->isLocked() || layer->layerType != fla::Layer::Type::Normal ||
            (switchParent && layer != current))
            continue;
        auto* pick = new QComboBox;
        picks[layer] = pick;
        pick->addItem("Keep existing parenting", -2);
        pick->addItem("No parent", -1);
        for (int i = 0; i < static_cast<int>(timeline->layers.size()); ++i)
        {
            auto* candidate = timeline->layers[i];
            if (candidate && candidate != layer && candidate->layerType == fla::Layer::Type::Normal)
                pick->addItem(QString("%1  %2").arg(i+1).arg(text(candidate->name)), i);
        }
        form->addRow(text(layer->name), pick);
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, dialog, [=]() {
        if (editedTimeline() != timeline)
            return dialog->reject();
        std::map<fla::Layer*, std::set<fla::Layer*>> parents;
        std::map<std::string, fla::Layer*> ids;
        for (auto* layer : timeline->layers)
            if (layer)
                for (const auto& [key, value] : layer->extraAttributes)
                    if (key == "layerRiggingIndex")
                        ids[value] = layer;
        std::map<fla::Layer*, fla::Layer*> changes;
        for (auto* layer : timeline->layers)
        {
            if (!layer)
                continue;
            const auto found = picks.find(layer);
            const int choice = found == picks.end() ? -2 : found->second->currentData().toInt();
            if (choice != -2)
            {
                auto* parent = choice == -1 ? nullptr : timeline->layers[choice];
                changes[layer] = parent;
                if (parent)
                    parents[layer].insert(parent);
                continue;
            }
            for (auto* key : layer->frames)
                if (key && key->index + key->duration > start)
                    for (const auto& [name, value] : key->extraAttributes)
                        if (name == "parentLayerIndex" && ids.count(value))
                            parents[layer].insert(ids[value]);
        }
        std::vector<fla::Layer*> order;
        std::set<fla::Layer*> seen, pending;
        std::function<bool(fla::Layer*)> visit = [&](fla::Layer* layer) {
            if (seen.count(layer))
                return true;
            if (pending.size() > 16 || !pending.insert(layer).second)
                return false;
            for (auto* parent : parents[layer])
                if (!visit(parent))
                    return false;
            pending.erase(layer);
            seen.insert(layer);
            order.push_back(layer);
            return true;
        };
        for (const auto& [layer, parent] : changes)
            if (!visit(layer))
                return modal::warning(dialog, "Rigging", "Choose a shorter hierarchy without parenting loops.");
        auto& stack = _editContext.commandStack();
        stack.beginMacro(switchParent ? "Switch Parent" : "Set Up Rig");
        for (auto* layer : order)
            if (changes.count(layer))
                parentFrom(timeline, layer, changes[layer], start);
        stack.endMacro();
        dialog->accept();
    });
    dialog->resize(470, switchParent ? 185 : 420);
    modal::open(dialog);
}

void MainWindow::jointPatch()
{
    fla::Timeline* timeline = nullptr;
    int index = 0;
    if (!_timelineView || !_timelineView->currentLayer(timeline, index) || !timeline ||
        index <= 0 || index >= static_cast<int>(timeline->layers.size()))
        return modal::information(this, "Joint Patch", "Select the rear limb directly below the front limb.");
    auto* source = timeline->layers[index];
    auto* front = timeline->layers[index-1];
    if (!source || !front || source->layerType != fla::Layer::Type::Normal ||
        front->layerType != fla::Layer::Type::Normal || source->parentLayer != front->parentLayer)
        return modal::information(this, "Joint Patch", "Use two adjacent normal layers in the same folder.");
    for (auto* frame : source->frames)
        if (frame && (frame->tweenType != fla::TweenType::None || !frame->otherTweenType.empty()))
            return modal::information(this, "Joint Patch", "Convert the rear limb to individual drawings first.");
    modal::ask(this, QMessageBox::Question, "Joint Patch",
        "Place a copy of the fills of " + text(source->name) + " above " + text(front->name) +
        "? Use matching flat colors. The patch follows existing parents. Redraw it if the artwork changes.",
        QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Ok, [=](auto answer) {
            if (answer != QMessageBox::Ok || editedTimeline() != timeline || index >= timeline->layers.size() ||
                timeline->layers[index] != source || timeline->layers[index-1] != front)
                return;
            std::unique_ptr<fla::Layer> patch(fla::colorart::newColorLayer(*source));
            patch->name = source->name + " Joint Patch";
            patch->extraAttributes.clear();
            patch->parentLayer = source->parentLayer;
            bool filled = false;
            for (auto* key : patch->frames)
            {
                filled |= !key->elements.empty();
                if (auto* original = fla::InsertKeyframeCommand::keyframeAt(*source, key->index))
                    for (const auto& attr : original->extraAttributes)
                        if (attr.first == "parentLayerIndex")
                            key->extraAttributes.push_back(attr);
            }
            if (!filled)
                return modal::information(this, "Joint Patch", "The rear layer needs filled vector shapes.");
            patch->lastFrame = fla::timeline::layerEnd(*source);
            _editContext.commandStack().push(std::make_unique<fla::AddLayerCommand>(
                timeline, index-1, patch.release(), "Create Joint Patch"));
            _timelineView->refresh();
            _phoenixView->clearCaches();
            _phoenixView->update();
        });
}

namespace {

class TrackPreview : public QLabel
{
public:
    QImage image;
    QPolygon points;

    void paintEvent(QPaintEvent*) override
    {
        if (image.isNull())
            return;
        QPainter painter(this);
        painter.drawImage(rect(), image);
        for (int i = 0; i < points.size(); ++i)
        {
            const QPoint at(points[i].x() * width() / image.width(), points[i].y() * height() / image.height());
            painter.setPen(QPen(Qt::black, 4));
            painter.drawEllipse(at, 7, 7);
            painter.setPen(QPen(Qt::yellow, 2));
            painter.drawEllipse(at, 7, 7);
            painter.drawText(at + QPoint(8, -7), QString::number(i + 1));
        }
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        if (image.isNull())
            return;
        if (event->button() == Qt::RightButton && !points.isEmpty())
            points.removeLast();
        else if (event->button() == Qt::LeftButton && points.size() < 4)
            points << QPoint(int(event->position().x() * image.width() / width()),
                int(event->position().y() * image.height() / height()));
        update();
    }
};

fla::tracking::GrayFrame gray(const QImage& image)
{
    return {image.constBits(), image.width(), image.height(), int(image.bytesPerLine())};
}

} // namespace

void MainWindow::trackReference()
{
    auto* timeline = editedTimeline();
    auto* target = dynamic_cast<fla::SymbolInstance*>(_selection.single());
    auto* key = target ? dynamic_cast<fla::Frame*>(target->parent) : nullptr;
    auto* layer = key ? dynamic_cast<fla::Layer*>(key->parent) : nullptr;
    const int start = _player ? _player->currentFrame() : 0;
    if (!timeline || !layer || layer->parent != timeline || layer->isLocked() || singlePart(key) != target ||
        !target->symbol || key->tweenType != fla::TweenType::None || !key->otherTweenType.empty() ||
        key->index != start || key->duration < 2 || fla::deform::of(*target) ||
        std::any_of(key->extraAttributes.begin(), key->extraAttributes.end(),
            [](const auto& a) { return a.first == "parentLayerIndex"; }))
        return modal::information(this, "Track Reference Video",
            "Select one unparented symbol on its own layer, at the start of a hold of at least two frames. "
            "Use a plain symbol without a deformer.");
    auto imageAt = [this](fla::Layer* guide, int at) -> QImage {
        auto* frame = fla::timeline::spanAt(*guide, at);
        auto* bitmap = frame && frame->elements.size() == 1 ?
            dynamic_cast<fla::BitmapInstance*>(frame->elements[0]) : nullptr;
        if (!bitmap)
            return {};
        return _phoenixView->libraryBitmap(text(bitmap->libraryItemName)).toImage().convertToFormat(QImage::Format_Grayscale8);
    };
    auto* dialog = new QDialog(this);
    dialog->setWindowTitle("Track Reference Video");
    auto* form = new QFormLayout(dialog);
    auto* guide = new QComboBox;
    for (int i = 0; i < static_cast<int>(timeline->layers.size()); ++i)
    {
        auto* candidate = timeline->layers[i];
        if (candidate && candidate->layerType == fla::Layer::Type::Guide && !imageAt(candidate, start).isNull())
            guide->addItem(text(candidate->name), i);
    }
    if (!guide->count())
    {
        delete dialog;
        return modal::information(this, "Track Reference Video", "Import reference video covering this frame first.");
    }
    form->addRow("Bitmap guide", guide);
    auto* preview = new TrackPreview;
    preview->setCursor(Qt::CrossCursor);
    auto* length = new QSpinBox;
    auto* invert = new QCheckBox("Apply inverse motion");
    auto reload = [=]() {
        auto* source = timeline->layers[guide->currentData().toInt()];
        preview->image = imageAt(source, start);
        preview->points.clear();
        preview->setFixedSize(preview->image.size().scaled(620, 370, Qt::KeepAspectRatio));
        preview->update();
        const int count = std::min({1000, key->duration, fla::timeline::layerEnd(*source)-start});
        length->setRange(1, std::max(1, count));
        length->setValue(count);
    };
    connect(guide, &QComboBox::currentIndexChanged, dialog, reload);
    reload();
    form->addRow(preview);
    form->addRow(new QLabel("Click one detail to move, two for rotation and scale, or four around a rectangle\n"
        "for perspective. Use contrasting details away from edges. Right-click to undo a point.\n"
        "Tracks the original imported frames. Keep the guide at its imported position and scale."));
    form->addRow("Frames", length);
    form->addRow(invert);
    auto* status = new QLabel;
    form->addRow(status);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, dialog, [=]() {
        if (editedTimeline() != timeline || _selection.single() != target)
            return dialog->reject();
        const QPolygon origin = preview->points;
        QPolygon now = origin;
        const int count = length->value();
        if (count < 2 || (origin.size() != 1 && origin.size() != 2 && origin.size() != 4))
            return status->setText("Choose 1, 2 or 4 points and at least 2 frames.");
        const auto& base = target->transform;
        const QTransform placed(base.m11, base.m12, base.m21, base.m22, base.tx, base.ty);
        if (!placed.isInvertible())
            return status->setText("The symbol must have nonzero scale.");
        const QRectF bounds = _phoenixView->symbolFramesBounds(target->symbol, 0, 0);
        if (origin.size() == 4 && bounds.isEmpty())
            return status->setText("The symbol needs visible artwork on its first frame.");
        auto* source = timeline->layers[guide->currentData().toInt()];
        // Process one frame per event so Cancel remains available. Leave the
        // document untouched until every requested frame has a valid match.
        auto* timer = new QTimer(dialog);
        auto running = [=](bool active) {
            for (auto* control : std::initializer_list<QWidget*>{guide, preview, length, invert,
                     buttons->button(QDialogButtonBox::Ok)})
                control->setEnabled(!active);
        };
        running(true);
        auto fail = [=](const QString& message) {
            timer->stop();
            timer->deleteLater();
            running(false);
            status->setText(message);
        };
        connect(dialog, &QDialog::finished, timer, &QTimer::stop);
        connect(timer, &QTimer::timeout, dialog, [=, track = std::vector<QTransform>()]() mutable {
            if (editedTimeline() != timeline || _selection.single() != target)
                return dialog->reject();
            const int step = static_cast<int>(track.size()) + 1;
            status->setText(QString("Tracking frame %1 of %2").arg(step+1).arg(count));
            auto image = imageAt(source, start+step);
            for (int j = 0; j < now.size(); ++j)
                if (!fla::tracking::trackPoint(gray(preview->image), gray(image), origin[j].x(), origin[j].y(),
                        now[j].rx(), now[j].ry()))
                    return fail(QString("Lost point %1 at frame %2. Adjust the point or shorten the range.")
                        .arg(j+1).arg(start+step+1));
            QTransform movement;
            if (origin.size() == 4)
            {
                if (!QTransform::quadToQuad(QPolygonF(origin), QPolygonF(now), movement))
                    return fail("Use four distinct points around the perimeter.");
            }
            else
            {
                movement.translate(now[0].x(), now[0].y());
                if (origin.size() == 2)
                {
                    QLineF a(origin[0], origin[1]), b(now[0], now[1]);
                    if (a.length() < 3 || b.length() < 3)
                        return fail("Use two distinct features.");
                    movement.rotate(a.angle() - b.angle());
                    movement.scale(b.length()/a.length(), b.length()/a.length());
                }
                movement.translate(-origin[0].x(), -origin[0].y());
            }
            if (!movement.isInvertible())
                return fail("The tracked points overlap. Choose different details.");
            track.push_back(invert->isChecked() ? movement.inverted() : movement);
            if (step + 1 < count)
                return;
            timer->stop();
            auto& stack = _editContext.commandStack();
            stack.beginMacro("Track Reference Video");
            // Split back to front so later frames never inherit an earlier correction.
            if (count < key->duration)
                stack.push(std::make_unique<fla::InsertKeyframeCommand>(layer, start+count, "End Track"));
            for (int i = count-1; i >= 1; --i)
            {
                auto* split = new fla::InsertKeyframeCommand(layer, start+i, "Track Point");
                stack.push(fla::CommandPtr(split));
                auto* instance = singlePart(split->frame());
                if (!instance)
                    continue;
                const QTransform pose = placed * track[i-1];
                if (origin.size() == 4)
                {
                    auto pin = fla::deform::cornerPinAround(bounds.left(), bounds.top(), bounds.right(), bounds.bottom());
                    const auto local = pose * placed.inverted();
                    for (auto& point : pin.posed)
                    {
                        const QPointF q = local.map(QPointF(point.x, point.y));
                        point = fla::Point(q.x(), q.y());
                    }
                    stack.push(fla::deform::setDeformer(*instance, pin, "Track Perspective"));
                }
                else
                {
                    const fla::Transform transform(pose.m11(), pose.m12(), pose.m21(), pose.m22(), pose.dx(), pose.dy());
                    stack.push(std::make_unique<fla::SetElementTransformCommand>(
                        instance, instance->transform, transform, "Track Motion"));
                }
            }
            stack.endMacro();
            _timelineView->refreshFrames();
            _phoenixView->clearCaches();
            _phoenixView->update();
            dialog->accept();
        });
        timer->start(0);
    });
    modal::open(dialog);
}
