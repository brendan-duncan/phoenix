#pragma once

#include "paint3d_canvas.h"
#include "paint3d_icons.h"
#include "paint3d_models.h"

#include <QMainWindow>

#include <functional>

class QAction;
class QComboBox;
class QKeySequence;
class QSlider;
class QToolBar;
class QToolButton;

/// The window a 3D scene is painted in: its canvas, with the tools down the
/// left side, and above it a bar of commands and one of the tool's settings.
/// What undo goes back through is the owner's to say.
class Paint3DWindow : public QMainWindow
{
public:
    explicit Paint3DWindow(QWidget* parent);

    std::function<void()> undoing;
    std::function<void()> redoing;
    std::function<bool()> canUndo;
    std::function<bool()> canRedo;
    /// Called at the end of every refresh().
    std::function<void()> refreshed;

    /// What laying out a scene needs its owner for: adding one of the shapes
    /// (painted3d::Shape) or a model from a file, and what is done to the
    /// models picked. Without them there is no Place on the bar.
    struct Layout
    {
        std::function<void(int shape)> addShape;
        std::function<void()> addModel;
        std::function<void()> duplicate;
        std::function<void()> join;
        std::function<void()> separate;
        /// Has another file's model in place of the one picked last.
        std::function<void()> replace;
        /// Gives them paint of their own instead of shared.
        std::function<void()> unshare;
        /// Has them share the paint of the one picked last.
        std::function<void()> share;
        std::function<void()> remove;
        /// These are done to the models given.
        std::function<void(const std::vector<size_t>& items, bool on)> show;
        std::function<void(const std::vector<size_t>& items, bool on)> lock;
        std::function<void()> unlockAll;
        std::function<void(size_t item, const std::string& name)> rename;
        std::function<Paint3DModels::Signs()> signs;
        /// Shows the camera's way, or not.
        std::function<void(bool on)> showCameraWay;
    };
    void setLayout3D(Layout layout);
    /// Sets the grid's step to suit the scene.
    void fitStep();
    /// Goes to placing models.
    void startPlacing() { setTool(Paint3DCanvas::Tool::Place); }

    /// What to do with the drawings shown in turn: begin one on this frame,
    /// empty or as a copy, or none, or go to another; or whether those
    /// before and after show has changed.
    enum class Drawings
    {
        Fresh,
        Copy,
        None,
        Before,
        After,
        Skins
    };
    std::function<void(Drawings what)> drawings;
    bool onionSkin() const { return _onion->isChecked(); }

    Paint3DCanvas* canvas() const { return _canvas; }
    QToolBar* toolBar() const { return _bar; }
    /// A button at the end of the bar of commands.
    QAction* act(const char* name, paint3dicons::Icon icon, const QString& text, const QKeySequence& key, const QString& tip,
        const std::function<void()>& run);

    /// Shows the model in its own colors, as Show > Materials does.
    void setMaterials(bool on);

    void undo();
    void redo();
    /// Has \a action work only while there are models picked.
    void whilePicked(QAction* action);
    /// Brings the bar in line with the canvas and the history.
    void refresh();
    /// Brings the list of models in line with how they stand.
    void refreshModels();

private:
    QSlider* slider(const QString& name, const QString& tip, int least, int most, int value, const std::function<void(int)>& run,
        std::vector<QAction*>& with);
    /// A button on \a bar, before \a before or at its end.
    QAction* put(QToolBar* bar, const char* name, paint3dicons::Icon icon, const QString& text, const QKeySequence& key, const QString& tip,
        const std::function<void()>& run, Qt::ToolButtonStyle style = Qt::ToolButtonIconOnly, QAction* before = nullptr);
    /// The menu of the brush's options, and that of the drawings.
    QAction* addOptions();
    void addDrawings();
    QAction* menuItem(class QMenu* menu, const char* name, const QString& text, const QKeySequence& key, const QString& tip,
        const std::function<void()>& run);
    void setTool(Paint3DCanvas::Tool tool);
    void setHandles(Paint3DCanvas::Handles handles);
    /// Has a key work only while models are placed.
    QAction* placingKey(const QKeySequence& key, const std::function<void()>& run);
    void chooseColor();

    Paint3DCanvas* _canvas = nullptr;
    QToolBar* _bar = nullptr;
    QToolBar* _tools = nullptr;
    /// What the tool in use can be set to.
    QToolBar* _settings = nullptr;
    QAction* _paint = nullptr;
    QAction* _erase = nullptr;
    QAction* _strokes = nullptr;
    /// What is only for strokes picked, and those of the brush's that are
    /// for them too.
    std::vector<QAction*> _forStrokes;
    std::vector<QAction*> _alsoForStrokes;
    /// How high above the surface to paint, shown when that is where.
    std::vector<QAction*> _heights;
    QAction* _place = nullptr;
    std::vector<QAction*> _placing;
    /// Those that stay in sight while there is nothing to place.
    std::vector<QAction*> _enabledPlacing;
    QAction* _delete = nullptr;
    QAction* _afterDelete = nullptr;
    QAction* _stampLine = nullptr;
    /// The brush's things on the bar, which make room for them.
    std::vector<QAction*> _brushes;
    Layout _layout3D;
    Paint3DModels* _models = nullptr;
    QAction* _stamp = nullptr;
    QAction* _handles[3] = {};
    QAction* _spacing = nullptr;
    QAction* _vary = nullptr;
    /// What is only for placing, which makes room while stamping.
    std::vector<QAction*> _notStamping;
    QAction* _lean = nullptr;
    QAction* _area = nullptr;
    QAction* _areaName = nullptr;
    QAction* _spacingName = nullptr;
    /// Those that need models picked, and what they need of them.
    std::vector<QAction*> _needPicked;
    QAction* _sharePaint = nullptr;
    class QDoubleSpinBox* _step = nullptr;
    class QLabel* _hint = nullptr;
    QAction* _undo = nullptr;
    QAction* _redo = nullptr;
    QToolButton* _color = nullptr;
    QSlider* _size = nullptr;
    /// What to see beside the paint, in the menu of one button.
    QToolButton* _show = nullptr;
    QAction* _guide = nullptr;
    QAction* _materials = nullptr;
    QAction* _bare = nullptr;
    QAction* _spin = nullptr;
    QAction* _modelColor = nullptr;
    /// Drawings shown in turn.
    QToolButton* _drawing = nullptr;
    QAction* _drawingOnBar = nullptr;
    std::vector<QAction*> _drawingItems;
    QAction* _onion = nullptr;
};
