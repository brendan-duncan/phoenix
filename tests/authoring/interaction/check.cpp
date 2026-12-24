// Run in an opt-in QA build of Phoenix. Use the real window's shortcut map,
// player, command history and document, with a fresh copy of the fixture.
#include "../../../src/gui/main_window.h"
#include "../../../src/gui/hot_text.h"
#include "../../../src/gui/layers_panel.h"
#include "../../../src/gui/script_runner.h"
#include "../../../src/gui/xsheet_panel.h"
#include "../../../src/data/document.h"
#include "../../../src/data/frame.h"
#include "../../../src/data/shape.h"
#include "../../../src/data/solid_color.h"
#include "../../../src/data/symbol_instance.h"
#include "../../../src/data/timeline.h"
#include "../../../src/phx/phx_document.h"

#include <QApplication>
#include <QDockWidget>
#include <QDir>
#include <QDropEvent>
#include <QFile>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QSettings>
#include <QTemporaryDir>

#include <cstdio>
#include <memory>

namespace {

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "%s:%d failed: %s\n", __func__, __LINE__, #condition); \
    return false; } } while (false)

void settle()
{
    QApplication::processEvents();
    QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QApplication::processEvents();
}

// Re-read focus after a press. Return can destroy an inline editor.
void sendKey(Qt::Key code, Qt::KeyboardModifiers modifiers = {})
{
    const QString text = code >= Qt::Key_Space && code <= Qt::Key_AsciiTilde
        ? QString(QChar(static_cast<char16_t>(code))).toLower() : QString();
    for (auto type : {QEvent::KeyPress, QEvent::KeyRelease})
    {
        QKeyEvent event(type, code, modifiers, text);
        if (QWidget* target = QApplication::focusWidget())
            QApplication::sendEvent(target, &event);
    }
}

void key(Qt::Key code, Qt::KeyboardModifiers modifiers = {})
{
    sendKey(code, modifiers);
    settle();
}

void mouse(QWidget* target, QPoint at, QEvent::Type type)
{
    QMouseEvent event(type, at, target->mapToGlobal(at),
        type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
        type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, {});
    QApplication::sendEvent(target, &event);
}

void click(QWidget* target, QPoint at)
{
    mouse(target, at, QEvent::MouseButtonPress);
    mouse(target, at, QEvent::MouseButtonRelease);
    settle();
}

fla::Timeline* scene(MainWindow& window)
{
    return window.shownDocument()->document->currentScene();
}

QTreeWidget* layerTree(MainWindow& window)
{
    auto* panel = window.timelineView()->findChild<LayersPanel*>();
    return panel ? panel->findChild<QTreeWidget*>() : nullptr;
}

QPoint rowPoint(QTreeWidget* tree, int row, int column)
{
    return {tree->columnViewportPosition(column) + tree->columnWidth(column) / 2,
        tree->visualItemRect(tree->topLevelItem(row)).center().y()};
}

QLineEdit* startRename(QTreeWidget* tree)
{
    const QPoint point = rowPoint(tree, 0, 0);
    click(tree->viewport(), point);
    mouse(tree->viewport(), point, QEvent::MouseButtonDblClick);
    mouse(tree->viewport(), point, QEvent::MouseButtonRelease);
    settle();
    auto* edit = qobject_cast<QLineEdit*>(QApplication::focusWidget());
    return edit && tree->isAncestorOf(edit) ? edit : nullptr;
}

bool saveOnEnter(MainWindow& window)
{
    QTemporaryDir dir;
    CHECK(dir.isValid());
    const QString path = dir.filePath("rename.phx");
    std::string error, warning;
    bool readOnly = false;
    CHECK(phx::save(*window.shownDocument()->document, path.toStdString(), {}, error));
    window.loadFLAFile(path);
    settle();
    auto* tree = layerTree(window);
    CHECK(tree && tree->topLevelItemCount() == 4);
    auto* edit = startRename(tree);
    CHECK(edit);
    edit->selectAll();
    key(Qt::Key_B);
    // A host can call Save before the event loop delivers the queued commit.
    sendKey(Qt::Key_Return);
    CHECK(QMetaObject::invokeMethod(&window, "saveFile", Qt::DirectConnection));
    settle();
    std::unique_ptr<fla::FLADocument> copy(phx::load(path.toStdString(), error, warning, readOnly));
    CHECK(copy && copy->document && !readOnly);
    const auto* reopened = copy->document->currentScene();
    CHECK(reopened && reopened->layers.size() == 4 && reopened->layers[0]->name == "b");
    CHECK(window.commandStack().index() == 1);
    return true;
}

bool keyboard(MainWindow& window)
{
    auto* player = window.phoenixView()->player();
    window.phoenixView()->setFocus();
    key(Qt::Key_Return);
    CHECK(player->isPlaying());
    key(Qt::Key_Return);
    CHECK(!player->isPlaying());
    player->setCurrentFrame(0);

    auto* tree = layerTree(window);
    CHECK(tree && tree->topLevelItemCount() == 4);
    auto* front = scene(window)->layers.front();
    for (auto finish : {Qt::Key_Escape, Qt::Key_Return, Qt::Key_Enter})
    {
        auto* edit = startRename(tree);
        CHECK(edit);
        edit->selectAll();
        key(Qt::Key_B);
        key(Qt::Key_Period);
        key(Qt::Key_O);
        key(finish, finish == Qt::Key_Enter ? Qt::KeypadModifier : Qt::NoModifier);
        CHECK(!player->isPlaying() && player->currentFrame() == 0);
        if (finish != Qt::Key_Escape)
        {
            CHECK(front->name == "b.o");
            key(Qt::Key_Z, Qt::ControlModifier);
        }
        CHECK(front->name == "Front" && window.commandStack().index() == 0);
    }

    auto* zoom = window.findChild<HotText*>("stageZoom");
    CHECK(zoom && zoom->isVisible());
    click(zoom, zoom->rect().center());
    key(Qt::Key_7);
    key(Qt::Key_5);
    key(Qt::Key_Return);
    CHECK(zoom->value() == 75 && zoom->hasFocus());
    key(Qt::Key_F2);
    CHECK(zoom->findChild<QLineEdit*>()->hasFocus());
    key(Qt::Key_8);
    key(Qt::Key_Escape);
    CHECK(zoom->value() == 75 && window.phoenixView()->zoom() == 0.75);
    auto* output = window.scripts()->outputDock();
    CHECK(output && !output->isVisible());
    window.phoenixView()->setFocus();
    key(Qt::Key_F2);
    CHECK(output->isVisible());
    output->hide();
    return true;
}

bool toggles(MainWindow& window)
{
    auto* tree = layerTree(window);
    CHECK(tree && tree->topLevelItemCount() == 4);
    auto* viewport = tree->viewport();
    // Sparse motion, a release with no intervening move, and normal motion.
    for (int column : {2, 3, 4})
    {
        for (int stride : {3, 4, 1})
        {
            for (int start : {0, 3})
            {
                const int direction = start == 0 ? 1 : -1;
                mouse(viewport, rowPoint(tree, start, column), QEvent::MouseButtonPress);
                for (int i = stride; i <= 3; i += stride)
                    mouse(viewport, rowPoint(tree, start + i * direction, column), QEvent::MouseMove);
                mouse(viewport, rowPoint(tree, 3 - start, column), QEvent::MouseButtonRelease);
                settle();
                for (const auto* layer : scene(window)->layers)
                {
                    CHECK(layer->visible == !(column == 2 && start == 0));
                    CHECK(layer->locked == (column == 3 && start == 0));
                    CHECK(layer->outline == (column == 4 && start == 0));
                }
            }
        }
    }
    return true;
}

bool hierarchy(MainWindow& window)
{
    auto* tree = layerTree(window);
    CHECK(tree && tree->topLevelItemCount() == 4);
    auto* viewport = tree->viewport();
    auto* guide = scene(window)->layers[2];
    auto* bottom = scene(window)->layers[3];
    CHECK(!bottom->parentLayer);
    click(viewport, rowPoint(tree, 3, 0));
    std::unique_ptr<QMimeData> mime(tree->model()->mimeData({tree->currentIndex()}));
    CHECK(mime);
    const QPoint at = rowPoint(tree, 2, 0);
    // Offscreen Qt supplies no native drag source. Admit synthetic events
    // through the viewport and use the real drop indicator and drop handler.
    tree->setDragDropMode(QAbstractItemView::DragDrop);
    QDragEnterEvent enter(at, Qt::MoveAction, mime.get(), Qt::LeftButton, {});
    QDragMoveEvent move(at, Qt::MoveAction, mime.get(), Qt::LeftButton, {});
    QDropEvent drop(at, Qt::MoveAction, mime.get(), Qt::LeftButton, {});
    QApplication::sendEvent(viewport, &enter);
    QApplication::sendEvent(viewport, &move);
    QApplication::sendEvent(viewport, &drop);
    settle();
    CHECK(enter.isAccepted() && move.isAccepted() && drop.isAccepted());
    CHECK(bottom->parentLayer == guide && tree->topLevelItemCount() == 3);
    key(Qt::Key_Z, Qt::ControlModifier);
    CHECK(!bottom->parentLayer && tree->topLevelItemCount() == 4);
    key(Qt::Key_Y, Qt::ControlModifier);
    CHECK(bottom->parentLayer == guide);

    QTemporaryDir dir;
    CHECK(dir.isValid());
    const auto path = dir.filePath("hierarchy.phx").toStdString();
    std::string error, warning;
    bool readOnly = false;
    CHECK(phx::save(*window.shownDocument()->document, path, {}, error));
    std::unique_ptr<fla::FLADocument> copy(phx::load(path, error, warning, readOnly));
    CHECK(copy && copy->document && !readOnly);
    const auto* reopened = copy->document->currentScene();
    CHECK(reopened && reopened->layers.size() == 4);
    CHECK(reopened->layers[3]->parentLayer == reopened->layers[2]);
    return true;
}

bool sheet(MainWindow& window)
{
    auto* dock = window.findChild<QDockWidget*>("xsheetDock");
    CHECK(dock);
    dock->show();
    dock->raise();
    settle();
    auto* grid = dock->findChild<XSheetGrid*>();
    CHECK(grid && grid->isVisible());
    auto* player = window.phoenixView()->player();
    auto* front = scene(window)->layers[0];
    auto* back = scene(window)->layers[1];
    const QPoint first(70, 50), second(134, 50); // Frame 2 in Front and Back.
    for (bool withArrow : {false, true})
    {
        click(grid, withArrow ? first : second);
        CHECK(grid->hasFocus());
        if (withArrow)
            key(Qt::Key_Right);
        CHECK(back->selected && !front->selected && player->currentFrame() == 1);
        key(Qt::Key_F6);
        CHECK(front->frames.size() == 2 && back->frames.size() == 3);
        CHECK(back->frames[1]->index == 1);
        key(Qt::Key_Z, Qt::ControlModifier);
        CHECK(back->frames.size() == 2);
    }

    click(grid, second);
    key(Qt::Key_Left);
    CHECK(front->selected && !back->selected);
    key(Qt::Key_X);
    CHECK(front->frames.size() == 3 && front->frames[1]->elements.empty());
    CHECK(player->currentFrame() == 2);
    click(grid, first);
    key(Qt::Key_Delete);
    CHECK(front->frames.size() == 2);

    for (auto navigation : {Qt::Key_Escape, Qt::Key_Down, Qt::Key_Right})
    {
        click(grid, first);
        key(Qt::Key_1);
        key(navigation);
        key(Qt::Key_Return);
        CHECK(!player->isPlaying());
        CHECK(player->currentFrame() == (navigation == Qt::Key_Down ? 3 : 2));
        CHECK(front->frames.size() == 2 && back->frames.size() == 2);
    }
    // Same geometry, different fill in Front. Geometry also changes in Back.
    for (auto* layer : {front, back})
    {
        click(grid, layer == front ? first : second);
        key(Qt::Key_2);
        key(Qt::Key_Return);
        CHECK(layer->frames.size() == 3 && layer->frames[1]->index == 1);
        CHECK(layer->frames[1]->elements.size() == 1);
        auto* shape = dynamic_cast<fla::Shape*>(layer->frames[1]->elements.front());
        CHECK(shape);
        const auto* fill = dynamic_cast<const fla::SolidColor*>(shape->getFillStyleByIndex(1));
        CHECK(fill && fill->color[0] == 0x26 && fill->color[1] == 0x66 && fill->color[2] == 0xe3);
        key(Qt::Key_Z, Qt::ControlModifier);
        CHECK(layer->frames.size() == 2);
    }
    return true;
}

bool symbols(MainWindow& window)
{
    const QDir root(QCoreApplication::arguments().at(2));
    window.openLessonDocument(root.filePath("resources/tutorials/07-motion-tween/final/DOMDocument.xml"));
    settle();
    auto* outer = scene(window);
    CHECK(outer && !outer->layers.empty() && !outer->layers.front()->frames.empty());
    auto* frame = outer->layers.front()->frames.front();
    CHECK(frame->duration == 24 && !frame->elements.empty());
    auto* ball = dynamic_cast<fla::SymbolInstance*>(frame->elements.front());
    auto* stage = window.phoenixView();
    stage->player()->setCurrentFrame(10);
    CHECK(ball && stage->enterSymbol(ball));
    settle();
    CHECK(stage->inSymbol() && stage->scopeTimeline() && stage->scopeTimeline() != outer);
    CHECK(stage->exitScope());
    settle();
    CHECK(!stage->inSymbol() && stage->player()->currentFrame() == 10);
    CHECK(scene(window) == outer && window.commandStack().index() == 0);
    return true;
}

bool documents(MainWindow& window)
{
    auto* original = window.shownDocument();
    window.newLessonDocument(320, 240, 24.0);
    settle();
    CHECK(window.shownDocument() != original && window.hasDocument(original));
    auto* stage = window.phoenixView();
    stage->setFocus();
    key(Qt::Key_T);
    auto* tool = dynamic_cast<TextTool*>(stage->activeTool());
    CHECK(tool);
    click(stage, stage->mapToWidget(QPointF(40, 40)).toPoint());
    CHECK(tool->isEditing());
    key(Qt::Key_B);
    key(Qt::Key_Period);
    key(Qt::Key_Return);
    key(Qt::Key_V);
    CHECK(!stage->player()->isPlaying() && tool->isEditing());
    std::string content;
    for (const auto& run : tool->editedText()->runs)
        content += run.text;
    CHECK(content == "b.\rv");
    key(Qt::Key_Escape);
    CHECK(!tool->isEditing());
    key(Qt::Key_V);
    CHECK(stage->activeTool() != tool);
    const auto edits = window.commandStack().index();
    CHECK(edits > 0);
    key(Qt::Key_Tab, Qt::ControlModifier);
    CHECK(window.shownDocument() == original && window.commandStack().index() == 0);
    key(Qt::Key_Tab, Qt::ControlModifier);
    CHECK(window.shownDocument() != original && window.commandStack().index() == edits);
    auto* edited = window.shownDocument();
    QMenu* workspaces = nullptr;
    for (auto* menu : window.findChildren<QMenu*>())
        if (menu->title() == "&Workspaces")
            workspaces = menu;
    CHECK(workspaces);
    QDockWidget* timeline = nullptr;
    for (auto* dock : window.findChildren<QDockWidget*>())
        if (dock->isAncestorOf(window.timelineView()))
            timeline = dock;
    CHECK(timeline);
    for (const QString& name : {QString("Classic"), QString("Essentials")})
    {
        workspaces->aboutToShow();
        for (auto* action : workspaces->actions())
            if (action->text() == name)
                action->trigger();
        settle();
        CHECK(window.dockWidgetArea(timeline) == (name == "Classic" ? Qt::TopDockWidgetArea : Qt::BottomDockWidgetArea));
        CHECK(window.shownDocument() == edited && window.commandStack().index() == edits);
    }
    stage->setFocus();
    key(Qt::Key_Z, Qt::ControlModifier);
    CHECK(window.commandStack().index() == edits - 1);
    return true;
}

} // namespace

int checkInteractions(int argc, char** argv)
{
    QTemporaryDir dir;
    const QDir root(QString::fromLocal8Bit(argv[2]));
    if (!dir.isValid() || !QFile::copy(root.filePath("tests/authoring/interaction/DOMDocument.xml"),
                                      dir.filePath("DOMDocument.xml")))
        return 1;
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("QT_SCALE_FACTOR", "1");
    qputenv("PHOENIX_STAGE_RENDERER", "cpu");
    qputenv("PHOENIX_SETTINGS_DIR", dir.path().toLocal8Bit());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
    QApplication app(argc, argv);
    int failures = 0;
    const auto tests = {keyboard, saveOnEnter, toggles, hierarchy, sheet, symbols, documents};
    for (auto test : tests)
    {
        MainWindow window({}, nullptr, false);
        window.resize(1500, 980);
        window.show();
        window.activateWindow();
        settle();
        window.loadFLAFile(dir.filePath("DOMDocument.xml"));
        settle();
        if (!window.shownDocument() || !window.shownDocument()->document || !scene(window) ||
            scene(window)->layers.size() != 4)
        {
            std::fprintf(stderr, "Could not open the four-layer interaction fixture\n");
            return 1;
        }
        if (!test(window))
            ++failures;
    }
    std::printf("Editor interactions: %d of %zu groups failed\n", failures, tests.size());
    return failures ? 1 : 0;
}
