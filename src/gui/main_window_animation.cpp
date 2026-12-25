#include "main_window.h"
#include "../edit/keyframe_tools.h"
#include "../edit/property_links.h"
#include "../jsfl/behavior_frames.h"
#include "behavior_library.h"
#include "../data/bitmap_instance.h"
#include "../data/video_instance.h"
#include "video_frames.h"
#include "../data/shape.h"
#include "../data/symbol.h"
#include "../data/symbol_instance.h"
#include "../edit/behaviors.h"
#include "../edit/controllers.h"
#include "../edit/ik_pose.h"
#include "../edit/camera.h"
#include "controllers_panel.h"
#include <QListWidget>
#include "../edit/color_art.h"
#include "../edit/deformers.h"
#include "../edit/adjustments.h"
#include "../edit/element_commands.h"
#include "../edit/frame_commands.h"
#include "../edit/frame_sound.h"
#include "../edit/layer_commands.h"
#include "../edit/motion_object.h"
#include "../edit/node_graph.h"
#include "../edit/palettes.h"
#include "../edit/point_tracker.h"
#include "../edit/property_command.h"
#include "../edit/shape_operators.h"
#include "../edit/text_animators.h"
#include "../edit/timeline_edit.h"
#include "../edit/transform_parts.h"
#include "../parser/fla_parser.h"
#include "lottie_export.h"
#include "modal.h"
#include "player.h"
#include "sound_timing_dialogs.h"
#include "timeline_audio.h"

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
#include <array>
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

void MainWindow::toggleJointPatch()
{
    fla::Timeline* timeline = nullptr;
    int i = 0;
    if (!_timelineView || !_timelineView->currentLayer(timeline, i) || !timeline ||
        i < 0 || i >= static_cast<int>(timeline->layers.size()))
        return;
    auto* rear = timeline->layers[i];
    if (!rear || rear->isLocked())
        return;
    auto after = rear->extraAttributes;
    after.erase(std::remove_if(after.begin(), after.end(), [](const auto& entry) {
        return entry.first == "phoenixJointPatch";
    }), after.end());
    const bool adding = after == rear->extraAttributes;
    if (adding)
    {
        const auto* front = i > 0 ? timeline->layers[i-1] : nullptr;
        if (!front || front->name.empty() || front->layerType != fla::Layer::Type::Normal ||
            rear->layerType != fla::Layer::Type::Normal || rear->parentLayer != front->parentLayer)
            return modal::information(this, "Live Joint Patch",
                "Select the rear limb directly below the named front limb. Use two normal layers in the same folder.");
        after.emplace_back("phoenixJointPatch", front->name);
    }
    _editContext.commandStack().push(std::make_unique<fla::SetPropertyCommand<decltype(after)>>(
        rear->extraAttributes, rear->extraAttributes, after, "Live Joint Patch"));
    _phoenixView->clearCaches();
    _phoenixView->update();
    statusBar()->showMessage(adding ? "Live joint patch enabled. Keep the two parts adjacent." :
        "Live joint patch removed.", 4500);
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
    std::function<void()> changed;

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
        if (changed)
            changed();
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
    auto* document = _flaDocument ? _flaDocument->document : nullptr;
    if (!timeline || !document)
        return;
    const bool symbolOK = layer && layer->parent == timeline && !layer->isLocked() && singlePart(key) == target &&
        target->symbol && key->tweenType == fla::TweenType::None && key->otherTweenType.empty() &&
        key->index == start && key->duration >= 2 && !fla::deform::of(*target) &&
        std::none_of(key->extraAttributes.begin(), key->extraAttributes.end(),
            [](const auto& a) { return a.first == "parentLayerIndex"; });
    const bool cameraOK = document->currentScene() == timeline && !fla::camera::filmingOf(*timeline);
    if (!symbolOK && !cameraOK)
        return modal::information(this, "Track Reference Video",
            "Select an unparented symbol at the beginning of a plain hold of two frames or more, "
            "or open a scene without a camera to create a camera track.");
    auto* selection = _selection.single();
    auto imageAt = [this](fla::Layer* guide, int at) -> QImage {
        auto* frame = fla::timeline::spanAt(*guide, at);
        auto* bitmap = frame && frame->elements.size() == 1 ?
            dynamic_cast<fla::BitmapInstance*>(frame->elements[0]) : nullptr;
        // A video shows the frame it has reached.
        auto* video = frame && frame->elements.size() == 1 ?
            dynamic_cast<fla::VideoInstance*>(frame->elements[0]) : nullptr;
        if (video && _flaDocument && _flaDocument->document)
            return VideoFrames::shown(*_flaDocument->document, *video, at).convertToFormat(QImage::Format_Grayscale8);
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
    auto* destination = new QComboBox;
    if (symbolOK)
        destination->addItem("Selected symbol", false);
    if (cameraOK)
        destination->addItem("New scene camera", true);
    form->addRow("Apply to", destination);
    auto* invert = new QCheckBox("Stabilize (apply inverse motion)");
    auto* correction = new QSpinBox;
    auto* coords = new QLineEdit;
    coords->setPlaceholderText("x,y x,y");
    auto points = std::make_shared<QMap<int, QPolygon>>();
    auto show = [=]() {
        const int step = correction->value()-start-1;
        preview->image = imageAt(timeline->layers[guide->currentData().toInt()], start+step);
        preview->points = points->value(step);
        QStringList pairs;
        for (const auto& pt : preview->points)
            pairs << QString("%1,%2").arg(pt.x()).arg(pt.y());
        coords->setText(pairs.join(' '));
        preview->update();
    };
    preview->changed = [=]() {
        const int index = correction->value()-start-1;
        if (preview->points.isEmpty())
            points->remove(index);
        else
            points->insert(index, preview->points);
        show();
    };
    connect(coords, &QLineEdit::textChanged, dialog, [=](const QString& value) {
        QPolygon entered;
        for (const auto& pair : value.split(' ', Qt::SkipEmptyParts))
        {
            const auto fields = pair.split(',');
            bool okX = false, okY = false;
            const int x = fields.value(0).toInt(&okX), y = fields.value(1).toInt(&okY);
            if (fields.size() != 2 || !okX || !okY || !preview->image.rect().contains(x, y) || entered.size() >= 4)
            {
                entered.clear();
                break;
            }
            entered << QPoint(x,y);
        }
        preview->points = entered;
        const int index = correction->value()-start-1;
        if (value.trimmed().isEmpty())
            points->remove(index);
        else
            points->insert(index, entered);
        preview->update();
    });
    connect(correction, &QSpinBox::valueChanged, dialog, show);
    connect(length, &QSpinBox::valueChanged, dialog, [=](int count) {
        correction->setRange(start+1, start+count);
    });
    auto reload = [=]() {
        auto* source = timeline->layers[guide->currentData().toInt()];
        points->clear();
        correction->setRange(start+1, start+1);
        show();
        preview->setFixedSize(preview->image.size().scaled(620, 370, Qt::KeepAspectRatio));
        preview->update();
        const int count = std::min({1000, destination->currentData().toBool() ? 1000 : key->duration, fla::timeline::layerEnd(*source)-start});
        length->setRange(1, std::max(1, count));
        length->setValue(count);
        correction->setRange(start+1, start+length->value());
    };
    connect(destination, &QComboBox::currentIndexChanged, dialog, reload);
    connect(guide, &QComboBox::currentIndexChanged, dialog, reload);
    reload();
    form->addRow(preview);
    form->addRow(new QLabel("Click one detail to move, two for rotation and scale, or four around a rectangle\n"
        "for perspective. Use contrasting details away from edges. Right-click to undo a point.\n"
        "Tracks the original imported frames. Keep the guide at its imported position and scale."));
    form->addRow("Frames", length);
    form->addRow(invert);
    form->addRow("Correct frame", correction);
    form->addRow("Points in pixels", coords);
    form->addRow(new QLabel("To correct drift, choose a later frame and mark the same details in order.\n"
        "Clear its points to remove a correction. Cameras accept one or two points."));
    auto* status = new QLabel;
    form->addRow(status);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, dialog, [=]() {
        if (editedTimeline() != timeline || _selection.single() != selection)
            return dialog->reject();
        const bool camera = destination->currentData().toBool();
        const QPolygon origin = points->value(0);
        QPolygon now = origin;
        const int count = length->value();
        if (count < 2 || (origin.size() != 1 && origin.size() != 2 && origin.size() != 4))
            return status->setText("Choose 1, 2 or 4 points and at least 2 frames.");
        if (camera && origin.size() == 4)
            return status->setText("A scene camera needs one or two points.");
        for (auto it = points->cbegin(); it != points->cend(); ++it)
            if (it.key() < count && it.value().size() != origin.size())
                return status->setText(QString("Mark %1 points at frame %2 or clear its correction.")
                    .arg(origin.size()).arg(start+it.key()+1));
        const auto base = camera ? fla::Transform() : target->transform;
        const QTransform placed(base.m11, base.m12, base.m21, base.m22, base.tx, base.ty);
        if (!placed.isInvertible())
            return status->setText("The symbol must have nonzero scale.");
        const QRectF bounds = camera ? QRectF() : _phoenixView->symbolFramesBounds(target->symbol, 0, 0);
        if (origin.size() == 4 && bounds.isEmpty())
            return status->setText("The symbol needs visible artwork on its first frame.");
        auto* source = timeline->layers[guide->currentData().toInt()];
        auto reference = imageAt(source, start);
        QPolygon features = origin;
        // Process one frame per event so Cancel remains available. Leave the
        // document untouched until every requested frame has a valid match.
        auto* timer = new QTimer(dialog);
        auto running = [=](bool active) {
            for (auto* control : std::initializer_list<QWidget*>{guide, preview, length, invert, destination, correction, coords,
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
            if (editedTimeline() != timeline || _selection.single() != selection)
                return dialog->reject();
            const int step = static_cast<int>(track.size()) + 1;
            status->setText(QString("Tracking frame %1 of %2").arg(step+1).arg(count));
            auto image = imageAt(source, start+step);
            if (image.isNull() || image.size() != reference.size())
                return fail("Missing or differently sized reference frame.");
            if (points->contains(step))
            {
                features = now = points->value(step);
                reference = image;
            }
            else
                for (int j = 0; j < now.size(); ++j)
                    if (!fla::tracking::trackPoint(gray(reference), gray(image), features[j].x(), features[j].y(),
                            now[j].rx(), now[j].ry()))
                    {
                        correction->setValue(start+step+1);
                        return fail(QString("Lost point %1. Mark all %2 details here in order and retry.")
                            .arg(j+1).arg(now.size()));
                    }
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
            if (camera)
            {
                if (fla::camera::filmingOf(*timeline))
                    return fail("This scene already has a camera.");
                int frames = start+count;
                for (auto* each : timeline->layers)
                    if (each)
                        frames = std::max(frames, fla::timeline::layerEnd(*each));
                std::unique_ptr<fla::Layer> cameraLayer(fla::camera::newCameraLayer(*timeline, frames,
                    document->width, document->height));
                for (int i = 1; i < count; ++i)
                {
                    const auto& view = track[i-1];
                    fla::camera::State state;
                    if (!fla::camera::matchView(fla::Transform(view.m11(), view.m12(), view.m21(), view.m22(),
                        view.dx(), view.dy()), document->width, document->height, state))
                        return fail("The tracked movement is outside the camera zoom range.");
                    auto* cameraKey = fla::timeline::insertKeyframe(*cameraLayer, start+i, false);
                    if (!cameraKey)
                        return fail("Could not create the camera key.");
                    fla::camera::set(cameraKey->extraAttributes, state);
                }
                stack.push(std::make_unique<fla::AddLayerCommand>(timeline, 0, cameraLayer.release(), "Track Scene Camera"));
                _timelineView->refresh();
                _phoenixView->clearCaches();
                _phoenixView->update();
                return dialog->accept();
            }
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

void MainWindow::smartRig()
{
    auto* timeline = editedTimeline();
    auto* doc = _flaDocument ? _flaDocument->document : nullptr;
    if (!doc || !timeline || !_player)
        return;
    const int start = _player->currentFrame();
    auto* dialog = new QDialog(this);
    dialog->setWindowTitle("Smart Rig");
    auto* form = new QFormLayout(dialog);
    auto* list = new QListWidget;
    list->setDragDropMode(QAbstractItemView::InternalMove);
    for (int i = 0; i < static_cast<int>(timeline->layers.size()); ++i)
    {
        auto* layer = timeline->layers[i];
        if (!layer || layer->layerType != fla::Layer::Type::Normal || layer->isLocked() || layer->name.empty())
            continue;
        auto* key = fla::InsertKeyframeCommand::keyframeAt(*layer, start);
        auto* part = singlePart(key);
        if (!part || !part->symbol || key->tweenType != fla::TweenType::None || !key->otherTweenType.empty() ||
            std::any_of(key->extraAttributes.begin(), key->extraAttributes.end(),
                [](const auto& attr) { return attr.first == "parentLayerIndex"; }) ||
            std::any_of(key->extraChildren.begin(), key->extraChildren.end(),
                [](const auto& child) { return child.find("<IKTree") != std::string::npos; }))
            continue;
        auto* row = new QListWidgetItem(text(layer->name), list);
        row->setData(Qt::UserRole, i);
        row->setCheckState(Qt::Checked);
    }
    if (list->count() < 2)
    {
        delete dialog;
        return modal::information(this, "Smart Rig",
            "Start on a shared keyframe with at least two unparented symbol parts, each on its own unlocked layer.");
    }
    auto* mode = new QComboBox;
    mode->addItems({"Joint sliders and parenting", "IK armature"});
    auto* pin = new QCheckBox("Pin the end joint to its current position");
    pin->setEnabled(false);
    connect(mode, &QComboBox::currentIndexChanged, dialog, [pin](int index) { pin->setEnabled(index == 1); });
    auto* hint = new QLabel;
    hint->setWordWrap(true);
    connect(mode, &QComboBox::currentIndexChanged, dialog, [hint](int index) {
        hint->setText(index ? "Moves these parts to one pose layer and assigns bone names. Use equal holds. "
            "Drag the bones to pose them. Right-click the last bone to change its target." :
            "Adds a rotation control for each joint and parents the chain on this hold.");
    });
    hint->setText("Adds a rotation control for each joint and parents the chain on this hold.");
    form->addRow(new QLabel("Drag to order from root to tip. Uncheck unrelated parts."));
    form->addRow(list);
    form->addRow("Build", mode);
    form->addRow(pin);
    form->addRow(hint);
    auto* message = new QLabel;
    message->setWordWrap(true);
    form->addRow(message);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, dialog, [=]() {
        if (editedTimeline() != timeline || _player->currentFrame() != start)
            return dialog->reject();
        struct Part
        {
            fla::Layer* layer;
            fla::Frame* key;
            fla::SymbolInstance* item;
            QRectF bounds;
            QPointF joint;
            QPointF pivot;
        };
        std::vector<Part> parts;
        for (int i = 0; i < list->count(); ++i)
        {
            auto* row = list->item(i);
            if (row->checkState() != Qt::Checked)
                continue;
            auto* layer = timeline->layers[row->data(Qt::UserRole).toInt()];
            auto* key = fla::InsertKeyframeCommand::keyframeAt(*layer, start);
            auto* item = singlePart(key);
            if (!item || layer->isLocked() || layer->frames.back() != key ||
                (!parts.empty() && parts.front().key->duration != key->duration))
                return message->setText("Use final holds of equal length to avoid changing existing animation.");
            if (std::count_if(timeline->layers.begin(), timeline->layers.end(),
                [layer](auto* other) { return other && other->name == layer->name; }) != 1)
                return message->setText("Give each part a unique layer name.");
            auto box = _phoenixView->elementBounds(item);
            const auto& t = item->transform;
            QTransform matrix(t.m11, t.m12, t.m21, t.m22, t.tx, t.ty);
            if (box.isEmpty() || !matrix.isInvertible())
                return message->setText("Each part needs visible art and nonzero scale.");
            QPointF joint = box.center();
            if (!parts.empty())
            {
                const auto& previous = parts.back().bounds;
                const QRectF overlap = box.intersected(previous);
                if (!overlap.isEmpty())
                    joint = overlap.center();
                else
                    joint = QPointF(std::clamp(previous.center().x(), box.left(), box.right()),
                                    std::clamp(previous.center().y(), box.top(), box.bottom()));
                if (QLineF(joint, parts.back().joint).length() < 0.5)
                    joint = box.center();
                if (QLineF(joint, parts.back().joint).length() < 0.5)
                    return message->setText("Two joints coincide. Reorder the parts or adjust the artwork.");
            }
            parts.push_back({layer, key, item, box, joint, matrix.inverted().map(joint)});
        }
        if (parts.size() < 2 || parts.size() > 16)
            return message->setText("Select between 2 and 16 parts.");
        auto& stack = _editContext.commandStack();
        _phoenixView->flushPendingMerge();
        stack.beginMacro("Smart Rig");
        if (mode->currentIndex() == 1)
        {
            for (size_t i = 1; i < parts.size(); ++i)
            {
                const auto& a = parts[i-1];
                const auto& b = parts[i];
                BoneTool::Link link;
                link.fromFrame = dynamic_cast<fla::Frame*>(a.item->parent);
                link.from = a.item;
                link.head = a.joint;
                link.toFrame = b.key;
                link.to = b.item;
                link.tail = b.joint;
                addBone(link);
            }
            if (pin->isChecked())
            {
                auto* pose = dynamic_cast<fla::Frame*>(parts.back().item->parent);
                if (pose)
                {
                    auto children = pose->extraChildren;
                    for (auto& child : children)
                    {
                        fla::IKArmature arm;
                        if (child.find("<IKTree") == std::string::npos || !arm.parse(child))
                            continue;
                        fla::BoneTarget target;
                        target.point = true;
                        target.at = fla::Point(parts.back().joint.x(), parts.back().joint.y());
                        if (arm.setTarget(static_cast<int>(parts.size())-1, 0, target))
                            child = arm.xml();
                    }
                    if (children != pose->extraChildren)
                        stack.push(std::make_unique<fla::SetPropertyCommand<decltype(children)>>(
                            pose->extraChildren, pose->extraChildren, children, "Pin End Joint"));
                }
            }
        }
        else
        {
            auto controls = fla::controllers::load(*doc);
            for (size_t i = 0; i < parts.size(); ++i)
            {
                auto& p = parts[i];
                auto& point = p.item->transformationPoint;
                stack.push(std::make_unique<fla::SetPropertyCommand<fla::Point>>(point, point,
                    fla::Point(p.pivot.x(), p.pivot.y()), "Place Joint"));
                if (i)
                    parentFrom(timeline, p.layer, parts[i-1].layer, start);
                fla::controllers::Controller control;
                const std::string base = p.layer->name + " turn";
                control.name = base;
                int suffix = 2;
                while (std::any_of(controls.begin(), controls.end(), [&](const auto& c) { return c.name == control.name; }))
                    control.name = base + " " + std::to_string(suffix++);
                control.value = 0.5;
                const double angle = fla::TransformParts::of(p.item->transform).skewY;
                control.bindings.push_back({fla::controllers::nameOf(*doc, timeline),
                    p.layer->name, "jointTurn", angle-90, angle+90});
                controls.push_back(control);
            }
            auto attrs = fla::controllers::saved(*doc, controls);
            stack.push(std::make_unique<fla::SetPropertyCommand<decltype(attrs)>>(
                doc->extraAttributes, doc->extraAttributes, attrs, "Joint Controllers"));
        }
        stack.endMacro();
        _timelineView->refresh();
        _phoenixView->clearCaches();
        _phoenixView->update();
        if (mode->currentIndex() == 0 && _controllers)
            _controllers->showStageControl(_phoenixView);
        dialog->accept();
    });
    modal::open(dialog);
}

namespace {

class ClipBar : public QWidget
{
public:
    int begin = 0, length = 1, first = 0, last = 0, playhead = 0;
    std::function<void(int, int)> changed;
    explicit ClipBar(QWidget* parent) : QWidget(parent)
    {
        setMinimumSize(220, 32);
        setMouseTracking(true);
        setToolTip("Drag the bar to move it or its right edge to change duration.");
    }
    double scale() const { return double(width()) / (last - first + 1); }
    QRectF bar() const { return QRectF((begin-first)*scale(), 3, length*scale(), height()-6); }
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.fillRect(rect(), palette().base());
        p.fillRect(bar(), palette().highlight());
        p.setPen(palette().highlightedText().color());
        p.drawText(bar(), Qt::AlignCenter, QString("%1 - %2").arg(begin+1).arg(begin+length));
        p.setPen(QPen(QColor(255, 109, 76), 2));
        const int x = int((playhead-first+0.5)*scale());
        p.drawLine(x, 0, x, height());
    }
    void mousePressEvent(QMouseEvent* e) override
    {
        if (e->button() != Qt::LeftButton || !bar().adjusted(-2, 0, 2, 0).contains(e->position()))
            return;
        resizeEnd = std::abs(e->position().x() - bar().right()) < 6;
        origin = e->position().x();
        original = resizeEnd ? length : begin;
        dragging = true;
    }
    void mouseMoveEvent(QMouseEvent* e) override
    {
        if (!dragging)
        {
            setCursor(std::abs(e->position().x() - bar().right()) < 6 ? Qt::SizeHorCursor : Qt::OpenHandCursor);
            return;
        }
        int value = original + qRound((e->position().x() - origin) / scale());
        if (resizeEnd)
            length = std::clamp(value, 1, last-begin+1);
        else
            begin = std::clamp(value, first, last-length+1);
        changed(begin, length);
        update();
    }
    void mouseReleaseEvent(QMouseEvent*) override { dragging = false; }
private:
    double origin = 0;
    int original = 0;
    bool dragging = false, resizeEnd = false;
};

} // namespace

void MainWindow::animationLayers()
{
    auto* item = dynamic_cast<fla::SymbolInstance*>(_selection.single());
    auto* frame = item ? dynamic_cast<fla::Frame*>(item->parent) : nullptr;
    auto* layer = frame ? dynamic_cast<fla::Layer*>(frame->parent) : nullptr;
    auto* timeline = editedTimeline();
    if (!layer || !timeline || layer->parent != timeline || layer->isLocked() || frame->duration < 1)
        return modal::information(this, "Animation Layers", "Select a symbol on an unlocked layer.");
    const int first = frame->index, last = first + frame->duration - 1, at = _player->currentFrame();
    auto layers = std::make_shared<std::vector<fla::behaviors::Applied>>(fla::behaviors::of(*item));
    QStringList sources;
    for (auto* other : timeline->layers)
        if (other && other != layer)
            for (auto* key : other->frames)
                if (key)
                    for (auto* element : key->elements)
                        if (auto* source = dynamic_cast<fla::SymbolInstance*>(element))
                            if (!source->name.empty() && !sources.contains(text(source->name)))
                                sources << text(source->name);
    auto* dialog = new QDialog(this);
    dialog->setWindowTitle("Animation Layers");
    auto* layout = new QVBoxLayout(dialog);
    layout->addWidget(new QLabel(QString("Mix named sources on %1, frames %2 to %3. Drag bars to move them or drag their right edges to trim.")
        .arg(text(layer->name)).arg(first+1).arg(last+1)));
    auto* rows = new QTreeWidget;
    rows->setRootIsDecorated(false);
    rows->setHeaderLabels({"Source", "On", "Solo", "Blend", "Channels", "Weight", "Speed", "Fade", "Timeline"});
    for (int col = 0; col < 8; ++col)
        rows->setColumnWidth(col, std::array<int, 8>{150, 38, 42, 90, 92, 85, 85, 64}[col]);
    layout->addWidget(rows);
    auto* note = new QLabel("Weight and speed edits on keyed settings add a key at the playhead. Use Behaviors for curves and source offsets.");
    layout->addWidget(note);
    auto rebuild = [=]() {
        rows->clear();
        for (int i = 0; i < static_cast<int>(layers->size()); ++i)
        {
            auto& data = (*layers)[i];
            if (data.type != "animationlayer")
                continue;
            auto* row = new QTreeWidgetItem(rows);
            row->setData(0, Qt::UserRole, i);
            auto set = [=](const std::string& key, const std::string& value) {
                auto& v = (*layers)[i];
                if (v.keyed(key))
                    v.setKey(key, at, value);
                else
                    v.params[key] = value;
            };
            auto choice = [&](int col, const char* key, QStringList choices) {
                auto* box = new QComboBox;
                const auto value = text(data.valueAt(key, at, col == 0 ? std::string() : choices.value(0).toStdString()));
                if (!choices.contains(value))
                    choices << value;
                box->addItems(choices);
                box->setCurrentText(value);
                rows->setItemWidget(row, col, box);
                connect(box, &QComboBox::currentTextChanged, dialog, [=](const QString& v) { set(key, v.toStdString()); });
            };
            choice(0, "target", sources);
            auto* on = new QCheckBox;
            on->setChecked(data.enabled);
            rows->setItemWidget(row, 1, on);
            connect(on, &QCheckBox::toggled, dialog, [=](bool value) { (*layers)[i].enabled = value; });
            auto* solo = new QCheckBox;
            const auto s = data.valueAt("solo", at, "false");
            solo->setChecked(s == "1" || s == "true");
            rows->setItemWidget(row, 2, solo);
            connect(solo, &QCheckBox::toggled, dialog, [=](bool value) { set("solo", value ? "true" : "false"); });
            choice(3, "mix", {"Add", "Replace"});
            choice(4, "channels", {"All", "Position", "Rotation", "Scale", "Alpha"});
            auto integer = [&](const char* key, int fallback) {
                return text(data.valueAt(key, at, std::to_string(fallback))).toInt();
            };
            auto number = [&](int col, const char* key, int low, int high, int fallback) {
                auto* spin = new QSpinBox;
                spin->setRange(low, high);
                spin->setValue(integer(key, fallback));
                if (col != 7)
                    spin->setSuffix("%");
                rows->setItemWidget(row, col, spin);
                connect(spin, &QSpinBox::valueChanged, dialog, [=](int v) { set(key, std::to_string(v)); });
            };
            number(5, "weight", 0, 100, 100);
            number(6, "rate", -400, 400, 100);
            number(7, "fade", 0, 10000, 0);
            auto* bar = new ClipBar(rows);
            bar->first = first;
            bar->last = last;
            bar->playhead = at;
            bar->begin = std::clamp(integer("clipStart", 0)-1, first, last);
            const int duration = integer("clipLength", 0);
            bar->length = std::clamp(duration > 0 ? duration : last-first+1, 1, last-bar->begin+1);
            bar->changed = [=](int start, int length) {
                set("clipStart", std::to_string(start+1));
                set("clipLength", std::to_string(length));
                rows->setCurrentItem(row);
            };
            rows->setItemWidget(row, 8, bar);
        }
    };
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto* add = buttons->addButton("Add Layer", QDialogButtonBox::ActionRole);
    add->setEnabled(!sources.empty());
    if (sources.empty())
        note->setText("Name a symbol on another layer in Properties to make it available as a motion source.");
    connect(add, &QPushButton::clicked, dialog, [=]() {
        fla::behaviors::Applied entry;
        entry.type = "animationlayer";
        entry.params["target"] = sources.value(0).toStdString();
        layers->push_back(entry);
        rebuild();
        rows->setCurrentItem(rows->topLevelItem(rows->topLevelItemCount()-1));
    });
    for (int direction : {-1, 1, 0})
    {
        auto* button = buttons->addButton(direction < 0 ? "Up" : direction ? "Down" : "Remove", QDialogButtonBox::ActionRole);
        connect(button, &QPushButton::clicked, dialog, [=]() {
            auto* row = rows->currentItem();
            if (!row)
                return;
            const int index = row->data(0, Qt::UserRole).toInt();
            int to = rows->indexOfTopLevelItem(row) + direction;
            if (!direction)
                layers->erase(layers->begin()+index);
            else if (auto* other = rows->topLevelItem(to))
                std::swap((*layers)[index], (*layers)[other->data(0, Qt::UserRole).toInt()]);
            else
                return;
            rebuild();
            rows->setCurrentItem(rows->topLevelItem(std::min(to, rows->topLevelItemCount()-1)));
        });
    }
    layout->addWidget(buttons);
    rebuild();
    rows->setCurrentItem(rows->topLevelItem(0));
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    dialog->resize(1030, 310);
    modal::open(dialog, [=](int result) {
        if (result != QDialog::Accepted || editedTimeline() != timeline || _selection.single() != item ||
            *layers == fla::behaviors::of(*item))
            return;
        auto after = fla::behaviors::withBehaviors(*item, *layers);
        _editContext.commandStack().push(std::make_unique<fla::SetPropertyCommand<decltype(after)>>(
            item->extraAttributes, item->extraAttributes, after, "Edit Animation Layers"));
        _phoenixView->clearCaches();
        _phoenixView->update();
    });
}

void MainWindow::capturePath(bool paste)
{
    const auto clipboard = "motionStroke";
    if (!paste)
    {
        auto* shape = dynamic_cast<fla::Shape*>(_selection.single());
        const auto runs = _phoenixView->strokeRuns(shape);
        if (!shape || runs.size() != 1)
            return modal::information(this, "Copy Stroke as Path", "Select one drawing with a single continuous stroke.");
        const auto& t = shape->transform;
        const auto path = QTransform(t.m11, t.m12, t.m21, t.m22, t.tx, t.ty).map(runs.front().first);
        if (path.length() < 0.01 || path.elementCount() > 10000)
            return modal::information(this, "Copy Stroke as Path", "The stroke must have length and at most 10000 control points.");
        setProperty(clipboard, QVariant::fromValue(path));
        statusBar()->showMessage("Stroke copied. Select a motion tween and choose Apply Stroke to Tween.", 6000);
        return;
    }
    const auto path = property(clipboard).value<QPainterPath>();
    auto* key = currentMotionSpan();
    const auto* layer = key ? dynamic_cast<const fla::Layer*>(key->parent) : nullptr;
    auto* xml = key ? fla::timeline::motionOf(*key) : nullptr;
    fla::MotionObject motion;
    if (path.isEmpty() || !layer || layer->isLocked() || !xml || !motion.parse(*xml) || key->duration < 2)
        return modal::information(this, "Apply Stroke to Tween", "Copy a stroke first, then select an unlocked motion tween.");
    const double rate = _flaDocument->document->frameRate;
    const double end = motion.duration() * (key->duration-1) / std::max(1.0, motion.frames(rate));
    if (end <= 0)
        return;
    const auto base = motion.at(0, rate);
    const QPointF shift = QPointF(base.x, base.y) - QPointF(path.elementAt(0));
    using Key = fla::motion::PropertyKey;
    std::vector<Key> x{Key::at(0, base.x)}, y{Key::at(0, base.y)};
    double distance = 0;
    QPointF last = path.elementAt(0);
    const double total = path.length();
    for (int i = 1; i < path.elementCount(); ++i)
    {
        const auto part = path.elementAt(i);
        if (part.isMoveTo())
            return modal::information(this, "Apply Stroke to Tween", "Use a connected stroke.");
        QPainterPath segment(last);
        const bool cubic = part.isCurveTo() && i+2 < path.elementCount();
        if (cubic)
        {
            segment.cubicTo(part, path.elementAt(i+1), path.elementAt(i+2));
            i += 2;
        }
        else
            segment.lineTo(part);
        last = segment.currentPosition();
        auto length = segment.length();
        if (length < 1e-7)
            continue;
        distance += length;
        const double time = end * distance / total;
        auto a = Key::at(time, last.x()+shift.x()), b = Key::at(time, last.y()+shift.y());
        if (cubic)
        {
            const double third = (time - x.back().time) / 3;
            x.back().nextTime = y.back().nextTime = third;
            x.back().nextValue = part.x + shift.x();
            y.back().nextValue = part.y + shift.y();
            a.previousTime = b.previousTime = -third;
            a.previousValue = path.elementAt(i-1).x + shift.x();
            b.previousValue = path.elementAt(i-1).y + shift.y();
        }
        x.push_back(a);
        y.push_back(b);
    }
    auto after = key->extraChildren;
    auto& changed = after[xml-key->extraChildren.data()];
    if (x.size() < 2 || !fla::motion::setKeysOf(changed, "Motion_X", x) ||
        !fla::motion::setKeysOf(changed, "Motion_Y", y))
        return;
    _editContext.commandStack().push(std::make_unique<fla::SetPropertyCommand<decltype(after)>>(
        key->extraChildren, key->extraChildren, after, "Apply Stroke to Tween"));
    _phoenixView->clearCaches();
    _timelineView->refreshFrames();
    _phoenixView->update();
}

void MainWindow::editStackKeys()
{
    auto* timeline = editedTimeline();
    if (!timeline || !_player)
        return;
    struct Channel
    {
        fla::DOMElement* owner;
        std::string stack;
        size_t index;
        std::string name;
    };
    std::vector<Channel> channels;
    auto* dialog = new QDialog(this);
    dialog->setWindowTitle("Edit Property Keys");
    auto* layout = new QVBoxLayout(dialog);
    layout->addWidget(new QLabel("Select numeric channels. Each edit applies to all keys in the selected rows."));
    auto* rows = new QTreeWidget;
    rows->setRootIsDecorated(false);
    rows->setSelectionMode(QAbstractItemView::ExtendedSelection);
    rows->setHeaderLabels({"Layer / element", "Stack item", "Setting", "Key frames"});
    layout->addWidget(rows);
    auto add = [&](const QString& label, fla::DOMElement* owner, const std::string& stack,
                   size_t index, const fla::behaviors::Applied& item) {
        for (const auto& [key, value] : item.params)
        {
            if (!item.keyed(key))
                continue;
            const auto curve = item.curve(key);
            if (curve.empty() || curve.size() != item.keys(key).size())
                continue;
            QStringList frames;
            for (const auto& point : curve)
                frames << QString::number(point.time + 1);
            new QTreeWidgetItem(rows, {label, QString("%1. %2").arg(index+1).arg(text(item.type)), text(key), frames.join(", ")});
            channels.push_back({owner, stack, index, key});
        }
    };
    for (auto* layer : timeline->layers)
    {
        if (!layer || layer->isLocked())
            continue;
        auto scan = [&](const QString& label, fla::DOMElement* owner, const char* stack) {
            const auto items = fla::behaviors::listOf(*owner, stack);
            for (size_t i = 0; i < items.size(); ++i)
                add(label, owner, stack, i, items[i]);
        };
        scan(text(layer->name), layer, "phoenixAdjustments");
        for (auto* frame : layer->frames)
            if (frame)
                for (size_t i = 0; i < frame->elements.size(); ++i)
                    if (auto* element = frame->elements[i])
                        for (auto* stack : stacks)
                            scan(QString("%1 / F%2 #%3").arg(text(layer->name)).arg(frame->index+1).arg(i+1), element, stack);
    }
    const auto graph = fla::nodegraph::of(*timeline);
    if (graph)
        for (size_t i = 0; i < graph->nodes.size(); ++i)
            add("Node graph", timeline, "phoenixNodeGraph", i, graph->nodes[i].applied);
    if (channels.empty())
    {
        delete dialog;
        return modal::information(this, "Edit Property Keys", "Key a numeric setting on an unlocked stack or node first.");
    }
    for (int i = 0; i < 3; ++i)
        rows->resizeColumnToContents(i);
    rows->setCurrentItem(rows->topLevelItem(0));
    auto* form = new QFormLayout;
    layout->addLayout(form);
    auto* operation = new QComboBox;
    operation->addItems({"Ease in and out", "Linear", "Reverse", "Shift", "Stagger in row order", "Stretch from first key"});
    form->addRow("Operation", operation);
    auto* amount = new QDoubleSpinBox;
    auto* label = new QLabel;
    form->addRow(label, amount);
    auto change = [=](int i) {
        const bool enabled = i == 0 || i >= 3;
        label->setVisible(enabled);
        amount->setVisible(enabled);
        label->setText(i == 0 ? "Influence (%)" : i == 5 ? "Duration (%)" : "Frames");
        amount->setDecimals(i == 0 ? 2 : 0);
        amount->setRange(i == 0 ? 0 : i == 5 ? 1 : -100000, i == 0 ? 50 : i == 5 ? 10000 : 100000);
        amount->setValue(i == 0 ? 33.33 : i == 5 ? 150 : 2);
    };
    connect(operation, &QComboBox::currentIndexChanged, dialog, change);
    change(0);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    dialog->resize(720, 440);
    modal::open(dialog, [=](int result) {
        if (result != QDialog::Accepted || editedTimeline() != timeline)
            return;
        using Attributes = decltype(timeline->extraAttributes);
        std::map<fla::DOMElement*, Attributes> changes;
        auto updated = graph ? *graph : fla::nodegraph::Graph();
        int index = 0;
        for (int i = 0; i < rows->topLevelItemCount(); ++i)
        {
            if (!rows->topLevelItem(i)->isSelected())
                continue;
            const auto& channel = channels[i];
            auto& attributes = changes.try_emplace(channel.owner, channel.owner->extraAttributes).first->second;
            auto apply = [&](auto& item) {
                return fla::behaviors::editKeys(item, channel.name,
                    static_cast<fla::behaviors::KeyEdit>(operation->currentIndex()), amount->value(), index++);
            };
            bool valid = false;
            if (channel.owner == timeline)
                valid = apply(updated.nodes[channel.index].applied);
            else
                for (auto& [name, encoded] : attributes)
                    if (name == channel.stack)
                    {
                        auto list = fla::behaviors::decode(encoded);
                        valid = channel.index < list.size() && apply(list[channel.index]);
                        encoded = fla::behaviors::encode(list);
                        break;
                    }
            if (!valid)
                return modal::warning(this, "Edit Property Keys", "This edit would overlap keys or put them before frame 1. Nothing changed.");
        }
        if (changes.count(timeline))
            changes[timeline] = fla::nodegraph::withGraph(*timeline, &updated);
        auto& stack = _editContext.commandStack();
        stack.beginMacro("Edit Property Keys");
        for (const auto& [owner, after] : changes)
            if (owner->extraAttributes != after)
                stack.push(std::make_unique<fla::SetPropertyCommand<Attributes>>(owner->extraAttributes,
                    owner->extraAttributes, after, "Edit Property Keys"));
        stack.endMacro();
        _phoenixView->clearCaches();
        _phoenixView->update();
    });
}

namespace {

/// How many frames \a timeline has.
int lengthOf(const fla::Timeline& timeline)
{
    int length = 1;
    for (const auto* layer : timeline.layers)
        for (const auto* frame : layer ? layer->frames : std::vector<fla::Frame*>())
            if (frame)
                length = std::max(length, frame->index + std::max(frame->duration, 1));
    return length;
}

/// The whole of \a scene's sound, then each layer's that has one.
std::vector<SoundSource> soundSources(const fla::Timeline& scene, TimelineAudio* audio)
{
    const int last = lengthOf(scene) - 1;
    const auto mix = [audio, last](const fla::Layer* only) {
        return [audio, last, only]() -> std::shared_ptr<const PcmBuffer> {
            auto heard = std::make_shared<PcmBuffer>();
            heard->samples = audio->mixdown(0, last, true, only);
            return heard;
        };
    };
    std::vector<SoundSource> sources{{"All sounds", mix(nullptr)}};
    for (const auto* layer : scene.layers)
        if (layer && std::any_of(layer->frames.begin(), layer->frames.end(), [](const fla::Frame* frame) {
                if (!frame)
                    return false;
                const auto sound = fla::frame_sound::read(*frame);
                return !sound.name.empty() && sound.sync != "stop";
            }))
            sources.push_back({"Layer: " + text(layer->name), mix(layer)});
    return sources;
}

/// The frames labeled on \a layer.
std::vector<int> labeledFrames(const fla::Layer& layer)
{
    std::vector<int> out;
    for (const auto* frame : layer.frames)
        if (frame && !frame->name.empty() && (frame->labelType.empty() || frame->labelType == "name"))
            out.push_back(frame->index);
    return out;
}

} // namespace

void MainWindow::soundMarkers()
{
    auto* scene = editedTimeline();
    auto* doc = _flaDocument ? _flaDocument->document : nullptr;
    if (!scene || !doc || !_timelineAudio || !_player || doc->currentScene() != scene)
        return modal::information(this, "Sound Markers", "Open the scene containing the soundtrack.");
    const auto sources = soundSources(*scene, _timelineAudio);
    // A guide layer these markers made before.
    const auto layerFor = [scene](const QString& label) {
        for (size_t i = 0; i < scene->layers.size(); ++i)
            if (const auto* layer = scene->layers[i]; layer && layer->layerType == fla::Layer::Type::Guide &&
                !label.isEmpty() && layer->name == label.toStdString() + " markers")
                return static_cast<int>(i);
        return -1;
    };
    auto* dialog = new SoundMarkersDialog(sources, doc->frameRate, lengthOf(*scene), _player->currentFrame(),
        [layerFor](const QString& label) { return layerFor(label) >= 0; }, this);
    modal::open(dialog, [=, this](int result) {
        if (result != QDialog::Accepted || editedTimeline() != scene)
            return;
        auto* layer = fla::newLayerFor(*scene, false);
        layer->name = dialog->label().toStdString() + " markers";
        layer->autoNamed = false;
        layer->layerType = fla::Layer::Type::Guide;
        for (const auto& marker : dialog->markers())
            if (auto* key = fla::timeline::insertKeyframe(*layer, marker.frame, true); key && !marker.label.isEmpty())
            {
                key->name = marker.label.toStdString();
                key->labelType = "name";
            }
        const int old = dialog->replaces() ? layerFor(dialog->label()) : -1;
        auto& stack = _editContext.commandStack();
        stack.beginMacro("Sound Markers");
        if (old >= 0)
            stack.push(std::make_unique<fla::RemoveLayerCommand>(scene, old, "Sound Markers"));
        stack.push(std::make_unique<fla::AddLayerCommand>(scene, std::max(0, old), layer, "Sound Markers"));
        stack.endMacro();
        _timelineView->refreshFrames();
    });
}

void MainWindow::soundToKeys()
{
    auto* scene = editedTimeline();
    auto* doc = _flaDocument ? _flaDocument->document : nullptr;
    if (!scene || !doc || !_timelineAudio || !_player || doc->currentScene() != scene)
        return modal::information(this, "Sound to Keys", "Open the scene containing the soundtrack.");
    struct Place
    {
        fla::DOMElement* owner;
        std::string stack;
        /// Which of the stack; past its end for a Slider Control to add.
        size_t index;
        std::string setting;
    };
    std::vector<Place> places;
    std::vector<SoundTarget> targets;
    const int now = _player->currentFrame();
    auto& engine = BehaviorLibrary::instance().engine();
    const auto add = [&](fla::DOMElement* owner, const std::string& stack, const QString& name, int first, int last) {
        const auto items = fla::behaviors::listOf(*owner, stack);
        for (size_t i = 0; i < items.size(); ++i)
        {
            const std::string& type = items[i].type;
            const auto* definition = stack == "phoenixBehaviors" ? engine.find(type) :
                stack == "phoenixShapeOperators" ? fla::shapeops::find(type) :
                stack == "phoenixTextAnimators" ? fla::textanim::find(type) : fla::compositing::find(type);
            if (!definition)
                continue;
            for (const auto& spec : definition->params)
            {
                if (spec.type != "number" && spec.type != "angle" && spec.type != "percent")
                    continue;
                const double has = QString::fromStdString(items[i].valueAt(spec.name, now, std::to_string(spec.value))).toDouble();
                SoundTarget to;
                to.name = QString("%1 / %2. %3 / %4").arg(name).arg(i + 1).arg(text(definition->name), text(spec.label));
                to.min = spec.min;
                to.max = spec.max;
                to.low = has;
                // Twice as much, or a tenth of what it may be from nothing.
                to.high = has != 0.0 ? has * 2.0 : std::min(100.0, spec.max / 10.0);
                to.high = std::clamp(to.high, spec.min, spec.max);
                if (to.high == to.low)
                    to.low = std::clamp(has / 2.0, spec.min, spec.max);
                to.first = first;
                to.last = last;
                targets.push_back(to);
                places.push_back({owner, stack, i, spec.name});
            }
        }
        if (stack == "phoenixBehaviors" && dynamic_cast<fla::SymbolInstance*>(owner))
        {
            SoundTarget to;
            to.name = name + " / New Slider Control";
            to.min = -10000;
            to.max = 10000;
            to.first = first;
            to.last = last;
            targets.push_back(to);
            places.push_back({owner, stack, items.size(), "value"});
        }
    };
    const auto& chosen = _selection.elements();
    for (bool selected : {true, false})
    {
        for (auto* layer : scene->layers)
        {
            if (!layer || layer->isLocked())
                continue;
            auto* frame = fla::timeline::spanAt(*layer, now);
            for (auto* element : frame ? frame->elements : std::vector<fla::Element*>())
            {
                if (!element || (selected && std::find(chosen.begin(), chosen.end(), element) == chosen.end()))
                    continue;
                QString name = text(layer->name);
                if (const auto* instance = dynamic_cast<const fla::SymbolInstance*>(element))
                    name += " / " + text(instance->name.empty() ? instance->libraryItemName : instance->name);
                for (auto* stack : stacks)
                    add(element, stack, name, frame->index, frame->index + std::max(frame->duration, 1) - 1);
            }
            if (!selected && fla::compositing::isAdjustment(*layer))
                add(layer, fla::compositing::kAdjustments, text(layer->name), 0, lengthOf(*scene) - 1);
        }
        // With nothing selected, or nothing in it to key, everything here.
        if (!targets.empty())
            break;
    }
    if (targets.empty())
        return modal::information(this, "Sound to Keys",
            "There is nothing here to key. Put the playhead on a symbol instance, or on something with effects, "
            "shape operators or letter animators.");
    auto* dialog = new SoundKeysDialog(soundSources(*scene, _timelineAudio), targets, doc->frameRate, lengthOf(*scene), now, this);
    modal::open(dialog, [=, this](int result) {
        if (result != QDialog::Accepted || editedTimeline() != scene || dialog->target() < 0 || dialog->keys().empty())
            return;
        const Place& to = places[static_cast<size_t>(dialog->target())];
        auto items = fla::behaviors::listOf(*to.owner, to.stack);
        if (to.index >= items.size())
        {
            fla::behaviors::Applied slider;
            slider.type = "slidercontrol";
            slider.params["name"] = "Sound";
            items.push_back(slider);
        }
        auto& params = items[to.index].params;
        params.erase("@link." + to.setting);
        std::string keyed;
        for (const auto& [frame, value] : dialog->keys())
            keyed += (keyed.empty() ? "@" : ";") + std::to_string(frame) + "=" +
                QString::number(std::round(value * 1000.0) / 1000.0, 'g', 10).toStdString();
        params[to.setting] = keyed;
        const auto after = fla::behaviors::withList(*to.owner, to.stack, items);
        using Attributes = std::remove_const_t<decltype(after)>;
        _editContext.commandStack().push(std::make_unique<fla::SetPropertyCommand<Attributes>>(
            to.owner->extraAttributes, to.owner->extraAttributes, after, "Sound to Keys"));
        _editContext.commandStack().breakMergeChain();
        _phoenixView->clearCaches();
        _phoenixView->update();
        updateSelectionState();
        statusBar()->showMessage(QString("Wrote %1 keys.").arg(dialog->keys().size()), 4000);
    });
}

void MainWindow::snapKeyframesToMarkers()
{
    auto* timeline = editedTimeline();
    if (!timeline || !_timelineView)
        return;
    std::vector<fla::Layer*> labeled;
    for (auto* layer : timeline->layers)
        if (layer && !labeledFrames(*layer).empty())
            labeled.push_back(layer);
    if (labeled.empty())
        return modal::information(this, "Snap Keyframes to Markers",
            "There are no frame labels here. Sound Markers makes them from a sound, or label frames by hand.");
    // The frames selected, by layer; one frame alone is only where the
    // playhead was put, and stands for its whole layer.
    std::map<fla::Layer*, std::vector<std::pair<int, int>>> ranges;
    const FrameSelection chosen = _timelineView->frameSelection();
    const auto editable = [timeline](const fla::Layer* wanted) -> fla::Layer* {
        for (auto* layer : timeline->layers)
            if (layer == wanted && layer && !layer->isLocked())
                return layer;
        return nullptr;
    };
    const bool several = chosen.last > chosen.first || chosen.layers.size() > 1 || !chosen.cells.empty();
    if (several)
    {
        for (const auto* each : chosen.layers)
            if (auto* layer = editable(each))
                ranges[layer].push_back({chosen.first, chosen.last});
        for (const auto& [each, frame] : chosen.cells)
            if (auto* layer = editable(each))
                ranges[layer].push_back({frame, frame});
    }
    else
    {
        fla::Timeline* current = nullptr;
        int index = 0;
        if (_timelineView->currentLayer(current, index) && current == timeline && index >= 0 &&
            index < static_cast<int>(timeline->layers.size()))
            if (auto* layer = editable(timeline->layers[static_cast<size_t>(index)]))
                ranges[layer].push_back({0, lengthOf(*timeline) - 1});
    }
    if (ranges.empty())
        return modal::information(this, "Snap Keyframes to Markers", "Select frames on an unlocked layer first.");

    auto* dialog = new QDialog(this);
    dialog->setWindowTitle("Snap Keyframes to Markers");
    auto* form = new QFormLayout(dialog);
    auto* note = new QLabel(several ? QString("Moves the keyframes in the selected frames onto the nearest frame label.") :
        QString("Moves the keyframes of %1 onto the nearest frame label.").arg(text(ranges.begin()->first->name)));
    note->setWordWrap(true);
    form->addRow(note);
    auto* markers = new QComboBox;
    for (const auto* layer : labeled)
        markers->addItem(QString("%1 (%2)").arg(text(layer->name)).arg(labeledFrames(*layer).size()));
    for (size_t i = 0; i < labeled.size(); ++i)
        if (labeled[i]->layerType == fla::Layer::Type::Guide)
        {
            markers->setCurrentIndex(static_cast<int>(i));
            break;
        }
    form->addRow("Labels on", markers);
    auto* reach = new QSpinBox;
    reach->setRange(1, 1000);
    reach->setValue(3);
    reach->setSuffix(" frames");
    form->addRow("No further than", reach);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    modal::open(dialog, [=, this](int result) {
        if (result != QDialog::Accepted || editedTimeline() != timeline || markers->currentIndex() < 0)
            return;
        fla::Layer* from = labeled[static_cast<size_t>(markers->currentIndex())];
        const std::vector<int> marks = labeledFrames(*from);
        const int within = reach->value();
        auto& stack = _editContext.commandStack();
        int moved = 0;
        stack.beginMacro("Snap Keyframes to Markers");
        for (const auto& [layer, runs] : ranges)
        {
            if (layer == from)
                continue;
            auto count = std::make_shared<int>(0);
            stack.push(std::make_unique<fla::EditFramesCommand>(std::vector<fla::Layer*>{layer}, "Snap Keyframes to Markers",
                [layer = layer, runs = runs, marks, within, count](std::vector<fla::Frame*>&) {
                    *count = 0;
                    for (const auto& [first, last] : runs)
                        *count += fla::audio::snapKeyframes(*layer, marks, first, last, within);
                    if (*count)
                        fla::timeline::fitMotionSpans(*layer);
                }));
            moved += *count;
        }
        stack.endMacro();
        if (!moved)
            stack.discardLast();
        statusBar()->showMessage(moved ? QString("Moved %1 keyframe%2.").arg(moved).arg(moved == 1 ? "" : "s") :
            QString("No keyframe to move is within %1 frames of a label.").arg(within), 4500);
        _timelineView->refreshFrames();
        _phoenixView->clearCaches();
        _phoenixView->update();
    });
}

void MainWindow::fitFramesToSound()
{
    auto* doc = _flaDocument ? _flaDocument->document : nullptr;
    fla::Timeline* timeline = nullptr;
    int index = 0;
    if (!doc || !_timelineAudio || !_timelineView || !_player || !_timelineView->currentLayer(timeline, index) || !timeline ||
        index < 0 || index >= static_cast<int>(timeline->layers.size()))
        return;
    auto* layer = timeline->layers[static_cast<size_t>(index)];
    auto* frame = layer && !layer->isLocked() ? fla::timeline::spanAt(*layer, _player->currentFrame()) : nullptr;
    const size_t samples = _timelineAudio->lengthOf(frame);
    if (!samples)
    {
        statusBar()->showMessage("Fit Frames to Sound: put the playhead on an unlocked layer's sound that does not loop.", 5000);
        return;
    }
    const int needed = static_cast<int>(std::ceil(static_cast<double>(samples) * doc->frameRate / PcmBuffer::kRate - 1e-6));
    const int more = needed - std::max(frame->duration, 1);
    if (more <= 0)
    {
        statusBar()->showMessage(QString("The sound is %1 frames long and already fits.").arg(needed), 5000);
        return;
    }
    const int end = frame->index + std::max(frame->duration, 1) - 1;
    _editContext.commandStack().push(std::make_unique<fla::EditFramesCommand>(std::vector<fla::Layer*>{layer},
        "Fit Frames to Sound", [layer, end, more](std::vector<fla::Frame*>&) {
            fla::timeline::insertFrames(*layer, end, more);
        }));
    _editContext.commandStack().breakMergeChain();
    _timelineView->refreshFrames();
    statusBar()->showMessage(QString("Added %1 frames: the sound is %2 long.").arg(more).arg(needed), 4500);
}

void MainWindow::checkMotion()
{
    auto* timeline = editedTimeline();
    if (!timeline || !_player || !_flaDocument || !_flaDocument->document)
        return;
    const int now = _player->currentFrame();
    auto* dialog = report(this, "Check Motion", QString("Links, triggers and behavior stacks on frame %1. Times include script evaluation.").arg(now+1));
    auto* rows = new QTreeWidget;
    rows->setRootIsDecorated(false);
    rows->setHeaderLabels({"Layer", "Stack", "Copies", "ms", "Diagnostics"});
    static_cast<QVBoxLayout*>(dialog->layout())->insertWidget(1, rows);
    auto& engine = BehaviorLibrary::instance().engine();
    std::set<std::string> labels;
    for (auto* layer : timeline->layers)
        if (layer)
            for (auto* frame : layer->frames)
                if (frame && !frame->name.empty())
                    labels.insert(frame->name);
    for (auto* layer : timeline->layers)
    {
        if (!layer)
            continue;
        auto inspect = [&](fla::DOMElement* owner, const std::string& key) {
            const auto items = fla::behaviors::listOf(*owner, key);
            if (items.empty())
                return;
            QElapsedTimer timer;
            timer.start();
            std::string error;
            QString count;
            QStringList warnings;
            if (auto* symbol = dynamic_cast<fla::SymbolInstance*>(owner); symbol && key == "phoenixBehaviors")
            {
                for (const auto& item : items)
                {
                    if (!engine.find(item.type))
                        warnings << "Missing script " + text(item.type);
                    const auto trigger = item.valueAt("@trigger", now, "");
                    if (!trigger.empty() && !labels.count(trigger))
                        warnings << "Missing label " + text(trigger);
                }
                const auto copies = fla::behaviors::evaluateOn(engine, *symbol, symbol->transform, now,
                    _flaDocument->document->frameRate, &error);
                count = QString::number(copies.size());
                if (copies.size() >= 5000)
                    warnings << "Copy limit reached";
            }
            else
                fla::links::resolve(*owner, items, now, &error);
            if (!error.empty())
                warnings << text(error);
            new QTreeWidgetItem(rows, {text(layer->name), text(key.substr(7)), count,
                QString::number(timer.nsecsElapsed()/1e6, 'f', 2), warnings.isEmpty() ? "OK" : warnings.join(", ")});
        };
        inspect(layer, "phoenixAdjustments");
        if (auto* frame = fla::timeline::spanAt(*layer, now))
            for (auto* element : frame->elements)
                if (element)
                    for (auto* key : stacks)
                        inspect(element, key);
    }
    if (const auto graph = fla::nodegraph::of(*timeline))
        for (const auto& node : graph->nodes)
        {
            std::string error;
            fla::links::resolve(*timeline, {node.applied}, now, &error);
            if (!error.empty())
                new QTreeWidgetItem(rows, {"Node graph", text(node.type()), "", "", text(error)});
        }
    for (int i = 0; i < 5; ++i)
        rows->resizeColumnToContents(i);
    dialog->resize(760, 420);
    modal::open(dialog);
}
