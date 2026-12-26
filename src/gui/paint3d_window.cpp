#include "paint3d_window.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QCursor>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QMenu>
#include <QSlider>
#include <QStatusBar>
#include <QToolBar>
#include <QToolButton>

#include <cmath>

Paint3DWindow::Paint3DWindow(QWidget* parent)
    : QMainWindow(parent)
{
    resize(1400, 800);
    _canvas = new Paint3DCanvas;
    _canvas->setObjectName("paint3DCanvas");
    setCentralWidget(_canvas);
    _bar = addToolBar("Paint");
    _bar->setMovable(false);
    _bar->setToolButtonStyle(Qt::ToolButtonTextOnly);
    setContextMenuPolicy(Qt::NoContextMenu);

    _paint = act("Paint", Qt::Key_B, "Paint on the model", [this] { setTool(Paint3DCanvas::Tool::Paint); });
    _erase = act("Erase", Qt::Key_E, "Rub out the strokes on top", [this] { setTool(Paint3DCanvas::Tool::Erase); });
    _strokes = act("Strokes", Qt::Key_Q, "Pick strokes that are painted already, to bend, move, recolor or delete them",
        [this] { setTool(Paint3DCanvas::Tool::Strokes); });
    _place = act("Place", Qt::Key_M,
        "Lay out the scene: pick its models, move, turn, resize and copy them, and add shapes", [this] { setTool(Paint3DCanvas::Tool::Place); });
    _place->setCheckable(true);
    _paint->setCheckable(true);
    _erase->setCheckable(true);
    _strokes->setCheckable(true);
    _bar->widgetForAction(_strokes)->setObjectName("paint3DStrokes");
    _bar->widgetForAction(_place)->setObjectName("paint3DPlace");
    _bar->widgetForAction(_paint)->setObjectName("paint3DPaint");
    _bar->widgetForAction(_erase)->setObjectName("paint3DErase");
    _undo = act("Undo", QKeySequence::Undo, "Undo", [this] { undo(); });
    _redo = act("Redo", QKeySequence(Qt::CTRL | Qt::Key_Y), "Redo", [this] { redo(); });
    _bar->widgetForAction(_undo)->setObjectName("paint3DUndo");
    _bar->widgetForAction(_redo)->setObjectName("paint3DRedo");
    _bar->addSeparator();

    const qsizetype brushesFrom = _bar->actions().size();
    auto* kind = new QComboBox;
    kind->setObjectName("paint3DKind");
    kind->addItems({"Bristles", "Flat", "Grass and fur"});
    kind->setToolTip("The kind of brush");
    kind->setFocusPolicy(Qt::NoFocus);
    connect(kind, &QComboBox::currentIndexChanged, this,
        [this](int index) { _canvas->brush.kind = static_cast<painted3d::HandBrush::Kind>(index); });
    _bar->addWidget(kind);
    _color = new QToolButton;
    _color->setObjectName("paint3DColor");
    _color->setToolTip("Color. Ctrl-click in the picture takes the color there.");
    connect(_color, &QToolButton::clicked, this, [this] { chooseColor(); });
    _alsoForStrokes.push_back(_bar->addWidget(_color));
    QAction* recolor = act("Recolor", Qt::Key_I, "Give the strokes picked the color and opacity of the brush", [this] { _canvas->recolorChosen(); });
    _bar->widgetForAction(recolor)->setObjectName("paint3DRecolor");
    QAction* remove = act("Delete", Qt::Key_Backspace, "Take the strokes picked away", [this] { _canvas->eraseChosen(); });
    _bar->widgetForAction(remove)->setObjectName("paint3DDeleteStrokes");
    QAction* fill = act("Fill", QKeySequence(Qt::SHIFT | Qt::Key_F),
        "Paint the whole object with strokes like those picked, along its curves as they are", [this] {
            QApplication::setOverrideCursor(Qt::WaitCursor);
            const size_t many = _canvas->fillLikeChosen();
            QApplication::restoreOverrideCursor();
            statusBar()->showMessage(many > 0 ? QString("Painted %1 more like them. Undo takes them away.").arg(many)
                                              : "There is no room for more like them.", 6000);
        });
    _bar->widgetForAction(fill)->setObjectName("paint3DFill");
    _forStrokes = {recolor, remove, fill};
    _size = slider("Size", "The brush's width ([ and ])", 2, 200, 28, [this](int v) {
        _canvas->brush.size = v;
        _canvas->update();
    });
    slider("Opacity", "How much of what is under it a stroke covers", 5, 100, 100,
        [this](int v) { _canvas->brush.opacity = static_cast<float>(v) / 100.0f; });
    for (const qsizetype back : {2, 1})
        _alsoForStrokes.push_back(_bar->actions()[_bar->actions().size() - back]);
    auto* on = new QComboBox;
    on->setObjectName("paint3DOn");
    on->addItems({"On surface", "Above surface", "In the air"});
    on->setToolTip("Where strokes go: on the model, some way above it and past its outline, such as leaves and fur, or on a level facing you, "
                   "as far off as the model is where the stroke begins (A)");
    on->setFocusPolicy(Qt::NoFocus);
    connect(on, &QComboBox::currentIndexChanged, this, [this](int index) {
        _canvas->brush.on = static_cast<painted3d::HandBrush::On>(index);
        refresh();
    });
    _bar->addWidget(on);
    slider("Height", "How far above the surface, against the width of the brush", 10, 1000, 100,
        [this](int v) { _canvas->brush.height = v / 100.0; });
    for (const qsizetype back : {2, 1})
        _heights.push_back(_bar->actions()[_bar->actions().size() - back]);
    _alsoForStrokes.push_back(addOptions());
    for (qsizetype i = brushesFrom; i < _bar->actions().size(); ++i)
        _brushes.push_back(_bar->actions()[i]);
    _show = new QToolButton;
    _show->setObjectName("paint3DShow");
    _show->setText("Show");
    _show->setToolTip("What to see beside the paint");
    _show->setPopupMode(QToolButton::InstantPopup);
    _show->setFocusPolicy(Qt::NoFocus);
    auto* shown = new QMenu(_show);
    shown->setToolTipsVisible(true);
    const auto view = [&](const char* name, const QString& text, const QKeySequence& key, const QString& tip, bool on,
                          const std::function<void(bool)>& run) {
        QAction* action = shown->addAction(text);
        action->setObjectName(name);
        action->setShortcut(key);
        action->setToolTip(tip);
        action->setCheckable(true);
        action->setChecked(on);
        connect(action, &QAction::toggled, this, run);
        // On the window as well, or the key only works with the menu open.
        addAction(action);
        return action;
    };
    _guide = view("paint3DGuide", "Guide", Qt::Key_G, "The unpainted model under the paint", true, [this](bool on) {
        _canvas->guide = on;
        _canvas->update();
    });
    _materials = view("paint3DMaterials", "Materials", QKeySequence(Qt::SHIFT | Qt::Key_G), "The model in its own colors and textures", false,
        [this](bool on) {
            _canvas->materials = on;
            if (on)
                _guide->setChecked(true);
            _canvas->update();
        });
    view("paint3DWire", "Wireframe", QKeySequence(Qt::SHIFT | Qt::Key_W), "The edges of the model's triangles", false, [this](bool on) {
        _canvas->wire = on;
        _canvas->update();
    });
    _bare = view("paint3DBare", "Bare Spots", Qt::Key_O, "Mark what the camera will see unpainted anywhere in the shot. Turn it off and on to look again", false,
        [this](bool on) {
            QApplication::setOverrideCursor(Qt::WaitCursor);
            _canvas->showBare(on);
            QApplication::restoreOverrideCursor();
            if (!on)
                statusBar()->clearMessage();
        });
    shown->addSeparator();
    _spin = view("paint3DSpin", "Turn Round", Qt::Key_Space, "Keep turning the view round the model", false, [this](bool on) { _canvas->setSpinning(on); });
    _show->setMenu(shown);
    _bar->addWidget(_show);
    addDrawings();

    const auto key = [&](const QKeySequence& sequence, const std::function<void()>& run) {
        auto* action = new QAction(this);
        action->setShortcut(sequence);
        connect(action, &QAction::triggered, this, run);
        addAction(action);
    };
    const auto resize = [this](double by) {
        if (_canvas->tool() == Paint3DCanvas::Tool::Strokes)
            _canvas->thickenChosen(by);
        else
            _size->setValue(static_cast<int>(by < 1.0 ? _size->value() * by : std::ceil(_size->value() * by)));
    };
    key(Qt::Key_BracketLeft, [resize] { resize(1.0 / 1.2); });
    key(Qt::Key_BracketRight, [resize] { resize(1.2); });
    key(Qt::Key_A, [on] { on->setCurrentIndex((on->currentIndex() + 1) % on->count()); });
    key(Qt::Key_F, [this] {
        if (_canvas->tool() == Paint3DCanvas::Tool::Place && !_canvas->picked().empty())
            _canvas->focusOnPicked();
        else
            _canvas->focusOn(_canvas->mapFromGlobal(QPointF(QCursor::pos())));
    });
    key(Qt::Key_Home, [this] { _canvas->fit(); });
    key(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z), [this] { redo(); });

    _hint = new QLabel;
    statusBar()->addWidget(_hint);
    auto* status = new QLabel;
    statusBar()->addPermanentWidget(status);
    _canvas->say = [status](const QString& text) { status->setText(text); };
    _canvas->changed = [this] { refresh(); };
    refresh();
    _canvas->setFocus();
}

/// A menu's button on the bar.
static QToolButton* menuButton(const char* name, const QString& text, const QString& tip)
{
    auto* made = new QToolButton;
    made->setObjectName(name);
    made->setText(text);
    made->setToolTip(tip);
    made->setPopupMode(QToolButton::InstantPopup);
    made->setFocusPolicy(Qt::NoFocus);
    auto* menu = new QMenu(made);
    menu->setToolTipsVisible(true);
    made->setMenu(menu);
    return made;
}

QAction* Paint3DWindow::menuItem(QMenu* menu, const char* name, const QString& text, const QKeySequence& key, const QString& tip,
    const std::function<void()>& run)
{
    QAction* action = menu->addAction(text);
    action->setObjectName(name);
    action->setShortcut(key);
    action->setToolTip(tip);
    connect(action, &QAction::triggered, this, run);
    // On the window as well, or the key only works with the menu open.
    addAction(action);
    return action;
}

QAction* Paint3DWindow::addOptions()
{
    QToolButton* button = menuButton("paint3DOptions", "Options", "More about how strokes are painted");
    QMenu* menu = button->menu();
    _modelColor = menuItem(menu, "paint3DModelColor", "Model Color", Qt::Key_T,
        "Give each stroke the model's own color where it begins, from its material or texture", [] {});
    _modelColor->setCheckable(true);
    connect(_modelColor, &QAction::toggled, this, [this](bool on) {
        _canvas->brush.modelColor = on;
        _color->setEnabled(!on);
    });
    QAction* one = menuItem(menu, "paint3DOneObject", "Keep to One Object", {}, "Keep each stroke to the object it begins on", [] {});
    one->setCheckable(true);
    one->setChecked(true);
    connect(one, &QAction::toggled, this, [this](bool on) { _canvas->brush.keepToObject = on; });
    menu->addSeparator();
    auto* lights = new QActionGroup(this);
    const char* const names[] = {"paint3DAnyLight", "paint3DInShadow", "paint3DInLight"};
    const char* const texts[] = {"In Any Light", "Only in Shadow", "Only in Light"};
    const char* const tips[] = {"Strokes always show", "Strokes show where the surface is turned away from the light, such as hatching",
        "Strokes show where the surface is turned to the light, such as highlights"};
    for (int i = 0; i < 3; ++i)
    {
        QAction* light = menuItem(menu, names[i], texts[i], {}, tips[i], [this, i] {
            _canvas->brush.light = static_cast<painted3d::SurfaceStroke::Light>(i);
            if (_canvas->tool() == Paint3DCanvas::Tool::Strokes)
                _canvas->lightChosen(_canvas->brush.light);
        });
        light->setCheckable(true);
        light->setChecked(i == 0);
        lights->addAction(light);
    }
    return _bar->addWidget(button);
}

void Paint3DWindow::addDrawings()
{
    _drawing = menuButton("paint3DDrawing", "Drawing", "Drawings that show in turn, painted frame by frame");
    QMenu* menu = _drawing->menu();
    using Do = Drawings;
    const auto item = [&](const char* name, const QString& text, const QKeySequence& key, const QString& tip, Do what) {
        _drawingItems.push_back(menuItem(menu, name, text, key, tip, [this, what] {
            _canvas->end();
            if (drawings)
                drawings(what);
        }));
    };
    item("paint3DNewDrawing", "New Drawing", QKeySequence(Qt::SHIFT | Qt::Key_N), "Begin an empty drawing on this frame, shown until the next one", Do::Fresh);
    item("paint3DDuplicateDrawing", "Duplicate Drawing", QKeySequence(Qt::SHIFT | Qt::Key_D), "Begin a drawing on this frame as a copy of the one before it",
        Do::Copy);
    item("paint3DNoDrawing", "No Drawing from Here", {}, "Show only what is painted on all frames from here on", Do::None);
    menu->addSeparator();
    item("paint3DDrawingBefore", "Previous Drawing", Qt::Key_Comma, "Go to where the drawing before begins", Do::Before);
    item("paint3DDrawingAfter", "Next Drawing", Qt::Key_Period, "Go to where the next drawing begins", Do::After);
    menu->addSeparator();
    _onion = menuItem(menu, "paint3DOnionSkin", "Onion Skin", QKeySequence(Qt::SHIFT | Qt::Key_O), "Show the drawings before and after faintly", [] {});
    _onion->setCheckable(true);
    connect(_onion, &QAction::toggled, this, [this] {
        if (drawings)
            drawings(Do::Skins);
    });
    QAction* all = menuItem(menu, "paint3DAllDrawings", "Paint on All Frames", {}, "New strokes are there all the time, whichever drawing shows", [] {});
    all->setCheckable(true);
    connect(all, &QAction::toggled, this, [this](bool on) { _canvas->onAllDrawings = on; });
    _bar->addWidget(_drawing);
}

QAction* Paint3DWindow::act(const QString& text, const QKeySequence& key, const QString& tip, const std::function<void()>& run,
    QAction* before)
{
    auto* action = new QAction(text, this);
    action->setShortcut(key);
    action->setToolTip(tip + (key.isEmpty() ? QString() : " (" + key.toString(QKeySequence::NativeText) + ")"));
    connect(action, &QAction::triggered, this, run);
    _bar->insertAction(before, action);
    return action;
}

void Paint3DWindow::undo()
{
    _canvas->end();
    if (undoing && canUndo && canUndo())
        undoing();
    refresh();
    _canvas->update();
}

void Paint3DWindow::whilePlacing(QAction* action)
{
    _placing.push_back(action);
    refresh();
}

QAction* Paint3DWindow::placingKey(const QKeySequence& key, const std::function<void()>& run)
{
    auto* action = new QAction(this);
    action->setShortcut(key);
    connect(action, &QAction::triggered, this, run);
    addAction(action);
    _placing.push_back(action);
    return action;
}

void Paint3DWindow::setLayout3D(Layout layout)
{
    _layout3D = std::move(layout);
    using Handles = Paint3DCanvas::Handles;
    QAction* before = nullptr;
    for (QAction* action : _bar->actions())
        if (_bar->widgetForAction(action) == _show)
            before = action;
    const auto button = [&](const char* name, QAction* action) {
        _bar->widgetForAction(action)->setObjectName(name);
        _placing.push_back(action);
        return action;
    };
    const auto widget = [&](QWidget* made) {
        QAction* action = _bar->insertWidget(before, made);
        _placing.push_back(action);
        return action;
    };
    _handles[0] = button("paint3DMove", act("Move", Qt::Key_W, "Handles that move the models picked", [this] { setHandles(Handles::Move); }, before));
    _handles[1] = button("paint3DTurn", act("Turn", Qt::Key_R, "Rings that turn the models picked", [this] { setHandles(Handles::Turn); }, before));
    _handles[2] = button("paint3DResize", act("Resize", Qt::Key_S,
        "Handles that resize the models picked: the middle all of them, the ends one model along its own width, height or depth",
        [this] { setHandles(Handles::Size); }, before));
    for (QAction* action : _handles)
        action->setCheckable(true);
    const auto box = [&](const char* name, const QString& text, const QString& tip, bool on, const std::function<void(bool)>& run) {
        auto* made = new QCheckBox(text);
        made->setObjectName(name);
        made->setToolTip(tip);
        made->setChecked(on);
        made->setFocusPolicy(Qt::NoFocus);
        connect(made, &QCheckBox::toggled, this, run);
        widget(made);
        return made;
    };
    auto* own = box("paint3DOwnAxes", "Own axes", "The handles go along the model's own axes, as it is turned, and not the scene's (X)", false,
        [this](bool on) {
            _canvas->ownAxes = on;
            _canvas->update();
        });
    _snap = box("paint3DSnap", "Snap", "Move onto a grid, turn by 15\u00b0 and resize by whole steps (N). Ctrl on a handle turns this round", false,
        [this](bool on) {
            _canvas->snap = on;
            _canvas->update();
        });
    _step = new QDoubleSpinBox;
    _step->setObjectName("paint3DStep");
    _step->setDecimals(3);
    _step->setRange(0.001, 100000.0);
    _step->setFocusPolicy(Qt::ClickFocus);
    _step->setKeyboardTracking(false);
    _step->setButtonSymbols(QAbstractSpinBox::NoButtons);
    _step->setFixedWidth(58);
    _step->setToolTip("The grid's step, in the scene's units");
    connect(_step, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        _canvas->step = value;
        _canvas->update();
    });
    widget(_step);
    auto* surfaces = box("paint3DSurfaces", "On surfaces", "A model you drag stands on whatever is under it, such as a hill or a roof (V)", false,
        [this](bool on) { _canvas->onSurfaces = on; });
    auto* edges = box("paint3DToEdges", "To edges", "A model you move snaps to the corners and edges of the others (J)", false,
        [this](bool on) { _canvas->toEdges = on; });

    auto* add = new QToolButton;
    add->setObjectName("paint3DAdd");
    add->setText("Add");
    add->setToolTip("Put a plain shape or another model in the scene");
    add->setPopupMode(QToolButton::InstantPopup);
    add->setFocusPolicy(Qt::NoFocus);
    auto* shapes = new QMenu(add);
    for (int i = 0; i < painted3d::kShapes; ++i)
        shapes->addAction(painted3d::shapeName(static_cast<painted3d::Shape>(i)), this, [this, i] { _layout3D.addShape(i); });
    shapes->addSeparator();
    shapes->addAction("Model from File...", this, [this] { _layout3D.addModel(); });
    add->setMenu(shapes);
    widget(add);
    // By how they stand on the bar now, before the rest is put there.
    for (QWidget* each : std::initializer_list<QWidget*>{own, surfaces, edges, add})
        for (QAction* action : _bar->actions())
            if (_bar->widgetForAction(action) == each)
                _notStamping.push_back(action);
    QAction* twin = button("paint3DDuplicate", act("Duplicate", QKeySequence(Qt::CTRL | Qt::Key_D),
        "Copy the models picked with their paint. After you move a copy, Duplicate again carries on in the same way", [this] { _layout3D.duplicate(); }, before));
    _needPicked.push_back(twin);
    _stamp = act("Stamp", Qt::Key_D, "Click or drag to put copies of the models picked where you point, with their paint",
        [this] { setTool(_canvas->tool() == Paint3DCanvas::Tool::Stamp ? Paint3DCanvas::Tool::Place : Paint3DCanvas::Tool::Stamp); }, before);
    _stamp->setCheckable(true);
    button("paint3DStamp", _stamp);
    _needPicked.push_back(_stamp);
    box("paint3DShare", "Share paint",
        "New copies share the paint of the model they are made from: paint or erase on one and it is on all. Off, each has paint of its own", _canvas->share,
        [this](bool on) { _canvas->share = on; });
    auto* vary = new QCheckBox("Vary");
    vary->setObjectName("paint3DVary");
    vary->setToolTip("Turn and size each stamped copy a little differently");
    vary->setChecked(_canvas->vary);
    vary->setFocusPolicy(Qt::NoFocus);
    connect(vary, &QCheckBox::toggled, this, [this](bool on) { _canvas->vary = on; });
    _vary = _bar->insertWidget(before, vary);
    auto* lean = new QCheckBox("Lean");
    lean->setObjectName("paint3DLean");
    lean->setToolTip("Lean each stamped copy with the slope it stands on");
    lean->setFocusPolicy(Qt::NoFocus);
    connect(lean, &QCheckBox::toggled, this, [this](bool on) { _canvas->lean = on; });
    _lean = _bar->insertWidget(before, lean);
    auto* area = new QSlider(Qt::Horizontal);
    area->setObjectName("paint3DArea");
    area->setRange(0, 400);
    area->setFixedWidth(80);
    area->setToolTip("How wide a circle the copies are strewn over: all the way left puts them where you point");
    area->setFocusPolicy(Qt::NoFocus);
    connect(area, &QSlider::valueChanged, this, [this](int value) {
        _canvas->area = value;
        _canvas->update();
    });
    _areaName = _bar->insertWidget(before, new QLabel(" Area "));
    _area = _bar->insertWidget(before, area);
    _spacingName = _bar->insertWidget(before, new QLabel(" Spacing "));
    auto* spacing = new QSlider(Qt::Horizontal);
    spacing->setObjectName("paint3DSpacing");
    spacing->setRange(20, 400);
    spacing->setValue(100);
    spacing->setFixedWidth(80);
    spacing->setToolTip("How far apart the copies are while you drag");
    spacing->setFocusPolicy(Qt::NoFocus);
    connect(spacing, &QSlider::valueChanged, this, [this](int value) { _canvas->spacing = value / 100.0; });
    _spacing = _bar->insertWidget(before, spacing);

    auto* more = new QToolButton;
    more->setObjectName("paint3DMore");
    more->setText("Arrange");
    more->setToolTip("More to do with the models picked");
    more->setPopupMode(QToolButton::InstantPopup);
    more->setFocusPolicy(Qt::NoFocus);
    auto* menu = new QMenu(more);
    const auto item = [&](const char* name, const QString& text, const QKeySequence& key, const std::function<void()>& run, bool needs = true) {
        QAction* action = menu->addAction(text);
        action->setObjectName(name);
        action->setShortcut(key);
        connect(action, &QAction::triggered, this, run);
        // On the window as well, or the key only works with the menu open.
        addAction(action);
        _placing.push_back(action);
        if (needs)
            _needPicked.push_back(action);
    };
    item("paint3DDrop", "Drop onto What Is Below", Qt::Key_End, [this] {
        if (!_canvas->drop())
            statusBar()->showMessage("There is nothing under it to stand on.", 4000);
    });
    item("paint3DJoin", "Join into One", QKeySequence(Qt::CTRL | Qt::Key_J), [this] { _layout3D.join(); });
    item("paint3DSeparate", "Separate into Objects", QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_J), [this] { _layout3D.separate(); });
    item("paint3DReplace", "Replace Model...", QKeySequence(), [this] { _layout3D.replace(); });
    item("paint3DUnshare", "Give Its Own Paint", Qt::Key_U, [this] { _layout3D.unshare(); });
    item("paint3DSharePaint", "Share Paint of the Last Picked", QKeySequence(Qt::SHIFT | Qt::Key_U), [this] { _layout3D.share(); });
    _sharePaint = _needPicked.back();
    item("paint3DRename", "Rename", Qt::Key_F2, [this] { _models->edit(_canvas->picked().back()); });
    item("paint3DHide", "Hide", Qt::Key_H, [this] {
        _layout3D.show(std::vector<size_t>(_canvas->picked()), false);
        _canvas->setPicked({});
    });
    item("paint3DLock", "Lock", Qt::Key_L, [this] { _layout3D.lock(std::vector<size_t>(_canvas->picked()), true); });
    item("paint3DUnlockAll", "Unlock All", QKeySequence(Qt::SHIFT | Qt::Key_L), [this] { _layout3D.unlockAll(); }, false);
    menu->addSeparator();
    item("paint3DSelectAll", "Select All", QKeySequence::SelectAll, [this] { _canvas->pickAll(); }, false);
    item("paint3DSelectNone", "Select None", Qt::Key_Escape, [this] {
        _canvas->tool() == Paint3DCanvas::Tool::Stamp ? setTool(Paint3DCanvas::Tool::Place) : _canvas->setPicked({});
    }, false);
    menu->addSeparator();
    item("paint3DDelete", "Delete", Qt::Key_Delete, [this] { _layout3D.remove(); });
    menu->addSeparator();
    auto* way = new QAction("Camera's Path", this);
    way->setObjectName("paint3DCameraPath");
    way->setCheckable(true);
    way->setShortcut(Qt::Key_P);
    connect(way, &QAction::toggled, this, [this](bool on) { _layout3D.showCameraWay(on); });
    menu->addAction(way);
    addAction(way);
    _placing.push_back(way);
    _models = new Paint3DModels(_canvas, _layout3D.signs, this);
    addDockWidget(Qt::RightDockWidgetArea, _models);
    resizeDocks({_models}, {210}, Qt::Horizontal);
    _models->picked = [this](std::vector<size_t> items) {
        _canvas->end();
        // Picked first: the list goes by the canvas whenever that changes.
        _canvas->setPicked(std::move(items));
        setTool(Paint3DCanvas::Tool::Place);
    };
    _models->renamed = [this](size_t which, const std::string& name) { _layout3D.rename(which, name); };
    _models->shown = [this](const std::vector<size_t>& items, bool on) { _layout3D.show(items, on); };
    _models->locked = [this](const std::vector<size_t>& items, bool on) { _layout3D.lock(items, on); };
    QAction* list = _models->toggleViewAction();
    list->setObjectName("paint3DShowModels");
    list->setText("List of Models");
    list->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_M));
    menu->addAction(list);
    addAction(list);
    more->setMenu(menu);
    widget(more);

    placingKey(Qt::Key_X, [own] { own->toggle(); });
    placingKey(Qt::Key_N, [this] { _snap->toggle(); });
    placingKey(Qt::Key_J, [edges] { edges->toggle(); });
    placingKey(Qt::Key_V, [surfaces] { surfaces->toggle(); });
    placingKey(Qt::Key_Left, [this] { _canvas->nudge(-1.0, 0.0, 0.0); });
    placingKey(Qt::Key_Right, [this] { _canvas->nudge(1.0, 0.0, 0.0); });
    placingKey(Qt::Key_Up, [this] { _canvas->nudge(0.0, 0.0, -1.0); });
    placingKey(Qt::Key_Down, [this] { _canvas->nudge(0.0, 0.0, 1.0); });
    placingKey(Qt::Key_PageUp, [this] { _canvas->nudge(0.0, 1.0, 0.0); });
    placingKey(Qt::Key_PageDown, [this] { _canvas->nudge(0.0, -1.0, 0.0); });
    refresh();
}

void Paint3DWindow::setHandles(Paint3DCanvas::Handles handles)
{
    _canvas->end();
    _canvas->handles = handles;
    setTool(Paint3DCanvas::Tool::Place);
}

void Paint3DWindow::fitStep()
{
    if (_step)
        _step->setValue(_canvas->fittingStep());
}

void Paint3DWindow::setMaterials(bool on)
{
    // Not through the box when it is so already: the guide may be hidden.
    _materials->setChecked(on);
}

void Paint3DWindow::redo()
{
    _canvas->end();
    if (redoing && canRedo && canRedo())
        redoing();
    refresh();
    _canvas->update();
}

void Paint3DWindow::refresh()
{
    _undo->setEnabled(canUndo && canUndo());
    _redo->setEnabled(canRedo && canRedo());
    _paint->setChecked(_canvas->tool() == Paint3DCanvas::Tool::Paint);
    const bool stamping = _canvas->tool() == Paint3DCanvas::Tool::Stamp;
    const bool placing = _canvas->tool() == Paint3DCanvas::Tool::Place || stamping;
    size_t sharing = 0;
    if (placing && !stamping && _canvas->scene() && !_canvas->picked().empty())
    {
        // How many others have the paint of the one picked last.
        const std::vector<painted3d::Item>& items = _canvas->scene()->model->items;
        const auto whose = [&](size_t i) { return items[i].like < 0 ? i : static_cast<size_t>(items[i].like); };
        const size_t one = _canvas->picked().back();
        for (size_t i = 0; one < items.size() && i < items.size(); ++i)
            sharing += i != one && whose(i) == whose(one);
    }
    _hint->setText(sharing > 0 ? QString(sharing == 1 ? "Shares its paint with 1 other: painting one paints both. U gives it paint of its own"
                                                      : "Shares its paint with %1 others: painting one paints all. U gives it paint of its own").arg(sharing)
            : _canvas->tool() == Paint3DCanvas::Tool::Strokes
            ? "Click picks a stroke, Shift-click one more, or drag a frame around some. Drag a stroke to bend it, Shift-drag to move those picked. [ and ] thin and thicken"
            : stamping ? "Click to put a copy there, or drag for a row of them; Area strews them over a circle. Esc goes back to placing"
            : placing
            ? _canvas->shaping()
            ? "Drag the point or its handles to shape the path, Shift-drag up and down. Ctrl-click the point to smooth it again"
            : "Click picks a model, Shift-click one more. Drag it along the ground, Shift-drag up and down, Ctrl-drag to turn, or use the handles"
            : "Right-drag or Alt-drag turns, middle-drag moves, the wheel zooms, Ctrl-wheel goes forward, F looks at the pointer, Ctrl-click takes a color");
    _place->setChecked(placing);
    _place->setVisible(static_cast<bool>(_canvas->placed));
    for (QAction* action : _placing)
        action->setVisible(placing && _canvas->placed);
    const bool choosing = _canvas->tool() == Paint3DCanvas::Tool::Strokes;
    for (QAction* action : _brushes)
        action->setVisible(!placing && !choosing);
    for (QAction* action : _heights)
        action->setVisible(!placing && !choosing && _canvas->brush.on == painted3d::HandBrush::On::Above);
    for (QAction* action : _alsoForStrokes)
        action->setVisible(!placing);
    for (QAction* action : _forStrokes)
    {
        action->setVisible(choosing);
        action->setEnabled(choosing && !_canvas->chosen().empty());
    }
    _strokes->setChecked(choosing);
    for (QAction* action : _notStamping)
        action->setVisible(placing && !stamping && _canvas->placed);
    // Keys that aren't shown on the bar would work all the same.
    for (QAction* action : _placing)
        action->setEnabled(placing);
    for (QAction* action : _needPicked)
        action->setEnabled(placing && !_canvas->picked().empty());
    if (_sharePaint)
        _sharePaint->setEnabled(placing && _canvas->picked().size() > 1);
    for (int i = 0; i < 3; ++i)
        if (_handles[i])
            _handles[i]->setChecked(!stamping && static_cast<int>(_canvas->handles) == i);
    if (_stamp)
    {
        _stamp->setChecked(stamping);
        _vary->setVisible(stamping);
        _lean->setVisible(stamping);
        _area->setVisible(stamping);
        _areaName->setVisible(stamping);
        _spacingName->setVisible(stamping);
        _spacing->setVisible(stamping);
    }
    _erase->setChecked(_canvas->tool() == Paint3DCanvas::Tool::Erase);
    const painted3d::Color& c = _canvas->brush.color;
    QPixmap swatch(28, 16);
    swatch.fill(QColor::fromRgbF(c.r, c.g, c.b));
    _color->setIcon(swatch);
    _color->setIconSize(swatch.size());
    _bare->setVisible(static_cast<bool>(_canvas->findBare));
    const bool held = static_cast<bool>(drawings);
    for (QAction* action : _bar->actions())
        if (_bar->widgetForAction(action) == _drawing)
            action->setVisible(held && !placing);
    for (QAction* action : _drawingItems)
        action->setEnabled(held && !placing);
    _drawing->setText(_canvas->air().drawing != 0 ? QString("Drawing %1").arg(_canvas->air().drawing) : "Drawing");
    refreshModels();
    if (refreshed)
        refreshed();
}

void Paint3DWindow::refreshModels()
{
    if (_models)
        _models->refresh();
}

QSlider* Paint3DWindow::slider(const QString& name, const QString& tip, int least, int most, int value,
    const std::function<void(int)>& run)
{
    _bar->addWidget(new QLabel(" " + name + " "));
    auto* made = new QSlider(Qt::Horizontal);
    made->setObjectName("paint3D" + name);
    made->setRange(least, most);
    made->setValue(value);
    made->setFixedWidth(90);
    made->setToolTip(tip);
    made->setFocusPolicy(Qt::NoFocus);
    connect(made, &QSlider::valueChanged, this, run);
    _bar->addWidget(made);
    return made;
}

QCheckBox* Paint3DWindow::check(const QString& text, const QString& tip, bool on, const std::function<void(bool)>& run)
{
    auto* box = new QCheckBox(text);
    box->setToolTip(tip);
    box->setChecked(on);
    box->setFocusPolicy(Qt::NoFocus);
    connect(box, &QCheckBox::toggled, this, run);
    _bar->addWidget(box);
    return box;
}

void Paint3DWindow::setTool(Paint3DCanvas::Tool tool)
{
    if (tool != Paint3DCanvas::Tool::Paint && tool != Paint3DCanvas::Tool::Erase)
        _spin->setChecked(false);
    _canvas->setTool(tool);
    refresh();
}

void Paint3DWindow::chooseColor()
{
    const painted3d::Color& c = _canvas->brush.color;
    auto* dialog = new QColorDialog(QColor::fromRgbF(c.r, c.g, c.b), this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QColorDialog::colorSelected, this, [this](const QColor& chosen) {
        _canvas->brush.color = {chosen.redF(), chosen.greenF(), chosen.blueF()};
        if (_canvas->tool() == Paint3DCanvas::Tool::Strokes)
            _canvas->recolorChosen();
        refresh();
    });
    dialog->open();
}
