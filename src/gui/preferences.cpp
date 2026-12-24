#include "preferences.h"

#include "app_identity.h"
#include "autosave.h"
#include "movie_hooks.h"

#include <QCheckBox>
#include "mcp_server.h"
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QPushButton>
#include <QLineEdit>
#include <QPainter>
#include <QPixmap>
#include <QSettings>
#include "hot_text.h"
#include "swatch_popup.h"
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>

namespace Preferences {

namespace {

struct Values
{
    bool loaded = false;
    bool showStarters = false;
    int undoLevels = 200;
    double clickPixels = 4.0;
    double connectPixels = 15.0;
    bool penPreview = true;
    bool solidPoints = false;
    bool layerHighlight = true;
    QColor highlight = QColor(0, 170, 255);
};

Values& store()
{
    static Values values;
    return values;
}

const Values& current()
{
    if (!store().loaded)
        reload();
    return store();
}

} // namespace

void reload()
{
    QSettings settings;
    Values& v = store();
    v.loaded = true;
    v.showStarters = !app_identity::studioEdition() && settings.value("preferences/showStarters", true).toBool();
    v.undoLevels = settings.value("preferences/undoLevels", 200).toInt();
    v.clickPixels = settings.value("preferences/clickPixels", 4.0).toDouble();
    v.connectPixels = settings.value("preferences/connectPixels", 15.0).toDouble();
    v.penPreview = settings.value("preferences/penPreview", true).toBool();
    v.solidPoints = settings.value("preferences/solidPoints", false).toBool();
    v.layerHighlight = settings.value("preferences/layerHighlight", true).toBool();
    v.highlight = QColor(settings.value("preferences/highlightColor", "#00aaff").toString());
    if (!v.highlight.isValid())
        v.highlight = QColor(0, 170, 255);
}

bool showStarters() { return current().showStarters; }
int undoLevels() { return current().undoLevels; }
double clickPixels() { return current().clickPixels; }
double connectPixels() { return current().connectPixels; }
bool penPreview() { return current().penPreview; }
bool solidPoints() { return current().solidPoints; }
bool layerHighlight() { return current().layerHighlight; }
QColor highlightColor() { return current().highlight; }

} // namespace Preferences

namespace {

QIcon colorIcon(const QColor& color)
{
    QPixmap pixmap(28, 16);
    pixmap.fill(color);
    QPainter painter(&pixmap);
    painter.setPen(QColor(90, 90, 90));
    painter.drawRect(0, 0, 27, 15);
    return QIcon(pixmap);
}

} // namespace

PreferencesDialog::PreferencesDialog(QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle("Preferences");
    QVBoxLayout* layout = new QVBoxLayout(this);

    QGroupBox* general = new QGroupBox("General", this);
    QFormLayout* generalForm = new QFormLayout(general);
    _undoLevels = new HotSpinBox(general);
    _undoLevels->setRange(0, 9999);
    _undoLevels->setSpecialValueText("No limit");
    _undoLevels->setValue(Preferences::undoLevels());
    _undoLevels->setToolTip("How many steps Edit > Undo can go back; more keeps more memory");
    generalForm->addRow("Undo levels", _undoLevels);
    _autoSave = new QComboBox(general);
    const int minutes[] = {0, 1, 2, 5, 10};
    for (int m : minutes)
        _autoSave->addItem(m == 0 ? QString("Off") : QString("Every %1 minute%2").arg(m).arg(m == 1 ? "" : "s"), m);
    _autoSave->setCurrentIndex(std::max(0, _autoSave->findData(AutoSave::interval())));
    _autoSave->setToolTip("How often a recovery copy of unsaved work is written");
    generalForm->addRow("Auto-recovery", _autoSave);
    _startScreen = new QCheckBox("Show the start screen", general);
    _startScreen->setChecked(QSettings().value("showStartDialog", true).toBool());
    generalForm->addRow("At startup", _startScreen);
    _reopenDocuments = new QCheckBox("Reopen documents from last time", general);
    _reopenDocuments->setChecked(QSettings().value("reopenDocuments", true).toBool());
    _reopenDocuments->setToolTip("Open the saved documents that were open when Phoenix last quit, each in its tab");
    generalForm->addRow(QString(), _reopenDocuments);
#ifdef PHOENIX_UPDATER
    _checkUpdates = new QCheckBox("Check for updates", general);
    _checkUpdates->setObjectName("checkForUpdates");
    _checkUpdates->setChecked(QSettings().value("checkForUpdates", true).toBool());
    _checkUpdates->setToolTip("Look for a newer version when Phoenix starts, and download it. "
                              "Help > Check for Updates works either way.");
    generalForm->addRow(QString(), _checkUpdates);
#endif
    if (!app_identity::studioEdition())
    {
        _showStarters = new QCheckBox("Show built-in templates and tutorials", general);
        _showStarters->setChecked(Preferences::showStarters());
        _showStarters->setToolTip("Includes example artwork on the start screen, in Help and in New Cloud Document. "
                                  "Your own documents and lessons stay available.");
        generalForm->addRow("Examples", _showStarters);
    }
    QWidget* highlightRow = new QWidget(general);
    QHBoxLayout* highlightLayout = new QHBoxLayout(highlightRow);
    highlightLayout->setContentsMargins(0, 0, 0, 0);
    _highlight = new QComboBox(highlightRow);
    _highlight->addItems({"Layer color", "One color"});
    _highlight->setCurrentIndex(Preferences::layerHighlight() ? 0 : 1);
    _color = Preferences::highlightColor();
    _highlightColor = new QToolButton(highlightRow);
    _highlightColor->setIcon(colorIcon(_color));
    _highlightColor->setEnabled(!Preferences::layerHighlight());
    connect(_highlight, &QComboBox::currentIndexChanged, this, [this](int index) { _highlightColor->setEnabled(index == 1); });
    connect(_highlightColor, &QToolButton::clicked, this, [this]() {
        SwatchPopup::getColor(_highlightColor, nullptr, _color, "Highlight Color", false, [this](const QColor& chosen) {
            _color = chosen;
            _highlightColor->setIcon(colorIcon(_color));
        });
    });
    highlightLayout->addWidget(_highlight, 1);
    highlightLayout->addWidget(_highlightColor);
    generalForm->addRow("Highlight", highlightRow);
    // First-use hints: on or off, or every one shown again.
    QWidget* hintsRow = new QWidget(general);
    QHBoxLayout* hintsLayout = new QHBoxLayout(hintsRow);
    hintsLayout->setContentsMargins(0, 0, 0, 0);
    _hints = new QCheckBox("Show first-use hints", hintsRow);
    _hints->setChecked(QSettings().value("hints/enabled", false).toBool());
    _hints->setToolTip("A short tip on what to try next, the first time you draw, add a keyframe, make a symbol "
                       "or make a tween");
    QPushButton* resetHints = new QPushButton("Reset Hints", hintsRow);
    resetHints->setToolTip("Show every hint again");
    connect(resetHints, &QPushButton::clicked, this, [this]() {
        QSettings().remove("hints/shown");
        _hints->setChecked(true);
    });
    hintsLayout->addWidget(_hints, 1);
    hintsLayout->addWidget(resetHints);
    generalForm->addRow("Hints", hintsRow);
    layout->addWidget(general);

    QGroupBox* drawing = new QGroupBox("Drawing", this);
    QFormLayout* drawingForm = new QFormLayout(drawing);
    _clickAccuracy = new QComboBox(drawing);
    _clickAccuracy->addItem("Strict", 2.0);
    _clickAccuracy->addItem("Normal", 4.0);
    _clickAccuracy->addItem("Tolerant", 8.0);
    _clickAccuracy->setCurrentIndex(std::max(0, _clickAccuracy->findData(Preferences::clickPixels())));
    _clickAccuracy->setToolTip("How near a click must be to a line or a point to pick it");
    drawingForm->addRow("Click accuracy", _clickAccuracy);
    _connectLines = new QComboBox(drawing);
    _connectLines->addItem("Must be close", 8.0);
    _connectLines->addItem("Normal", 15.0);
    _connectLines->addItem("Can be distant", 30.0);
    _connectLines->setCurrentIndex(std::max(0, _connectLines->findData(Preferences::connectPixels())));
    _connectLines->setToolTip("How near a Straighten pencil line's ends must be to be joined");
    drawingForm->addRow("Connect lines", _connectLines);
    _penPreview = new QCheckBox("Show pen preview", drawing);
    _penPreview->setChecked(Preferences::penPreview());
    _penPreview->setToolTip("The pen draws the next segment to the cursor before you click");
    _solidPoints = new QCheckBox("Show solid points", drawing);
    _solidPoints->setChecked(Preferences::solidPoints());
    drawingForm->addRow("Pen", _penPreview);
    drawingForm->addRow(QString(), _solidPoints);
    _popupRightClick = new QCheckBox("Right-click with a drawing tool opens it", drawing);
    _popupRightClick->setChecked(QSettings().value("popupPalette/rightClick", false).toBool());
    _popupRightClick->setToolTip("The pop-up palette opens on ` (the key left of 1); with this, a right-click on the "
                                 "stage opens it too while a drawing tool is in use, instead of the stage menu");
    drawingForm->addRow("Pop-up palette", _popupRightClick);
    layout->addWidget(drawing);

    // AI assistants (MCP clients) attaching to this Phoenix.
    QGroupBox* assistants = new QGroupBox("AI Assistants", this);
    QFormLayout* assistantsForm = new QFormLayout(assistants);
    _mcp = new QCheckBox("Let AI assistants connect (MCP)", assistants);
    _mcp->setChecked(McpServer::enabled());
    _mcp->setToolTip("An AI assistant on this computer, such as Claude Desktop or Claude Code, can read and change "
                     "the open document. Phoenix asks before each one works, and only connections from this "
                     "computer are taken.");
    _mcpPort = new HotSpinBox(assistants);
    _mcpPort->setRange(1024, 65535);
    _mcpPort->setValue(McpServer::port());
    _mcpPort->setEnabled(_mcp->isChecked());
    connect(_mcp, &QCheckBox::toggled, _mcpPort, &HotSpinBox::setEnabled);
    assistantsForm->addRow("Connections", _mcp);
    assistantsForm->addRow("Port", _mcpPort);
    layout->addWidget(assistants);

    // Where Test Movie looks for ActionScript 3 classes besides the movie's
    // own folder and class path.
    QGroupBox* actionScript = new QGroupBox("ActionScript", this);
    QFormLayout* actionScriptForm = new QFormLayout(actionScript);
    _classPaths = new QLineEdit(actionScriptClassPaths().join(';'), actionScript);
    _classPaths->setPlaceholderText("Folders, separated by ;");
    _classPaths->setToolTip("Folders of ActionScript 3 class files (by package: com/studio/Hat.as) that every "
                            "movie played in Test Movie can use, looked in after the movie's own");
    actionScriptForm->addRow("Class paths", _classPaths);
    layout->addWidget(actionScript);

    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

void PreferencesDialog::save()
{
    QSettings settings;
    settings.setValue("preferences/undoLevels", _undoLevels->value());
    AutoSave::setInterval(_autoSave->currentData().toInt());
    settings.setValue("showStartDialog", _startScreen->isChecked());
    settings.setValue("reopenDocuments", _reopenDocuments->isChecked());
    if (_checkUpdates)
        settings.setValue("checkForUpdates", _checkUpdates->isChecked());
    if (_showStarters)
        settings.setValue("preferences/showStarters", _showStarters->isChecked());
    settings.setValue("preferences/layerHighlight", _highlight->currentIndex() == 0);
    settings.setValue("preferences/highlightColor", _color.name());
    settings.setValue("preferences/clickPixels", _clickAccuracy->currentData().toDouble());
    settings.setValue("preferences/connectPixels", _connectLines->currentData().toDouble());
    settings.setValue("preferences/penPreview", _penPreview->isChecked());
    settings.setValue("preferences/solidPoints", _solidPoints->isChecked());
    settings.setValue("hints/enabled", _hints->isChecked());
    settings.setValue("popupPalette/rightClick", _popupRightClick->isChecked());
    McpServer::setEnabled(_mcp->isChecked(), _mcpPort->value());
    QStringList paths;
    for (const QString& path : _classPaths->text().split(';', Qt::SkipEmptyParts))
        if (!path.trimmed().isEmpty())
            paths << path.trimmed();
    setActionScriptClassPaths(paths);
    Preferences::reload();
}
