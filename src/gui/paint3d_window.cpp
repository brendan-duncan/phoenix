#include "paint3d_window.h"

#include <QAction>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QCursor>
#include <QLabel>
#include <QSlider>
#include <QStatusBar>
#include <QToolBar>
#include <QToolButton>

#include <cmath>

Paint3DWindow::Paint3DWindow(QWidget* parent)
    : QMainWindow(parent)
{
    resize(1280, 800);
    _canvas = new Paint3DCanvas;
    _canvas->setObjectName("paint3DCanvas");
    setCentralWidget(_canvas);
    _bar = addToolBar("Paint");
    _bar->setMovable(false);
    _bar->setToolButtonStyle(Qt::ToolButtonTextOnly);
    setContextMenuPolicy(Qt::NoContextMenu);

    _paint = act("Paint", Qt::Key_B, "Paint on the model", [this] { setTool(Paint3DCanvas::Tool::Paint); });
    _erase = act("Erase", Qt::Key_E, "Rub out the strokes on top", [this] { setTool(Paint3DCanvas::Tool::Erase); });
    _place = act("Place", Qt::Key_M,
        "Move the scene's models: drag along the ground, Shift-drag up and down, Ctrl-drag to turn", [this] { setTool(Paint3DCanvas::Tool::Place); });
    _place->setCheckable(true);
    _paint->setCheckable(true);
    _erase->setCheckable(true);
    _bar->widgetForAction(_place)->setObjectName("paint3DPlace");
    _bar->widgetForAction(_paint)->setObjectName("paint3DPaint");
    _bar->widgetForAction(_erase)->setObjectName("paint3DErase");
    _undo = act("Undo", QKeySequence::Undo, "Undo", [this] { undo(); });
    _redo = act("Redo", QKeySequence(Qt::CTRL | Qt::Key_Y), "Redo", [this] { redo(); });
    _bar->addSeparator();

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
    _bar->addWidget(_color);
    _modelColor = check("Model color", "Give each stroke the model's own color where it begins, from its material or texture (T)", false,
        [this](bool on) {
            _canvas->brush.modelColor = on;
            _color->setEnabled(!on);
        });
    _modelColor->setObjectName("paint3DModelColor");
    _size = slider("Size", "The brush's width ([ and ])", 2, 200, 28, [this](int v) {
        _canvas->brush.size = v;
        _canvas->update();
    });
    slider("Opacity", "How much of what is under it a stroke covers", 5, 100, 100,
        [this](int v) { _canvas->brush.opacity = static_cast<float>(v) / 100.0f; });
    check("One object", "Keep each stroke to the object it begins on", true,
        [this](bool on) { _canvas->brush.keepToObject = on; });
    _guide = check("Guide", "Show the unpainted model under the paint (G)", true, [this](bool on) {
        _canvas->guide = on;
        _canvas->update();
    });
    _materials = check("Materials", "Show the model in its own colors and textures (Shift+G)", false, [this](bool on) {
        _canvas->materials = on;
        if (on)
            _guide->setChecked(true);
        _canvas->update();
    });
    _materials->setObjectName("paint3DMaterials");
    _spin = check("Spin", "Turn the model round (Space)", false, [this](bool on) { _canvas->setSpinning(on); });

    const auto key = [&](const QKeySequence& sequence, const std::function<void()>& run) {
        auto* action = new QAction(this);
        action->setShortcut(sequence);
        connect(action, &QAction::triggered, this, run);
        addAction(action);
    };
    key(Qt::Key_BracketLeft, [this] { _size->setValue(static_cast<int>(_size->value() / 1.2)); });
    key(Qt::Key_BracketRight, [this] { _size->setValue(static_cast<int>(std::ceil(_size->value() * 1.2))); });
    key(Qt::Key_G, [this] { _guide->toggle(); });
    key(QKeySequence(Qt::SHIFT | Qt::Key_G), [this] { _materials->toggle(); });
    key(Qt::Key_T, [this] { _modelColor->toggle(); });
    key(Qt::Key_Space, [this] { _spin->toggle(); });
    key(Qt::Key_F, [this] { _canvas->focusOn(_canvas->mapFromGlobal(QPointF(QCursor::pos()))); });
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
    _hint->setText(_canvas->tool() == Paint3DCanvas::Tool::Place
            ? "Drag a model along the ground, Shift-drag up and down, Ctrl-drag to turn it; right-drag turns the view, middle-drag moves it"
            : "Right-drag or Alt-drag turns, middle-drag moves, the wheel zooms, Ctrl-wheel goes forward, F looks at the pointer, Ctrl-click takes a color");
    _place->setChecked(_canvas->tool() == Paint3DCanvas::Tool::Place);
    _place->setVisible(static_cast<bool>(_canvas->placed));
    for (QAction* action : _placing)
        action->setVisible(_canvas->tool() == Paint3DCanvas::Tool::Place && _canvas->placed);
    _erase->setChecked(_canvas->tool() == Paint3DCanvas::Tool::Erase);
    const painted3d::Color& c = _canvas->brush.color;
    QPixmap swatch(28, 16);
    swatch.fill(QColor::fromRgbF(c.r, c.g, c.b));
    _color->setIcon(swatch);
    _color->setIconSize(swatch.size());
    if (refreshed)
        refreshed();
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
        refresh();
    });
    dialog->open();
}
