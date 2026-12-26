#include "main_window.h"

// Laying out and data: data tables and the files they follow, backgrounds
// pinned round words, objects in a grid, and layout guides.

#include "arrange_panels.h"
#include "behaviors_panel.h"
#include "data_tables_dialog.h"
#include "modal.h"
#include "phoenix_view.h"

#include "../data/document.h"
#include "../data/frame.h"
#include "../data/layer.h"
#include "../data/static_text.h"
#include "../data/symbol_instance.h"
#include "../data/timeline.h"
#include "../edit/guide_command.h"
#include "../edit/layout_grid.h"
#include "../edit/property_command.h"
#include "../edit/templates.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QFormLayout>
#include <QLabel>
#include <QSettings>
#include <QSpinBox>
#include <QStatusBar>
#include <QTimer>

#include <algorithm>
#include <cmath>

namespace {

using Attributes = std::vector<std::pair<std::string, std::string>>;

/// Folds one refresh after another into one step.
constexpr int kMergeRefresh = 7302;

QDoubleSpinBox* pixels(QWidget* parent, double value, double least, double most)
{
    auto* box = new QDoubleSpinBox(parent);
    box->setRange(least, most);
    box->setDecimals(1);
    box->setSuffix(" px");
    box->setValue(value);
    return box;
}

QDialogButtonBox* okCancel(QDialog* dialog)
{
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    return buttons;
}

} // namespace

void MainWindow::editDataTables()
{
    if (!_flaDocument || !_flaDocument->document)
        return;
    const fla::FLADocument* asked = _flaDocument;
    data_dialogs::editTables(this, fla::tables::of(*_flaDocument->document), _documentPath,
        [this, asked](const std::vector<fla::tables::Table>& tables) {
            if (_flaDocument != asked)
                return;
            setDataTables(tables, "Data Tables", -1);
            _editContext.commandStack().breakMergeChain();
        });
}

void MainWindow::setDataTables(const std::vector<fla::tables::Table>& tables, const char* name, int mergeId)
{
    fla::Document* document = _flaDocument->document;
    const Attributes after = fla::tables::withTables(*document, tables);
    if (after == document->extraAttributes)
        return;
    _editContext.commandStack().push(fla::CommandPtr(new fla::SetPropertyCommand<Attributes>(document->extraAttributes,
        document->extraAttributes, after, name, mergeId)));
    if (_phoenixView)
    {
        _phoenixView->clearCaches();
        _phoenixView->update();
    }
    if (_behaviors)
        _behaviors->refresh();
}

void MainWindow::followDataFiles(bool opened)
{
#ifndef __EMSCRIPTEN__
    // The files the document shown follows.
    QStringList files;
    if (_flaDocument && _flaDocument->document)
        for (const fla::tables::Table& table : fla::tables::of(*_flaDocument->document))
            if (const QString file = data_dialogs::fileOf(table, _documentPath);
                table.live && !file.isEmpty() && QFileInfo::exists(file) && !files.contains(file))
                files << file;
    if (files.isEmpty() && !_dataFiles)
        return;
    if (!_dataFiles)
    {
        _dataFiles = new QFileSystemWatcher(this);
        _dataChanged = new QTimer(this);
        _dataChanged->setSingleShot(true);
        // Programs write a file in steps, or put a new one in its place: it is
        // read once it has been still a moment.
        _dataChanged->setInterval(400);
        connect(_dataFiles, &QFileSystemWatcher::fileChanged, _dataChanged, qOverload<>(&QTimer::start));
        connect(_dataChanged, &QTimer::timeout, this, &MainWindow::refreshDataTables);
    }
    const QStringList watched = _dataFiles->files();
    for (const QString& file : watched)
        if (!files.contains(file))
            _dataFiles->removePath(file);
    for (const QString& file : files)
        if (!watched.contains(file))
            _dataFiles->addPath(file);
    // It may have changed while the document was closed.
    if (opened && !files.isEmpty())
        _dataChanged->start();
#else
    (void)opened;
#endif
}

void MainWindow::refreshDataTables()
{
    if (!_flaDocument || !_flaDocument->document)
        return;
    fla::CommandStack& stack = _editContext.commandStack();
    // Not in the middle of a drag, a dialog or an edit: soon after it.
    if (QApplication::mouseButtons() != Qt::NoButton || QApplication::activeModalWidget() || stack.isInMacro() ||
        stack.isExecuting())
    {
        _dataChanged->start();
        return;
    }
    std::vector<fla::tables::Table> tables = fla::tables::of(*_flaDocument->document);
    QStringList changed;
    for (fla::tables::Table& table : tables)
    {
        const QString file = data_dialogs::fileOf(table, _documentPath);
        std::vector<std::vector<std::string>> rows;
        QString error;
        // One that can't be read now keeps the rows it has.
        if (!table.live || file.isEmpty() || !data_dialogs::readRows(file, rows, error) || rows == table.rows)
            continue;
        table.rows = std::move(rows);
        changed << QString::fromStdString(table.name);
    }
    if (changed.isEmpty())
        followDataFiles(false);
    else if (stack.canRedo())
        // A new step would throw away what was undone.
        statusBar()->showMessage(QString("%1 changed. To take it, open Modify > Motion Graphics > Data Tables and choose "
                                         "Refresh.").arg(changed.join(", ")), 8000);
    else
    {
        setDataTables(tables, "Refresh Data", kMergeRefresh);
        followDataFiles(false);
        statusBar()->showMessage(QString("Refreshed %1.").arg(changed.join(", ")), 4000);
    }
}

void MainWindow::arrangeInGrid()
{
    const int count = static_cast<int>(selectedElements().size());
    if (!_alignPanel || count < 2)
    {
        statusBar()->showMessage("Select two or more objects to arrange them in a grid.", 4000);
        return;
    }
    QSettings settings;
    auto* dialog = new QDialog(this);
    dialog->setWindowTitle("Arrange in Grid");
    auto* form = new QFormLayout(dialog);
    auto* columns = new QSpinBox(dialog);
    columns->setObjectName("gridColumns");
    columns->setRange(1, count);
    columns->setValue(_alignPanel->columnsNow());
    auto* gapX = pixels(dialog, settings.value("arrangeGrid/gapX", 20.0).toDouble(), -10000.0, 10000.0);
    auto* gapY = pixels(dialog, settings.value("arrangeGrid/gapY", 20.0).toDouble(), -10000.0, 10000.0);
    auto* across = new QComboBox(dialog);
    across->addItems({"Left", "Center", "Right"});
    across->setCurrentIndex(std::clamp(settings.value("arrangeGrid/across", 1).toInt(), 0, 2));
    auto* down = new QComboBox(dialog);
    down->addItems({"Top", "Middle", "Bottom"});
    down->setCurrentIndex(std::clamp(settings.value("arrangeGrid/down", 1).toInt(), 0, 2));
    auto* even = new QCheckBox("Every cell the same size", dialog);
    even->setChecked(settings.value("arrangeGrid/even", false).toBool());
    form->addRow("Columns", columns);
    form->addRow("Space between columns", gapX);
    form->addRow("Space between rows", gapY);
    form->addRow("Across in a cell", across);
    form->addRow("Down in a cell", down);
    form->addRow(QString(), even);
    auto* note = new QLabel(QString("%1 objects, in the order they read now: left to right, top to bottom.%2")
                                .arg(count).arg(_alignPanel->alignToStage() ? " The grid goes in the middle of the stage." : ""), dialog);
    note->setWordWrap(true);
    form->addRow(note);
    form->addRow(okCancel(dialog));
    modal::open(dialog, [=, this](int result) {
        if (result != QDialog::Accepted || !_alignPanel)
            return;
        fla::layout::Grid grid;
        grid.columns = columns->value();
        grid.gapX = gapX->value();
        grid.gapY = gapY->value();
        grid.alignX = across->currentIndex() / 2.0;
        grid.alignY = down->currentIndex() / 2.0;
        grid.even = even->isChecked();
        QSettings settings;
        settings.setValue("arrangeGrid/gapX", grid.gapX);
        settings.setValue("arrangeGrid/gapY", grid.gapY);
        settings.setValue("arrangeGrid/across", across->currentIndex());
        settings.setValue("arrangeGrid/down", down->currentIndex());
        settings.setValue("arrangeGrid/even", grid.even);
        _alignPanel->arrange(grid);
    });
}

void MainWindow::layoutGuides()
{
    fla::Document* document = _flaDocument ? _flaDocument->document : nullptr;
    if (!document || document->timelines.empty() || !_phoenixView)
        return;
    QSettings settings;
    auto* dialog = new QDialog(this);
    dialog->setWindowTitle("Layout Guides");
    auto* form = new QFormLayout(dialog);
    const auto box = [&settings, dialog, form](const char* label, const char* key, double fallback) {
        auto* made = pixels(dialog, settings.value(QString("layoutGuides/") + key, fallback).toDouble(), 0.0, 10000.0);
        made->setObjectName(QString("layoutGuides_") + key);
        form->addRow(label, made);
        return made;
    };
    const auto parts = [&settings, dialog, form](const char* label, const char* key, int fallback) {
        auto* made = new QSpinBox(dialog);
        made->setObjectName(QString("layoutGuides_") + key);
        made->setRange(1, 48);
        made->setValue(settings.value(QString("layoutGuides/") + key, fallback).toInt());
        form->addRow(label, made);
        return made;
    };
    auto* sides = box("Left and right margins", "sides", 40.0);
    auto* ends = box("Top and bottom margins", "ends", 40.0);
    auto* columns = parts("Columns", "columns", 4);
    auto* gutter = box("Space between columns", "gutter", 20.0);
    auto* rows = parts("Rows", "rows", 1);
    auto* rowGutter = box("Space between rows", "rowGutter", 20.0);
    auto* replace = new QCheckBox("Replace the guides there are", dialog);
    replace->setChecked(true);
    form->addRow(QString(), replace);
    auto* preview = new QLabel(dialog);
    form->addRow(preview);
    auto* buttons = okCancel(dialog);
    form->addRow(buttons);
    const double width = document->width;
    const double height = document->height;
    const auto across = [=]() {
        return fla::layout::layoutGuides(width, sides->value(), sides->value(), columns->value(), gutter->value());
    };
    const auto down = [=]() {
        return fla::layout::layoutGuides(height, ends->value(), ends->value(), rows->value(), rowGutter->value());
    };
    const auto update = [=]() {
        const double wide = (width - 2.0 * sides->value() - gutter->value() * (columns->value() - 1)) / columns->value();
        const double tall = (height - 2.0 * ends->value() - rowGutter->value() * (rows->value() - 1)) / rows->value();
        const bool fits = wide > 0.0 && tall > 0.0;
        preview->setText(fits ? QString("Columns %1 px wide, rows %2 px tall").arg(wide, 0, 'f', 1).arg(tall, 0, 'f', 1)
                              : QString("The margins and spaces leave no room on the stage."));
        buttons->button(QDialogButtonBox::Ok)->setEnabled(fits);
    };
    for (QDoubleSpinBox* each : {sides, ends, gutter, rowGutter})
        connect(each, &QDoubleSpinBox::valueChanged, dialog, update);
    for (QSpinBox* each : {columns, rows})
        connect(each, &QSpinBox::valueChanged, dialog, update);
    update();
    const fla::FLADocument* asked = _flaDocument;
    modal::open(dialog, [=, this](int result) {
        if (result != QDialog::Accepted || _flaDocument != asked || !_phoenixView)
            return;
        QSettings settings;
        for (QDoubleSpinBox* each : {sides, ends, gutter, rowGutter})
            settings.setValue(each->objectName().replace('_', '/'), each->value());
        for (QSpinBox* each : {columns, rows})
            settings.setValue(each->objectName().replace('_', '/'), each->value());
        std::vector<double> xs = across();
        std::vector<double> ys = down();
        if (!replace->isChecked())
        {
            const fla::Timeline* scene = _flaDocument->document->currentScene();
            const auto merge = [](std::vector<double>& into, const std::vector<double>& kept) {
                for (double at : kept)
                    if (std::none_of(into.begin(), into.end(), [at](double each) { return std::abs(each - at) < 0.005; }))
                        into.push_back(at);
            };
            merge(xs, scene->guidesX);
            merge(ys, scene->guidesY);
        }
        _phoenixView->setGuides(std::move(xs), std::move(ys), "Layout Guides");
        if (_showGuidesAction)
            _showGuidesAction->setChecked(true);
    });
}

void MainWindow::pinToText(fla::SymbolInstance* instance)
{
    // The named text fields on the instance's own timeline, and the layers
    // that have text.
    QStringList names;
    QStringList layers;
    const fla::DOMElement* up = instance->parent;
    while (up && up->domType() != fla::DOMElement::DOMType::Layer)
        up = up->parent;
    const auto* timeline = up ? dynamic_cast<const fla::Timeline*>(up->parent) : nullptr;
    for (const fla::Layer* layer : timeline ? timeline->layers : std::vector<fla::Layer*>())
        for (const fla::Frame* frame : layer ? layer->frames : std::vector<fla::Frame*>())
            for (const fla::Element* element : frame ? frame->elements : std::vector<fla::Element*>())
                if (const auto* text = dynamic_cast<const fla::StaticText*>(element))
                {
                    if (text->textType != fla::StaticText::TextType::Static && !text->instanceName.empty() &&
                        !names.contains(QString::fromStdString(text->instanceName)))
                        names << QString::fromStdString(text->instanceName);
                    if (!layer->name.empty() && !layers.contains(QString::fromStdString(layer->name)))
                        layers << QString::fromStdString(layer->name);
                }
    const fla::templates::Pin was = fla::templates::pinOf(*instance);
    if (names.isEmpty() && layers.isEmpty() && !was.any())
    {
        modal::information(this, "Pin to Text",
            "There is no text to pin to here.\n\nPut text on a layer beside this instance: then this instance can fit round "
            "it, or move with it, as the words change.");
        return;
    }
    auto* dialog = new QDialog(this);
    dialog->setWindowTitle("Pin to Text");
    auto* form = new QFormLayout(dialog);
    auto* field = new QComboBox(dialog);
    field->setObjectName("pinText");
    field->addItem("Not pinned", QString());
    for (const QString& name : names)
        field->addItem(name, "f" + name);
    for (const QString& name : layers)
        field->addItem("Text on layer " + name, "l" + name);
    // Not pinned yet: to the only text there is, or the first.
    const int found = was.any() ? field->findData((was.layer ? "l" : "f") + QString::fromStdString(was.text)) : 1;
    field->setCurrentIndex(std::max(0, found));
    auto* mode = new QComboBox(dialog);
    mode->setObjectName("pinMode");
    const std::vector<std::pair<QString, QString>> modes = {{"Fit round the words", "fit"}, {"Stretch to its width", "width"},
        {"Stretch to its height", "height"}, {"Stretch to its width and height", "both"}, {"Move with its right edge", "right"},
        {"Move with its left edge", "left"}, {"Move with its bottom edge", "bottom"}, {"Move with its top edge", "top"}};
    for (const auto& [label, id] : modes)
        mode->addItem(label, id);
    mode->setCurrentIndex(std::max(0, mode->findData(QString::fromStdString(was.mode))));
    auto* padX = pixels(dialog, was.fit() ? was.padX : 20.0, -1000.0, 1000.0);
    padX->setObjectName("pinPadX");
    auto* padY = pixels(dialog, was.fit() ? was.padY : 10.0, -1000.0, 1000.0);
    padY->setObjectName("pinPadY");
    auto* ease = new QSpinBox(dialog);
    ease->setObjectName("pinEase");
    ease->setRange(0, 240);
    ease->setSuffix(" frames");
    ease->setSpecialValueText("At once");
    ease->setValue(was.fit() ? was.ease : 6);
    auto* letters = new QCheckBox("Grow with letters as they appear", dialog);
    letters->setObjectName("pinLetters");
    letters->setChecked(was.letters);
    form->addRow("Text", field);
    form->addRow("This instance", mode);
    form->addRow("Room at each side", padX);
    form->addRow("Room above and below", padY);
    form->addRow("Change size over", ease);
    form->addRow(QString(), letters);
    auto* note = new QLabel(dialog);
    note->setWordWrap(true);
    form->addRow(note);
    const auto update = [=]() {
        const bool on = field->currentIndex() > 0;
        const bool fit = mode->currentData().toString() == "fit";
        mode->setEnabled(on);
        for (QWidget* each : {static_cast<QWidget*>(padX), static_cast<QWidget*>(padY), static_cast<QWidget*>(ease),
                 static_cast<QWidget*>(letters)})
            each->setEnabled(on && fit);
        note->setText(fit ? "The instance stays round the words with this much room, wherever it was drawn, and is hidden "
                            "while there are none. To keep rounded corners round, make it a movie clip and turn on 9-slice "
                            "scaling in its symbol's properties."
                          : "As the words shown get longer or shorter than the text was typed, this instance keeps the same "
                            "room round them.");
    };
    connect(field, &QComboBox::currentIndexChanged, dialog, update);
    connect(mode, &QComboBox::currentIndexChanged, dialog, update);
    update();
    form->addRow(okCancel(dialog));
    dialog->resize(440, dialog->sizeHint().height());
    modal::open(dialog, [=, this](int result) {
        // While the dialog was up, the instance may have gone.
        if (result != QDialog::Accepted || !stillInDocument(_flaDocument, instance))
            return;
        fla::templates::Pin pin;
        const QString text = field->currentData().toString();
        pin.text = text.mid(1).toStdString();
        pin.layer = text.startsWith('l');
        if (!pin.text.empty())
            pin.mode = mode->currentData().toString().toStdString();
        pin.padX = padX->value();
        pin.padY = padY->value();
        pin.ease = ease->value();
        pin.letters = letters->isChecked();
        const Attributes after = fla::templates::withPin(*instance, pin);
        if (after == instance->extraAttributes)
            return;
        fla::CommandStack& stack = _editContext.commandStack();
        stack.beginMacro("Pin to Text");
        stack.push(fla::CommandPtr(new fla::SetPropertyCommand<Attributes>(instance->extraAttributes,
            instance->extraAttributes, after, "Pin to Text")));
        // Left where it fits, too, so its selection box is round what shows.
        if (pin.any() && pin.fit() && _phoenixView)
        {
            const fla::Transform before = instance->transform;
            const fla::Transform placed = _phoenixView->pinnedTransform(*instance, before);
            if (placed.m11 * placed.m22 - placed.m12 * placed.m21 != 0.0)
                stack.push(_phoenixView->transformCommand(instance, before, placed, "Pin to Text"));
        }
        stack.endMacro();
        stack.breakMergeChain();
        if (_phoenixView)
        {
            _phoenixView->invalidateBounds();
            _phoenixView->clearCaches();
            _phoenixView->update();
        }
    });
}
