#pragma once

#include <QDockWidget>
#include <QIcon>

#include <functional>
#include <string>
#include <vector>

class Paint3DCanvas;
class QLineEdit;
class QTreeWidgetItem;

/// The list of a scene's models beside the canvas it is painted on: the
/// models by name, with an eye and a padlock each. What is picked in the one
/// is picked in the other.
class Paint3DModels : public QDockWidget
{
public:
    /// The signs for shown, hidden, locked and not, made again when the
    /// theme's colors change.
    struct Signs
    {
        QIcon shown, hidden, locked, unlocked;
    };
    Paint3DModels(Paint3DCanvas* canvas, std::function<Signs()> signs, QWidget* parent);

    /// These were picked in the list, the one last clicked at the end.
    std::function<void(std::vector<size_t> items)> picked;
    std::function<void(size_t item, const std::string& name)> renamed;
    std::function<void(const std::vector<size_t>& items, bool on)> shown;
    std::function<void(const std::vector<size_t>& items, bool on)> locked;

    /// Brings the list in line with the canvas. Quick when it is already.
    void refresh();
    /// Has the name of a model be typed.
    void edit(size_t item);

protected:
    void changeEvent(QEvent* event) override;

private:
    class Tree;
    /// What a model's row says.
    struct Row
    {
        QTreeWidgetItem* row = nullptr;
        std::string name;
        bool shown = true;
        bool locked = false;
        size_t sharing = 0;
    };

    void filter();
    void toggle(QTreeWidgetItem* row, int column);
    void selected();

    Paint3DCanvas* _canvas = nullptr;
    Tree* _tree = nullptr;
    QLineEdit* _find = nullptr;
    const void* _scene = nullptr;
    /// By the models' numbers; those taken out have no row.
    std::vector<Row> _rows;
    bool _filling = false;
    std::function<Signs()> _makeSigns;
    Signs _signs;
};
