#pragma once

#include "paint3d_canvas.h"

#include <QMainWindow>

#include <functional>

class QAction;
class QComboBox;
class QCheckBox;
class QKeySequence;
class QSlider;
class QToolBar;
class QToolButton;

/// The window a 3D scene is painted in: its canvas under a bar of brushes.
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

    Paint3DCanvas* canvas() const { return _canvas; }
    QToolBar* toolBar() const { return _bar; }
    /// A button on the bar, before \a before or at its end.
    QAction* act(const QString& text, const QKeySequence& key, const QString& tip, const std::function<void()>& run,
        QAction* before = nullptr);

    /// Shows the model in its own colors, as the box on the bar does.
    void setMaterials(bool on);

    void undo();
    void redo();
    /// Shows \a action only while models are placed.
    void whilePlacing(QAction* action);
    /// Brings the bar in line with the canvas and the history.
    void refresh();

private:
    QSlider* slider(const QString& name, const QString& tip, int least, int most, int value, const std::function<void(int)>& run);
    QCheckBox* check(const QString& text, const QString& tip, bool on, const std::function<void(bool)>& run);
    void setTool(Paint3DCanvas::Tool tool);
    void chooseColor();

    Paint3DCanvas* _canvas = nullptr;
    QToolBar* _bar = nullptr;
    QAction* _paint = nullptr;
    QAction* _erase = nullptr;
    QAction* _place = nullptr;
    std::vector<QAction*> _placing;
    class QLabel* _hint = nullptr;
    QAction* _undo = nullptr;
    QAction* _redo = nullptr;
    QToolButton* _color = nullptr;
    QSlider* _size = nullptr;
    QCheckBox* _guide = nullptr;
    QCheckBox* _materials = nullptr;
    QCheckBox* _modelColor = nullptr;
    QCheckBox* _spin = nullptr;
};
