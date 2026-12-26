#pragma once

#include "paint3d_canvas.h"
#include "../edit/data_tables.h"
#include "../edit/audio_analysis.h"
#include "../edit/templates.h"
#include "phoenix_view.h"
#include "document_view.h"
#include "timeline_view.h"
#include "player.h"
#include "../data/fla_document.h"
#include "../data/bitmap.h"
#include "../edit/find_replace.h"
#include "../data/static_text.h"
#include "free_transform_tool.h"
#include "brush_tools.h"
#include "lasso_tool.h"
#include "magic_wand_tool.h"
#include "gradient_transform_tool.h"
#include "anchor_point_tool.h"
#include "camera_tool.h"
#include "bone_tool.h"
#include "shortcuts_dialog.h"
#include "asset_warp_tool.h"
#include "three_d_tool.h"
#include "width_tool.h"
#include "navigation_tools.h"
#include "paint_tools.h"
#include "reference_board_view.h"
#include "pen_tool.h"
#include "pencil_tool.h"
#include "drawing_guides_tool.h"
#include "primitive_tool.h"
#include "subselection_tool.h"
#include "text_tool.h"
#include "selection_tool.h"
#include "properties_panel.h"
#include "brush_properties_dialog.h"
#include "tool_icons.h"
#include "../edit/edit_context.h"
#include "../edit/selection.h"
#include "../edit/drawing_style.h"
#include "../edit/my_brushes.h"
#include "../edit/swatches.h"
#include "../edit/snapping.h"

#include <map>
#include <memory>
#include <optional>
#include <vector>

#include <QJsonObject>
#include <QMainWindow>

#include "../edit/font_items.h"
#include "../edit/paint_brushes.h"
#include <QPointer>
#include <QToolButton>

#include "../edit/editable_path.h"
#include "../edit/other_apps.h"
#include "../edit/timeline_edit.h"
#include "../edit/first_use_hints.h"
#include "html5_publish.h"

#include <functional>
#include <QMenuBar>
#include <QMenu>
#include <QAction>
#include <QString>
#include <QSplitter>
#include <QSettings>
#include <QStringList>

class QActionGroup;
class QDockWidget;
class HotDoubleSpinBox;
class BoneCorrector;

class Updater;
class PopupPalette;
class HintBubble;
class StartDialog;

namespace painted3d {
struct SurfaceStroke;
class Model;
struct Vec3;
}
namespace fla::scene3d {
struct HeldScene;
class Scene;
struct Copy;
}

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    /// Opens \a initialFile when given, else the most recent file.
    /// With \a startup false, nothing opens by itself and no update check
    /// runs, as for exporting from the command line.
    explicit MainWindow(const QString& initialFile = QString(), QWidget* parent = nullptr, bool startup = true);
    ~MainWindow() override;

#ifdef PHOENIX_WEB
    /// Whether a document in any window has changes not saved: the page
    /// asks before it is closed or reloaded.
    static bool hasUnsavedWork();
#endif
    /// The Artist layout (main_window_artist.cpp): the stage, a strip of
    /// the drawing tools, and the timeline under a row of frame buttons,
    /// with animation as three ideas: draw the next frame, hold it, and
    /// move something to a later frame.
    void setArtistLayout(bool on);
    bool artistLayout() const { return _artistLayout; }
    /// Whether the Artist layout is wanted at the start: as last chosen,
    /// else on a phone-sized touch screen (the web editor).
    static bool wantsArtistLayout();

    /// Every window people work in, the one Phoenix started with first.
    static QList<MainWindow*> windows();
    /// Whether \a document is open in any window: shown, in a tab or in an
    /// external library.
    static bool documentOpenAnywhere(const fla::Document* document);

    /// Opens \a source and exports all its frames to \a output: a PNG
    /// sequence for a .png name, a video otherwise. Returns the process exit
    /// code, writing any error to stderr.
    int exportFromCommandLine(const QString& source, const QString& output, bool perLayer = false);
    /// Phoenix --convert <in> <out> --for-other-apps: \a source written to
    /// \a output with everything Phoenix's own baked, as Export FLA for
    /// Other Apps writes it.
    int exportForOtherAppsFromCommandLine(const QString& source, const QString& output);
    /// Phoenix render: frames of a document to a PNG sequence, a video or
    /// a GIF, with no window. See the command line help.
    int renderCommand(const QString& source, const QStringList& options);
    /// Phoenix benchmark-stage: opens \a source, plays \a frames frames from \a start on
    /// the stage at \a size and prints how long the stage took to draw.
    /// With \a profile, where the time went is sampled and written there.
    int stageBenchmarkCommand(const QString& source, int start, int frames, const QSize& size, const QString& profile);
#ifdef PHOENIX_GPU_BAKEOFF
    /// Phoenix gpu-bakeoff: opens \a source and compares the stage's
    /// renderers on it (see gpu/gpu_bakeoff.h).
    int gpuBakeoffCommand(const QString& source, const QStringList& options);
#endif
    /// Every command a key can call, with its default key.
    const std::vector<ShortcutEntry>& shortcutEntries() const { return _shortcuts; }

    /// For the round-trip check: opens \a path and renders \a frames (when
    /// empty, \a samples frames spread over the document, chosen and
    /// returned there) at \a size (when empty, the stage's, no wider than
    /// 960). Empty when the file does not open.
    std::vector<QImage> renderSamples(const QString& path, std::vector<int>& frames, QSize& size, int samples);
    /// For the benchmark: opens \a path as the editor does, then draws its
    /// first \a maxFrames frames at the stage's size twice, with nothing
    /// cached and then cached. Times in milliseconds; false when it does
    /// not open.
    bool benchmarkRender(const QString& path, int maxFrames, double& openMs, std::vector<double>& coldMs,
        std::vector<double>& warmMs, QSize& size);
    /// Phoenix --export-image in out [--frame N] [--size WxH]
    /// [--matte stage|transparent|#rrggbb] [--quality Q]: one frame, no
    /// window. Returns the exit code.
    int exportImageFromCommandLine(const QString& source, const QString& output, const QStringList& options);

    /// Phoenix --view <file>: the file in a player window of its own, no
    /// editor. A document (PHX, FLA, XFL, SWF) plays as Test Movie plays it;
    /// artwork and images (SVG, AI, PDF, PSD, PNG...) show on a stage made
    /// to fit them. Returns when the window closes; 1 when the file could
    /// not be shown.
    int viewFromCommandLine(const QString& path);
   
    void loadFLAFile(const QString& filePath);

    /// Opens a document the system handed over (a double-click in Finder),
    /// asking first about unsaved changes.
    void openDocumentPath(const QString& filePath);

    /// For the interactive tutorials (tutorial_runner.cpp): the parts a
    /// lesson points at and watches.
    PhoenixView* phoenixView() const { return _phoenixView; }
    TimelineView* timelineView() const { return _timelineView; }
    class Toolbox* toolbox() const { return _toolbox; }
    fla::CommandStack& commandStack() { return _editContext.commandStack(); }
    const fla::FLADocument* shownDocument() const { return _flaDocument; }
    /// Edit > Undo, whose text names the edit it undoes.
    QAction* undoAction() const { return _undoAction; }
    /// Whether \a document is open, shown or in another tab.
    bool hasDocument(const fla::FLADocument* document) const;
    /// The toolbox name of \a tool ("Oval", "Selection").
    QString toolName(const Tool* tool) const;
    /// What is selected on the stage: "none", "shape", "instance", "text",
    /// "group" or "other" for the first selected object.
    QString selectionKind() const;
    /// A lesson's document: a new one, or an untitled copy of \a path, in a
    /// tab of its own.
    void newLessonDocument(int width, int height, double frameRate);
    void openLessonDocument(const QString& path);
    /// Opens a lesson's result at \a path, untitled as \a name, always in a
    /// tab of its own beside the lesson's document.
    void openLessonFinal(const QString& path, const QString& name);
    /// Help > Tutorials, and starting a lesson by its id.
    void showTutorials();
    void startTutorial(const QString& id);
    /// The next window starts without the start screen, as for a lesson
    /// asked for on the command line.
    static void skipStartScreen();
    /// The windows made from now on run inside a page that keeps their
    /// document (Phoenix <file> --hosted, as a document server starts the
    /// web editor): no New, Open, Save As, Close, Start Screen or Tutorials,
    /// which are the page's to do.
    static void setHosted();
    /// The windows made from now on open their file only to play it
    /// (Phoenix <file> --play): nothing asks about it first, such as the
    /// Missing Fonts dialog.
    static void setPlayOnly();
    /// In a page that keeps the document, the person may edit it but not
    /// keep a copy (Phoenix <file> --hosted --no-download): no Download a
    /// Copy or Export FLA for Other Apps.
    static void setNoDownload();
    /// Runs lesson \a id on the document open (once it has opened), rather
    /// than on one of its own: the page made it from the lesson's start.
    void startTutorialOnDocument(const QString& id, int tries = 100);
    /// Opens the document at \a path as an external library, beside this
    /// one, to copy items from (File > Import > Open External Library).
    void openExternalLibraryFile(const QString& path);
    /// Opens a phoenix:// link: phoenix://open?doc=ID&server=ORIGIN, the
    /// Open in Phoenix button on Phoenix Cloud's pages.
    void openLink(const QString& link);
#ifdef PHOENIX_CLOUD
    friend class CloudDocuments;
    /// The documents open in this window's tabs, by file.
    QStringList tabPaths() const;
    /// Writes the document open here at \a path to \a to, when it has
    /// unsaved changes: a Phoenix Cloud draft. False when it has none, or
    /// is not open here.
    bool writeDraftOf(const QString& path, const QString& to);
#endif
#ifdef PHOENIX_WEB
    /// In a page that keeps the document: every two minutes, while there
    /// are unsaved changes, a copy goes to the page as a draft.
    void startDrafts();
    /// File > Save, for the page (Ctrl+S pressed outside Phoenix).
    void saveForHost() { saveFile(); }
#endif
    /// Plays the document in Test Movie filling the screen, once it has
    /// opened (Phoenix <file> --play: a page that only plays).
    void playMovie(int tries = 100);

    /// For scripts and AI assistants (script_api.cpp): everything shown
    /// brought up to date after a change made without the mouse, and
    /// whether the document is one from a newer Phoenix, kept read-only.
    void refreshAfterScript();
    bool isReadOnlyDocument() const;
    /// JSFL scripts run in this window (Commands menu, Output panel,
    /// Phoenix run-script).
    class ScriptRunner* scripts() const { return _scripts; }
    friend class ScriptApi;
    friend class ScriptRunner;
    friend class JsflHost;
    friend struct ScriptContext;
    /// Serves the AI assistant that started Phoenix (`Phoenix --mcp`) on
    /// standard input and output.
    void serveMcpOnStdio();

signals:
    /// The history changed: an edit made, undone or redone.
    void editStateChanged();
    void selectionStateChanged();

private slots:
    void newFile();
    /// The start screen: new from a preset, Open, or a recent file.
    void showStartDialog();
    void openFile();

    void saveFile();

    void saveFileAs();
    /// File > Download a Copy, in a page that keeps the document: the
    /// document as it is now, to the browser's downloads, leaving the
    /// page's copy as it was.
    void downloadCopy();

    void exportSvg();
    /// File > Export > Export Lottie: the movie as a Lottie animation.
    void exportLottie();
    void exportMovie();
    /// File > Share: the movie for the web and social sites
    /// (main_window_share.cpp).
    void shareMovie();
    /// The frames of the scene, or of the library symbol \a symbol, on one
    /// image with a description beside it.
    void exportSpriteSheet(const QString& symbol = QString());
    /// File > Publish Settings and File > Publish: the formats the document's
    /// publish settings ask for, written where they say (beside the
    /// document unless another folder is chosen). Publish says what it
    /// wrote in the Output panel and a dialog that opens the page or shows
    /// the files; the first Publish of a document never saved opens the
    /// settings first, to choose where the files go.
    void publishSettings();
    /// Publishes with the configuration \a profile, or the current one.
    void publish(const QString& profile = QString());
    /// Publishes the shown document as its publish settings say (the
    /// configuration \a profile, or the current one), with no dialogs: the
    /// files written and what went wrong. False when something could not be
    /// written.
    bool publishFiles(QStringList& written, QStringList& problems, const QString& profile = QString());
    /// The document as an SWF movie at \a size: its scenes with their
    /// structure (movie clips, buttons, instance names, masks, labels, text
    /// fields) and their ActionScript compiled, as fla::swfmovie writes
    /// them; or, where Phoenix draws something a player cannot (its own
    /// effects, behaviors, 3D...), the current scene's frames as vector
    /// shapes, images and what filters and blends make as bitmaps, without
    /// scripts. False with \a error when it could not be written; what did
    /// not go in as it is, in swfNotes().
    bool exportSwf(const QString& path, const QSize& size, QString& error);
    const QStringList& swfNotes() const { return _swfNotes; }
    /// Tells scripts listening for \a type (fl.addEventListener), and
    /// JSFL tools, that it happened.
    void scriptEvent(const char* type);
    /// File > Export > Export Image: one frame as PNG, JPEG or GIF.
    void exportImage();
    /// File > Import: image and sound files into the library and, for
    /// Import to Stage, images onto the current frame.
    void importToStage();
    void importToLibrary();
    /// File > Import > Import Video: a video for the library, playing on a
    /// layer of its own, to animate over or as part of the movie.
    void importVideo();
    /// Shows and edits the scene at index (counting from 0) on its first
    /// frame, leaving any symbol being edited.
    void goToScene(int index);

    void openRecentFile();
    
    void quit();

    void showAbout();
    
    void onVisibilityChanged();

    void onHighQualityAntiAliasingToggled(bool checked);

    void undo();

    void redo();

    void selectAll();

    void deselectAll();

    void cut();

    void copy();

    void paste();

    void pasteInPlace();

    void duplicateSelection();

    void groupSelection();

    void ungroupSelection();

    void breakApartSelection();

    void convertToSymbol();
    /// Modify > Symbol > Swap Symbol: the selected instances show another
    /// library symbol, keeping their transform, color and looping.
    void swapSymbol();
    /// The selected instances' template fields, filled in.
    void editTemplateFields();
    /// File > Export > Render from Data, and the same once the CSV file
    /// \a csv is chosen.
    void renderFromData();
    void renderFromDataFile(const QString& csv);
    /// Each row of \a rows rendered to \a folder; false with \a error when
    /// one could not be.
    /// The rows of a CSV file of template values, image paths from its
    /// folder made whole.
    static std::vector<fla::templates::Values> rowsOfData(class QFile& file);
    bool renderRows(const std::vector<fla::templates::Values>& rows, const QString& folder, const QString& extension,
        QString& error, const std::function<bool(int row, int rows)>& progress = {});

    /// Modify > Transform: the selection turned about the center of its
    /// bounds by \a change (a flip, a quarter turn, a scale and rotation).
    void transformSelection(const char* name, const QTransform& change);
    /// Modify > Transform > Scale and Rotate (Ctrl+Alt+S).
    void scaleAndRotate();
    /// Modify > Transform > Remove Transform: back to unscaled and unturned,
    /// staying where it is.
    void removeTransform();
    /// Modify > Timeline > Distribute to Layers (Ctrl+Shift+D): each
    /// selected object on a new layer of its own, under the current one.
    void distributeToLayers();
    /// Modify > Combine Objects: Union, Intersect, Punch, Crop on the
    /// selected shapes (operation as fla::combine::Operation).
    void combineObjects(int operation);
    /// Insert > New Symbol (Ctrl+F8): an empty symbol, opened for drawing.
    void newSymbol();
    /// Edit > Edit Symbols / Edit Document (Ctrl+E): the selected instance's
    /// symbol on its own, or back to the document from a symbol.
    void editSymbolsOrDocument();
    /// Modify > Arrange > Lock (Ctrl+Alt+L) and Unlock All
    /// (Ctrl+Alt+Shift+L): objects that stay put and cannot be picked.
    void lockSelection();
    void unlockAll();
    /// The stage's right-click menu.
    void showStageMenu(const QPoint& globalPos, const QPointF& documentPos);

    /// Modify > Shape: each rewrites every selected shape's paths as one
    /// undo step per shape.
    void smoothSelection();
    void straightenSelection();
    void optimizeSelection();
    void convertLinesToFillsSelection();
    void expandFillSelection();
    void softenFillEdgesSelection();

    /// The timeline being edited: the symbol entered, else the document's.
    fla::Timeline* editedTimeline() const;

    /// The frames a timeline command works on: the frames selected in the
    /// grid, else the current layer at the playhead.
    FrameSelection framesToEdit() const;

    /// Runs \a edit on each layer of the frames to edit as one undo step
    /// named \a name, and redraws what it changed.
    void editFrames(const char* name, const std::function<void(fla::Layer&, int first, int last,
        std::vector<fla::Frame*>& removed)>& edit);
    void insertFrame();
    void insertKeyframe(bool blank);
    void removeFrames();
    void clearKeyframe();
    void setClassicTween(bool on);
    void createShapeTween();
    void createMotionTween();
    /// Insert > Camera: the scene's multiplane camera layer.
    void addCamera();

    /// Insert > 3D Scene: a glTF model on a layer of its own, painted on in
    /// a window and filmed by the layer's 3D camera (main_window_scene3d.cpp).
    void add3DScene();
    void paint3DScene();
    /// Pins the current layer of 2D art to the place in a 3D scene that is
    /// clicked next.
    void pin3DLayer();
    static bool is3DModel(const QString& path);
    bool import3DScene(const QString& path, QString& error);
    /// Another model into the current layer's scene, or into a scene of its
    /// own when the current layer has none.
    void add3DModel();
    bool import3DModel(const QString& path, QString& error);
    /// One of the plain shapes (painted3d::Shape), in the current layer's
    /// scene, or \a painting in the painting window's, or in a new one.
    void add3DShape(int shape, bool painting = false);
    bool new3DScene(painted3d::Model model, const QString& base, QString& error);
    painted3d::RenderSettings paint3DSettings() const;
    void draw3DFrameByFrame(int what);
    /// Laying out the scene in the painting window: what is done there to
    /// the models picked.
    std::vector<painted3d::SurfaceStroke> bare3DSpots();
    painted3d::Vec3 middleOf3DView(const fla::Layer& layer, fla::scene3d::Scene& scene, double& view) const;
    void added3DModels(const std::vector<size_t>& items);
    std::shared_ptr<fla::scene3d::Scene> laidOut3DScene();
    void duplicate3DModels();
    void stamp3DModels(const std::vector<fla::scene3d::Copy>& copies);
    void regroup3DModels(bool join);
    void replace3DModel();
    void unshare3DPaint();
    void share3DPaint();
    void delete3DModels();
    void show3DModels(const std::vector<size_t>& items, bool on);
    void lock3DModels(const std::vector<size_t>& items, bool on);
    void rename3DModel(size_t item, const std::string& name);
    /// The current layer when it shows a 3D scene, or null.
    fla::Layer* currentScene3DLayer() const;
    /// The painting window's view from the camera, and the camera from it.
    void look3DFromCamera();
    void set3DCameraHere();
    /// Brings the painting window in line with the document, or closes it.
    void sync3DPainting();
    /// Shows the models there as they stand on the current frame.
    void pose3DPainting();
    void bend3DWay(const Paint3DCanvas::Bend& bend, bool done);
    /// Shows that a model was placed or keyframed.
    void after3DPlacing(size_t item);
    void key3DModelHere();
    void close3DPainting();

    /// The Bone tool's bone: a new armature of the two instances on a pose
    /// layer above the first one's layer, or a bone more on the armature the
    /// first one is in, as one undo step.
    void addBone(const BoneTool::Link& link);
    /// A bone in a shape: the first makes the shape an ik container symbol
    /// on a new pose layer, its points bound to their nearest bones; one
    /// from a joint of a boned shape adds to its armature and binds every
    /// point again.
    void addShapeBone(const BoneTool::Link& link);
    /// The Bind tool's change to which bones a boned shape's points follow,
    /// with every frame of its span bent again by it, as one undo step.
    /// \a smoothness, when not negative, is kept as the armature's own (see
    /// IKArmature::smoothness).
    void rebindShape(fla::Frame* frame, size_t child, const fla::ShapeBinding& binding, double smoothness = -1.0);

    /// How far a joint of the armature on \a frame may turn, in a dialog.
    void editJointLimits(fla::Frame* frame, size_t child, int joint);
    /// The menu for a bone right-clicked on the stage: locking it, what it
    /// reaches for and its options.
    void showBoneMenu(const QPoint& globalPos, const PhoenixView::IKBoneHit& bone);

    /// The Bone Corrections dialog and the drawing of shape corrections,
    /// made when first wanted.
    BoneCorrector* boneCorrector();

    /// Every stroke style in the document's shapes, main timelines and
    /// symbols alike.
    std::vector<fla::StrokeStyle*> allStrokes() const;
    /// Every shape in the document, its scenes and its symbols, in groups too.
    std::vector<fla::Shape*> allShapes() const;

    /// Window > Document Brushes: the paint brushes the document keeps and
    /// the symbols its strokes are drawn with, how many strokes use each,
    /// and drawing with, selecting, renaming, taking off or removing them.
    void manageBrushes();

    /// Window > Brush Library: brushes to draw with in any document, by
    /// category, Phoenix's own and those added from documents.
    void showBrushLibrary();

    /// The Paint Brush tool, drawing with \a definition: the document's
    /// brush, or the brush library's, copied in with the first stroke.
    void drawWithPaintBrush(const fla::PaintBrushDefinition& definition);

    /// The library's bitmap and sound items: their settings, reading a
    /// bitmap again from its file, and editing one in another program.
    fla::Bitmap* bitmapNamed(const QString& name) const;
    void bitmapProperties(const QString& name);
    void updateBitmaps(const QStringList& names);
    /// Gives \a bitmap the pixels of the image file at \a path, as one
    /// undo step; false with a message when it cannot be read.
    bool reimportBitmap(fla::Bitmap* bitmap, const QString& path, const char* name);
    void editBitmapWith(const QString& name);
    void soundProperties(const QString& name);

    /// File > Import > Open External Library: another file's library,
    /// read-only, in a panel of its own, its items copied in by dragging
    /// them to the stage or with Copy to Document.
    void openExternalLibrary();

    /// Modify > Bitmap > Trace Bitmap: the selected bitmaps turned into
    /// vector artwork, as one undo step.
    void traceBitmaps();
    /// Control > Test Movie: the scene played with its scripts.
    void testMovie();

    /// Edit Envelope for a keyframe's sound, as one undo step.
    void editEnvelope(fla::Frame* frame);
    void applyEnvelope(fla::Frame* frame, const std::vector<fla::frame_sound::EnvelopePoint>& points, size_t in, size_t out);
    /// Modify > Timeline > Split Audio: the stream sound on the current
    /// layer cut at the playhead.
    void splitAudio();
    /// Modify > Timeline > Fit Frames to Sound: the keyframe's span made
    /// long enough for its sound.
    void fitFramesToSound();
    /// Copies \a names and what they use from \a source into the open
    /// document, asking what to do with items it already has (Resolve
    /// Library Conflicts). The names they have here, empty when nothing
    /// was copied.
    /// \a renamed, when given, gets the name here of each item and of what
    /// it uses; \a canceled whether the person canceled.
    std::vector<std::string> copyLibraryItems(const fla::Document& source, const QStringList& names,
        std::map<std::string, std::string>* renamed = nullptr, bool* canceled = nullptr);
    /// Whether \a document is still open, in a tab or an external library.
    bool documentAlive(const fla::Document* document) const;
    /// Layer parenting: \a layer follows \a parent (null for none) from
    /// now on, its objects staying where they are on every keyframe.
    void parentFrom(fla::Timeline* timeline, fla::Layer* layer, fla::Layer* parent, int start);
    void setParentLayer(fla::Timeline* timeline, fla::Layer* layer, fla::Layer* parent);
    /// Insert > Peg: a peg layer above the current one, which it follows.
    void addPeg();
    /// Insert > Color Art Layer: the current layer's
    /// fills to a color art layer under it, its strokes kept.
    void separateLineAndColor();
    /// Insert > Effect Layer: a tone, highlight or glow over the current
    /// layer; and an effect layer's settings.
    void addEffectLayer(int kind);
    void editEffect(fla::Layer* layer);
    /// Modify > Lip Sync: mouth shapes from a voice track onto the selected
    /// mouth graphic's layer.
    void lipSync();
    /// Modify > Document: stage size, Match Contents, scaling the content
    /// with the stage, and ruler units.
    void documentSettings();
    /// View > Safe Zone Settings: the dialog, previewed live, one undo step.
    void safeZoneSettings();
    /// Modify > Bitmap > Swap Bitmap: the selected bitmaps show another
    /// library bitmap, keeping their place and size.
    void swapBitmap();
    /// A text setting from Properties, for the text being typed, the text
    /// fields selected, or else new text.
    void applyTextStyle(const QString& key, const QString& value);
    /// The fonts the document's text names that are not installed.
    QStringList missingFonts() const;
    /// Font Mapping: an installed font for each missing one; with
    /// \a onlyMissing, the fonts this document is missing, as a warning on
    /// opening it.
    void fontMappingDialog(bool onlyMissing);
    /// Library font symbols: a new one (an empty name) or one's settings,
    /// in a dialog; then the text layout learns the document's symbols.
    void fontItemDialog(const QString& name);
    void syncFontSymbols();
    /// Modify > Shape > Advanced Smooth and Advanced Straighten: Smooth with
    /// angle limits and a strength, Straighten with a strength and shape
    /// recognition.
    void advancedSmooth();
    void advancedStraighten();
    /// Edit > Check Spelling: every text field of every scene and symbol,
    /// a misspelled word at a time.
    void checkSpelling();
    /// Every text field of the document, scenes first, then the symbols.
    std::vector<fla::StaticText*> allTexts() const;
    /// Text set in one face is set in another, as when a font symbol is
    /// renamed.
    void renameFontFaces(const std::string& from, const std::string& to);
    /// Replaces the document's font symbols, undoably.
    void setFontItems(const std::vector<fla::fonts::FontItem>& items, const char* what);
    /// Shows the Missing Fonts dialog when the document just opened names
    /// fonts that are neither installed nor mapped.
    void warnAboutFonts();
    /// Modify > Deformer: 0 removes, 1 adds a curve, 2 an envelope, 3 resets the pose.
    void deformSelection(int what);
    /// File > Import > Import Animatic: an EDL or Final Cut XML's cut as
    /// labeled shots, boards and placed audio.
    void importAnimatic();
    /// Adds a shape hint to the shape tween at the playhead, or removes all.
    void editShapeHints(bool add);
    void clearFrames();
    void distributeToKeyframes();
    /// Selects what is on \a layer at \a frame, as clicking the frame does.
    void pickFrameContents(const fla::Layer* layer, int frame);
    /// The object motion tween in hand: the selected object's, or the
    /// current layer's at the playhead; null when there is none.
    fla::Frame* currentMotionSpan();
    void copyMotion();
    /// Paste Motion onto the selected frames (or the current layer at the
    /// playhead); false when nothing took it.
    bool pasteMotion(const std::string& motion);
    void showMotionPresets();
    void moveKeyframe(const fla::Layer* layer, int from, int to);
    /// A span Ctrl-dragged to \a duration frames: frames go in or come out
    /// at its end, and what follows moves along.
    void resizeSpan(const fla::Layer* layer, int keyframe, int duration);
    void moveFrames(const std::vector<const fla::Layer*>& sources, const std::vector<const fla::Layer*>& targets, int first, int last, int to, bool copy);
    void copyFrames();
    void cutFrames();
    void pasteFrames();
    /// Paste and Overwrite Frames: the copies replace the frames from the
    /// selection on, nothing moving (Paste Frames moves them along).
    void pasteFramesOverwrite();
    void pasteFramesAs(bool overwrite);
    /// Modify > Timeline > Convert to Frame-by-Frame Animation and Reverse
    /// Frames.
    void convertToFrameByFrame();
    /// Modify > Timeline > Insert Inbetween (a drawing \a t of the way
    /// between the keys around the selection) and Fill Inbetweens (every
    /// frame between, spaced as fla::inbetween::Spacing \a spacing), with
    /// their menus (main_window_inbetween.cpp).
    void insertInbetween(double t);
    void fillInbetweens(int spacing);
    void addInbetweenMenus(QMenu* timelineMenu, QMenu* framesMenu);
    /// Bake to Keyframes: the selected frames' behaviors left as keyframes
    /// (Modify > Timeline), or the whole runs of the selected instances
    /// (the Behaviors panel).
    void bakeBehaviors();
    void bakeSelectedBehaviors();
    /// Bake to a Motion Path, for the selected instances with behaviors.
    void bakeSelectedToMotionPath();
    /// File > Export > Export FLA for Other Apps: a copy with every
    /// behavior baked, the document itself left as it is.
    void exportBakedDocument();
    /// The document written to \a path with behaviors, operators, mattes,
    /// adjustment layers and templates baked; the document itself is left
    /// as it was. \a bakedLayers says how many layers had behaviors.
    /// The node graphs of the document drawn into \a copy (a copy of it
    /// being written for other apps) as a layer of pictures each, the layers
    /// they composited kept as guides.
    void bakeNodeGraphs(fla::Document& copy, std::vector<std::string>& notes);
    bool writeForOtherApps(const QString& path, QString& error, int* bakedLayers, QStringList* report = nullptr);
    /// Behaviors, shape operators and text animators on every timeline
    /// baked into keyframes for a copy being written or published; undo()
    /// of what is returned puts them back (null when there were none).
    /// \a errors gets what a behavior's script said went wrong; without
    /// \a shapes, shapes with operators are left as they are.
    std::unique_ptr<fla::EditFramesCommand> bakeBehaviorsForCopy(std::shared_ptr<std::vector<std::string>> errors,
        int* bakedLayers, bool shapes);
    /// How big words and symbols are drawn, for placing pinned parts in a
    /// copy with template values written in.
    fla::otherapps::Measure measureForCopies();
    /// The document published as HTML5 (Html5Publish::run), behaviors and
    /// template values baked in for it and the document left as it was.
    bool publishHtml5(const Html5Publish::Settings& settings, QStringList& written, QStringList& notes, QString& error);
    /// The shapes with operators on frames \a first to \a last of
    /// \a layer, baked: a keyframe a frame, each shape left as drawing
    /// objects as its operators make it there. Returns how many were baked.
    int bakeShapeOperators(fla::Layer& layer, int first, int last, bool shapes = true);
    /// The frames of \a layer whose keyframes hold shapes with operators,
    /// as runs (first and last frame).
    static std::vector<std::pair<int, int>> shapeOperatorRuns(const fla::Layer& layer);
    /// The frames of \a layer with instances pinned to words that change on
    /// the timeline, as runs, and those instances left where their pins put
    /// them on each frame.
    static std::vector<std::pair<int, int>> pinnedRuns(const fla::Layer& layer);
    void bakePinned(fla::Layer& layer, int first, int last);
    /// \a text as its letter animators leave it on frame \a at: a text field
    /// for each letter shown, placed, turned, scaled and faded. The caller
    /// owns them.
    std::vector<fla::StaticText*> bakedText(const fla::StaticText& field, int at);
    void reverseFrames();
    void inspectAnimation(int mode);
    void editStackKeys();
    /// Modify > Motion Graphics: labels where the scene's sound has
    /// something to animate to, its level as keys, and keyframes moved
    /// onto labels.
    void soundMarkers();
    void soundToKeys();
    /// Modify > Motion Graphics > Data Tables: the document's tables.
    void editDataTables();
    /// Reads again the tables that follow a file which has changed.
    void refreshDataTables();
    /// Modify > Align > Arrange in Grid, and View > Guides > Layout Guides.
    void arrangeInGrid();
    void layoutGuides();
    void snapKeyframesToMarkers();
    void checkMotion();
    void compareNodeImages();
    void previewExport(int format);
    void instanceOverrides();
    void rigSetup(bool switchParent);
    void editMotionPath(int command);
    void trackReference();
    void smartRig();
    void animationLayers();
    void toggleJointPatch();
    void capturePath(bool paste);
    void jointPatch();
    void stackPreset(bool save, bool graph);
    void showFramesMenu(const QPoint& globalPos);
    void addLayer(bool folder);
    void deleteCurrentLayer();

    /// Document tabs: every open document has a tab over the stage. The one
    /// shown is the window's document; the others wait with their undo
    /// history, file and frame, and come back as they were.
    void openInTab(const QString& path);
    /// Puts the document shown aside so a new one can open in a tab of its
    /// own; a blank, unsaved, unchanged one is just replaced.
    void makeRoomForDocument();
    void activateTab(int index);
    /// Closes the tab, asking about unsaved changes first; false when the
    /// person cancels, or, where nothing can wait for the answer (the web
    /// build), while it is still being asked.
    bool closeTab(int index, bool ask = true);
    void refreshTabs();
    /// File > Revert: the saved file again, its changes dropped.
    void revertDocument();
    /// Templates: documents kept in Phoenix's templates folder, each the
    /// start of new documents. Save as Template keeps the one shown; New
    /// from Template opens a copy of one, untitled, in a tab.
    static QString templatesFolder();
    void saveAsTemplate();
    void newFromTemplate();
    /// Cut (0), Copy (1), Paste (2) or Duplicate (3) the layers picked.
    void layerClipboard(int action);
    /// Deletes the layers at \a indices with what they hold, as one step;
    /// false (and nothing done) when no layer would be left to draw on.
    bool removeLayers(fla::Timeline* timeline, const std::vector<int>& indices, const char* name);
    void editLayers(fla::Timeline* timeline, const fla::LayerSnapshot& after, const QString& name);
    void renameLayer(const fla::Timeline* timeline, int layerIndex, const QString& name);

    /// Replaces each selected shape's contents with \a change applied to a
    /// copy, one undo step named \a name. A change that returns false
    /// leaves that shape alone.
    void reshapeSelectedShapes(const char* name, const std::function<bool(fla::Shape&, fla::Shape&)>& change);

    /// Applies \a tidy to every path of every selected shape.
    void tidySelectedShapes(const char* name, const std::function<void(fla::EditablePath&)>& tidy);

    /// Makes every selected text field static, dynamic or input.
    void setSelectedTextType(fla::StaticText::TextType type);

    /// Arrange: moves the selection in the z-order by \a step, or to the
    /// front or back when \a toEnd is set.
    void arrangeSelection(int step, bool toEnd);

private:
    /// A window people use, rather than one a command line runs headless.
    bool _interactive = true;
    QAction* _fontMappingAction = nullptr;
    QAction* _safeZonesAction = nullptr;
    void setupUI();

    void setupMenus();

    void setupToolBar();

    void setupPropertiesPanel();

    /// Refreshes the actions that only make sense with something selected.
    void updateSelectionState();

    /// Refreshes everything that depends on the undo history: the Edit menu
    /// entries and the modified marker in the title bar.
    void updateEditState();

    /// Rebuilds the title from the open file plus the modified marker.
    void updateWindowTitle();

    /// Offers to abandon unsaved changes, calling \a proceed once they are
    /// saved or discarded (at once when there are none), and not at all if
    /// the user cancels.
    void confirmDiscardChanges(std::function<void()> proceed);

    /// Offers back work a crash left in the recovery folder; \a done is
    /// told whether it opened some.
    void offerRecovery(std::function<void(bool recovered)> done);

    /// closeTab(), calling \a closed once the tab is gone, and not at all
    /// when the person keeps it open.
    void closeTab(int index, bool ask, std::function<void()> closed);

    /// Save and Save As, calling \a saved once the document is written;
    /// not at all when the save is canceled or fails.
    void saveFileThen(std::function<void()> saved);
    void saveFileAsThen(std::function<void()> saved);

    /// Lets go of the open document and deletes it, leaving nothing open.
    ///
    /// The selection and the undo history both hold pointers into the document,
    /// so both are detached first.
    void releaseDocument();

    /// Takes over  document and shows it, replacing whatever was open.
    ///
    /// Takes ownership. A null document leaves the window with nothing open,
    /// which is what a failed load wants.
    void adoptDocument(fla::FLADocument* document, const QString& filePath,
        const QString& displayName);

    /// Writes the document to \a filePath, as a .fla when the name ends in
    /// .fla and as an uncompressed XFL folder otherwise. Reports failures and
    /// updates the saved state; \a saved is called once it is written, and
    /// not when a question about the format is declined or the write fails.
    void saveToPath(const QString& filePath, std::function<void()> saved = {});
    /// Writes \a document to \a filePath in the format its name says (.phx,
    /// .fla, else an XFL folder), asking nothing; false with \a error when
    /// it could not.
    bool writeDocumentFile(const fla::Document& document, const QString& filePath, QString& error);

    /// Warns when saving would drop content the writer cannot represent yet.
    /// Calls \a proceed unless the user would rather not go ahead.
    void confirmLossySave(std::function<void()> proceed);

    void updateRecentFilesMenu();

    void addToRecentFiles(const QString& filePath);
    /// The recent files are every window's: written to the settings and
    /// shown in each window's menu.
    void forgetRecentFile(const QString& filePath);
    void storeRecentFiles();

    void loadSettings();

    void saveSettings();

    void closeEvent(QCloseEvent* event) override;

    /// A .fla or .xfl dropped on the window is opened.
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

    static const int MAX_RECENT_FILES = 10;

    fla::FLADocument* _flaDocument;
    fla::EditContext _editContext;
    fla::Selection _selection;
    fla::Snapper _snapper;
    std::unique_ptr<SelectionTool> _selectionTool;
    BoneCorrector* _boneCorrector = nullptr;
    std::unique_ptr<FreeTransformTool> _freeTransformTool;
    std::unique_ptr<PrimitiveTool> _rectangleTool;
    std::unique_ptr<PrimitiveTool> _ovalTool;
    std::unique_ptr<PrimitiveTool> _lineTool;
    std::unique_ptr<PrimitiveTool> _polyStarTool;
    std::unique_ptr<PrimitiveTool> _rectanglePrimitiveTool;
    std::unique_ptr<PrimitiveTool> _ovalPrimitiveTool;
    std::unique_ptr<HandTool> _handTool;
    std::unique_ptr<ZoomTool> _zoomTool;
    std::unique_ptr<LassoTool> _lassoTool;
    std::unique_ptr<LassoTool> _polygonTool;
    std::unique_ptr<GradientTransformTool> _gradientTransformTool;
    std::unique_ptr<AnchorPointTool> _insertPointTool;
    std::unique_ptr<AnchorPointTool> _addAnchorTool;
    std::unique_ptr<AnchorPointTool> _deleteAnchorTool;
    std::unique_ptr<AnchorPointTool> _convertAnchorTool;
    std::unique_ptr<MagicWandTool> _magicWandTool;
    std::unique_ptr<RotationTool> _rotationTool;
    std::unique_ptr<TimeScrubTool> _timeScrubTool;
    std::unique_ptr<CameraTool> _cameraTool;
    std::unique_ptr<BoneTool> _boneTool;
    std::unique_ptr<BindTool> _bindTool;
    std::unique_ptr<AssetWarpTool> _assetWarpTool;
    std::unique_ptr<ThreeDTool> _rotate3DTool;
    std::unique_ptr<ThreeDTool> _translate3DTool;
    std::unique_ptr<WidthTool> _widthTool;
    std::unique_ptr<PencilTool> _paintBrushTool;
    std::unique_ptr<DrawingGuidesTool> _drawingGuidesTool;
    /// The Brush (Shift+B), the Nib Brush and the Ink Brush,
    /// sharing the toolbox slot.
    std::unique_ptr<BrushTool> _brushTool;
    std::unique_ptr<BrushTool> _classicBrushTool;
    std::unique_ptr<BrushTool> _inkBrushTool;
    /// Brush Properties, open beside the stage while it is shown.
    QPointer<BrushPropertiesDialog> _brushProperties;
    QPointer<class Paint3DWindow> _paint3D;
    fla::Layer* _paint3DLayer = nullptr;
    bool _shows3DCameraWay = false;
    /// The last models duplicated there, each with its copy.
    std::vector<std::pair<size_t, size_t>> _copied3D;
    /// Window > Render Queue, made when first asked for and kept.
    QPointer<class RenderQueue> _renderQueue;
    QPointer<class CommandPalette> _commandPalette;
    QPointer<class BrushLibraryDialog> _brushLibrary;
    /// The brush definitions the stage last laid strokes out with, so an
    /// edit or an undo that changes them draws the strokes again.
    const void* _paintBrushesShown = nullptr;
    void openBrushProperties();
    void makeMyBrushesPanel();
    void showMyBrushes();
    /// The brush in hand, to keep in My Brushes; none when the tool is not
    /// a brush. \a problem says why one cannot be kept.
    std::optional<fla::mybrushes::Brush> brushInHand(QString* problem);
    void paintWithMyBrush(const fla::mybrushes::Brush& brush);
    BrushPropertiesDialog::Library brushBitmaps();
    std::unique_ptr<EraserTool> _eraserTool;
    std::unique_ptr<PaintBucketTool> _paintBucketTool;
    std::unique_ptr<InkBottleTool> _inkBottleTool;
    std::unique_ptr<EyedropperTool> _eyedropperTool;
    QAction* _paintBucketAction = nullptr;
    QAction* _inkBottleAction = nullptr;

    /// The edit-in-place breadcrumb above the stage: the scene, then each
    /// symbol entered. Clicking a level steps back out to it.
    QWidget* _breadcrumb = nullptr;
    /// The row the breadcrumb is in, with the stage controls at its right.
    QWidget* _breadcrumbRow = nullptr;

    /// The outliner (the document tree at the left) folds away: by its
    /// arrow at the left of the breadcrumb row, View > Outliner, or by
    /// dragging the splitter to the edge. Its width is kept to unfold to.
    /// The docks that were fixed parts of the window: the outliner, the
    /// timeline and the tools.
    QDockWidget* _outlinerDock = nullptr;
    QDockWidget* _timelineDock = nullptr;
    QDockWidget* _toolsDock = nullptr;
    class Toolbox* _toolbox = nullptr;
    /// Saving as FLA or XFL: lists the Phoenix-only features the document
    /// uses, kept in the file but left out by other FLA editors, and asks;
    /// \a proceed is called when the save is to go ahead.
    void confirmPhoenixFeatures(std::function<void()> proceed);
    /// Documents whose Phoenix features were acknowledged for the session.
    QSet<const fla::FLADocument*> _featuresAcknowledged;
    /// The lesson running, if one is (Help > Tutorials).
    QAction* _tutorialsAction = nullptr;
    class TutorialRunner* _tutorial = nullptr;
    /// AI assistants' way in (MCP), in the window a person works in.
    class McpServer* _mcpServer = nullptr;
    // Commands > Open Claude Code: made the first time it is asked for.
    QDockWidget* _claudeDock = nullptr;
    class ClaudeCodePanel* _claudePanel = nullptr;
    /// Edit Toolbar: the tools' slots rearranged.
    void editToolbar();
    /// The panels that open from the Window menu, made at the start.
    void createPanels();
    void setupWindowMenu();
    void fillThemeMenu(QMenu* menu);
    /// F4: hides every panel, or brings back the ones it hid.
    void togglePanels();
    QList<QDockWidget*> _hiddenByF4;

    /// The view's own settings and helpers (main_window_view.cpp): Mirror
    /// View, Grayscale, the reference board, Canvas Only and touch gestures,
    /// put in the View menu after \a after and on the edit bar's \a controls.
    void createViewExtras(QMenu* viewMenu, QAction* after, class StageControls* controls, int layoutVersion);
    /// View > Reference Images > Add Reference Image.
    void addReferenceImages();
    /// Arrange Reference Images' menu for the picture under \a globalPos,
    /// when that tool is in use; false when it is not.
    bool showReferenceMenu(const QPoint& globalPos);
    /// Image files dropped on the stage with Alt held become reference
    /// images where they were dropped; false for any other drop.
    bool dropReferenceImages(const QStringList& paths, const QPoint& windowPos, Qt::KeyboardModifiers modifiers);
    std::unique_ptr<ReferenceBoardView> _referenceBoard;
    std::unique_ptr<ReferenceTool> _referenceTool;
    Tool* _toolBeforeReferences = nullptr;
    class CanvasOnly* _canvasOnly = nullptr;
    /// The last edit when fingers came down on the stage, so a pinch or a
    /// two-finger tap can take back what the first finger began.
    const fla::Command* _touchTop = nullptr;

    void rebuildBreadcrumb();

    /// Redraws the fill and stroke swatches after the style changed from
    /// somewhere other than the swatch buttons, such as the eyedropper.
    void refreshStyleSwatches();

    /// The toolbox's own stroke and fill swatches, under the tools.
    class ColorWell* _colorWell = nullptr;

    /// Each tool's toolbox action, so a tool can be chosen as a click on
    /// it would: checked, and shown in its slot.
    std::map<Tool*, QAction*> _toolActions;
    /// Every tool's action, as the toolbox made it, with how to reach its
    /// tool: the toolbox is made before the tools, so _toolActions is filled
    /// from these once they exist.
    std::vector<std::pair<std::function<Tool*()>, QAction*>> _toolActionList;
    /// JSFL tools from the Tools folder, and the files they came from.
    std::vector<std::unique_ptr<class ScriptTool>> _scriptTools;
    QSet<QString> _scriptToolFiles;
    /// The toolbox's tools, one checked at a time.
    QActionGroup* _toolGroup = nullptr;
    /// Every command with a key, with Phoenix's own keys, for Edit >
    /// Keyboard Shortcuts.
    std::vector<ShortcutEntry> _shortcuts;
    /// Bitmaps open in another program: the file each was written to, by
    /// bitmap name, watched for saves.
    class QFileSystemWatcher* _editedBitmaps = nullptr;
    /// The files the data tables of the document shown follow, and the wait
    /// for one that changes to be written out.
    class QFileSystemWatcher* _dataFiles = nullptr;
    class QTimer* _dataChanged = nullptr;
    /// Watches the files the document's tables follow now; \a opened reads
    /// them too, for what changed while the document was closed.
    void followDataFiles(bool opened);
    void setDataTables(const std::vector<fla::tables::Table>& tables, const char* name, int mergeId);
    class QAction* _showGuidesAction = nullptr;
    /// Bitmaps out in another program: the file, and the document the
    /// bitmap is in, which alone takes the change back.
    struct EditedBitmap
    {
        QString file;
        const fla::Document* document = nullptr;
    };
    std::map<QString, EditedBitmap> _editedBitmapFiles;
    /// Libraries of other files opened beside the document.
    struct ExternalLibrary
    {
        std::unique_ptr<fla::FLADocument> document;
        QDockWidget* dock = nullptr;
        class LibraryPanel* panel = nullptr;
    };
    std::vector<std::unique_ptr<ExternalLibrary>> _externalLibraries;
    /// Library items copied, to paste into another document's library, in
    /// this window or another.
    static const fla::Document* _libraryClipboardSource;
    static QStringList _libraryClipboard;
    /// An item being dragged from a library, an external one or another
    /// window's, onto the stage or into the library: from another document,
    /// it is copied in with what it uses.
    static const fla::Document* _externalDragSource;
    static QString _externalDragName;
    /// Copies \a names (library items) from \a source in, as Paste does
    /// for what it pastes: asking about clashes, and giving the name each
    /// has here in \a renamed. False when the person cancels.
    bool bringLibraryItems(const fla::Document& source, const std::vector<std::string>& names,
        std::map<std::string, std::string>& renamed);
    /// Paste and Paste in Place from the copies Phoenix holds.
    void pasteElements(const char* name, bool centerInView, bool acrossFrames = false);
    void chooseTool(Tool* tool);
    /// The JSFL tools in the Tools folder not loaded yet, made and added to
    /// the toolbox; their actions, in folder order.
    std::vector<QAction*> loadScriptTools();
    /// Reads the Tools folder again (fl.reloadTools): the tools put there
    /// since join the toolbox's JSFL tools.
    void reloadScriptTools();
    /// The tool to go back to when the pen is turned back from its eraser
    /// end.
    Tool* _toolBeforeEraserPen = nullptr;
    /// Opens the color dialog for the stroke or the fill and applies the
    /// choice everywhere the color shows; the pop-up comes up at \a anchor,
    /// else at the toolbox's swatch.
    void chooseStyleColor(bool stroke, QWidget* anchor = nullptr);
    std::unique_ptr<PenTool> _penTool;
    std::unique_ptr<PencilTool> _pencilTool;
    std::unique_ptr<TextTool> _textTool;
    std::unique_ptr<SubselectionTool> _subselectionTool;
    fla::DrawingStyle _drawingStyle;
    PropertiesPanel* _propertiesPanel = nullptr;
    class LibraryPanel* _libraryPanel = nullptr;
    class FramePickerPanel* _framePicker = nullptr;

    /// The onion skin's settings, kept between sessions.
    struct OnionSettings
    {
        int before = 2;
        int after = 2;
        bool outline = false;
        bool keyframesOnly = false;
        int mark = -1;
        double opacity = 0.45;
        QColor beforeColor = QColor(0, 102, 255);
        QColor afterColor = QColor(0, 170, 60);
        /// Anchor Onion: the range stays on these frames as the playhead
        /// moves, rather than going with it.
        bool anchored = false;
        int anchorFirst = 0;
        int anchorLast = 0;
    };
    OnionSettings _onion;
    /// Hands the settings to the stage and the timeline, and keeps them.
    void applyOnion();
    /// The onion skin's settings menu, at \a globalPos.
    void showOnionMenu(const QPoint& globalPos);
    void fillOnionMenu(class QMenu* menu);
    class AlignPanel* _alignPanel = nullptr;
    class TransformPanel* _transformPanel = nullptr;
    class InfoPanel* _infoPanel = nullptr;
    QDockWidget* _alignDock = nullptr;
    QDockWidget* _transformDock = nullptr;
    QDockWidget* _infoDock = nullptr;
    class MotionEditorPanel* _motionEditor = nullptr;
    QDockWidget* _motionEditorDock = nullptr;
    class XSheetPanel* _xsheet = nullptr;
    QDockWidget* _xsheetDock = nullptr;
    class LayerDepthPanel* _layerDepth = nullptr;
    QDockWidget* _layerDepthDock = nullptr;
    /// The History panel: every step of the undo history, clicked to go
    /// back or forward to it.
    class QListWidget* _history = nullptr;
    QDockWidget* _historyDock = nullptr;
    // Window > Actions, and Commands > Script Editor.
    QDockWidget* _actionsDock = nullptr;
    class ActionsPanel* _actionsPanel = nullptr;
    class ScriptWindow* _scriptWindow = nullptr;
    /// The Actions panel follows the selection, the playhead and edits,
    /// while it is open.
    void refreshActions();
    void openScriptEditor(const QString& path = QString());
    /// The Actions panel shows \a source's script (a keyframe or an
    /// instance), at \a line.
    void showScript(const fla::DOMElement* source, int line);
    /// The Asset Warp tool's first pin on art: the art made a puppet in its
    /// place, one undo step; its instance, or null.
    fla::SymbolInstance* makePuppet(fla::Element* art, fla::Frame* frame);
    /// The armature pose span at the playhead on the current layer: its
    /// IKTree's place among its kept children, and how far into the span
    /// the playhead is; null on a layer that is not an armature's.
    fla::Frame* currentPoseSpan(size_t& child, int& into);
    enum class PoseCommand
    {
        Insert,
        Copy,
        Paste,
        Clear,
    };
    /// The timeline's Pose commands, on the armature at the playhead.
    void poseCommand(PoseCommand command);
    /// The joints' angles Copy Pose took.
    std::vector<double> _copiedPose;
    /// Pose > Gravity and Wind: the forces on the sprung bones of the
    /// armature at the playhead, in a dialog.
    void editBoneForces();
    /// Pose > Smooth Joints: the boned shape at the playhead's points shared
    /// out between the bones either side of each joint (or of the Bind
    /// tool's chosen bone's), in a dialog.
    void smoothShapeJoints();
    /// Window > Collapse ... Panels to Icons: the panels docked on \a area
    /// folded to a strip of their names beside the stage, each opening
    /// beside it; or put back.
    void setPanelsCollapsed(Qt::DockWidgetArea area, bool collapsed);
    /// Every side put back, as layouts are saved.
    void expandCollapsedPanels();
    struct CollapsedSide
    {
        class QToolBar* strip = nullptr;
        std::vector<QDockWidget*> docks;
    };
    std::map<int, CollapsedSide> _collapsed;
    std::map<int, QAction*> _collapseActions;
    /// Review Notes: notes on frames, kept on a guide layer.
    class NotesPanel* _notes = nullptr;
    QDockWidget* _notesDock = nullptr;
    /// Controllers: master controllers.
    class ControllersPanel* _controllers = nullptr;
    QDockWidget* _controllersDock = nullptr;
    class BehaviorsPanel* _behaviors = nullptr;
    QDockWidget* _behaviorsDock = nullptr;
    struct DocumentTab
    {
        /// Null while it is the document shown.
        fla::FLADocument* document = nullptr;
        fla::CommandStack history;
        QString path;
        QString name;
        int frame = 0;
        /// The zoom, pan and turn it was left at.
        PhoenixView::ViewState view;
        /// Its recovery copy, written while it has unsaved changes, shown
        /// or not. Null in a window that runs headless.
        std::unique_ptr<class AutoSave> autoSave;
        /// The window it is in, which a tab moved to another window changes.
        MainWindow* owner = nullptr;
    };
    std::vector<std::unique_ptr<DocumentTab>> _tabs;
    int _activeTab = -1;
    class DocumentTabBar* _tabBar = nullptr;
    bool _switchingTabs = false;
    /// Takes the document shown off the window, keeping it whole.
    /// A field being typed in the Properties or Behaviors panel, finished.
    void finishPanelEdits();
    void parkActiveDocument();
    /// What the window keeps about a document beyond the panels (copied
    /// layers, bitmaps out in an editor), let go as the document closes.
    void forgetDocument(const fla::FLADocument* document);
    /// A new tab at the end, with its recovery copy.
    DocumentTab& addTab();
    /// The recovery copy of \a tab, reading the document wherever it is.
    void giveAutoSave(DocumentTab& tab);
    /// The tab's document, file, name and whether it has unsaved changes,
    /// whether it is the one shown or one waiting.
    const fla::Document* tabDocument(const DocumentTab& tab) const;
    QString tabPath(const DocumentTab& tab) const;
    QString tabName(const DocumentTab& tab) const;
    bool tabModified(const DocumentTab& tab) const;
    class AutoSave* activeAutoSave() const;
    /// The right-click menu of the tab at \a index.
    void showTabMenu(int index, const QPoint& globalPos);
    /// Closes every tab but \a keep, or every tab, asking about unsaved
    /// changes first; nothing closes when the person cancels.
    void closeOtherTabs(int keep);
    void closeAllTabs();
    /// Shows \a path selected in Explorer or the Finder.
    static void revealInFileManager(const QString& path);
    /// Ctrl+Tab and Ctrl+Shift+Tab.
    void cycleTabs(int step);
    /// Takes the tab at \a index out of this window, document, history,
    /// view and all, showing another tab in its place; and puts one in
    /// at \a at, shown.
    std::unique_ptr<DocumentTab> detachTab(int index);
    void attachTab(std::unique_ptr<DocumentTab> tab, int at = -1);
    /// Move to New Window and Move to Window: the tab's document in
    /// another window, which a new one opens at \a globalPos when given.
    void moveTabToNewWindow(int index, const QPoint* globalPos = nullptr);
    void moveTabToWindow(int index, MainWindow* target, int at = -1);
    /// A tab dragged off the bar and let go: onto another window's tab bar
    /// it moves there, anywhere else to a window of its own.
    void tabDraggedOut(int index);
    friend class DocumentTabBar;
    /// Another window to hold documents: its own stage, timeline and
    /// panels, no start screen. It goes when it closes.
    static MainWindow* openSecondaryWindow();
    /// A window opened to take a tab, rather than the one Phoenix started
    /// with: it writes no layout or window place to the settings.
    bool _secondary = false;
    /// Quitting: every window's unsaved documents settled at once, then
    /// every window closed.
    static bool s_quitting;
    /// Closing once the unsaved documents were settled, after the close
    /// that asked about them was turned down to wait for the answers.
    bool _unsavedSettled = false;
    void quitAll();
    /// Asks about the unsaved documents in \a windows: one at a time, or
    /// Save All, Discard All or Cancel when there are several. \a settled is
    /// called once they are saved or discarded, and not when the person
    /// cancels.
    static void settleUnsaved(const QList<MainWindow*>& windows, QWidget* parent, const DocumentTab* except,
        std::function<void()> settled);
    /// The documents open in every window, for Reopen documents from last
    /// time; and opening them again.
    static void saveSession(const QList<MainWindow*>& windows);
    bool reopenSession();
    /// Lets go of what \a tab's document keeps read in memory while it
    /// waits (bitmaps, sounds); they are read again when it is shown.
    void releaseParkedMedia(DocumentTab& tab);

    /// Copy Layers: copies of the layers, for the document they came from,
    /// and the 3D scenes among them for any.
    std::vector<std::unique_ptr<fla::Layer>> _copiedLayers;
    const fla::Document* _copiedLayersFrom = nullptr;
    std::vector<fla::scene3d::HeldScene> _copiedScenes;
    /// Scene: the document's scenes.
    class ScenePanel* _scenes = nullptr;
    QDockWidget* _scenesDock = nullptr;
    /// Movie Explorer: the document as a tree, by scene and symbol.
    class MovieExplorer* _movieExplorer = nullptr;
    QDockWidget* _movieExplorerDock = nullptr;
    /// The scene the editor was last set up for.
    const fla::Timeline* _shownScene = nullptr;
    /// Function Curves: any property of the current layer over time.
    class FunctionCurvesPanel* _functionCurves = nullptr;
    QDockWidget* _functionCurvesDock = nullptr;
    /// The node graph of the timeline being edited.
    class NodeGraphPanel* _nodeGraph = nullptr;
    QDockWidget* _nodeGraphDock = nullptr;
    /// Interactive states of the timeline being edited.
    class StatesPanel* _states = nullptr;
    QDockWidget* _statesDock = nullptr;
    /// Palettes: linked palettes.
    class PalettesPanel* _palettes = nullptr;
    QDockWidget* _palettesDock = nullptr;
    /// My Brushes: the brushes kept at hand, of every kind.
    class MyBrushesPanel* _myBrushes = nullptr;
    QDockWidget* _myBrushesDock = nullptr;
    fla::mybrushes::ColorHold _brushColors;
    /// JSFL scripts: the Commands menu and the Output panel.
    class ScriptRunner* _scripts = nullptr;
    /// The installed extensions' HTML panels.
    class CepPanels* _cepPanels = nullptr;
    /// The SWF panels in Configuration/WindowSWF.
    class SwfPanels* _swfPanels = nullptr;
    /// Edit > Find and Replace, made when first asked for.
    class FindReplaceDialog* _findReplace = nullptr;
    void showFindReplace();
    /// Shows where \a match is: its scene or symbol, its frame, the object
    /// selected.
    void goToMatch(const fla::find::Match& match);
    /// File > Check Document: the FLA doctor on the open document.
    void checkDocument();
    /// File > Compare With: the diff command against another version.
    void compareWith();
    /// File > Export > Shots: the shots command on the saved episode.
    void exportShots();
    /// The library's master-file links: set one, or bring linked symbols
    /// up to date (all of them when \a names is empty).
    void linkToMaster(const QString& name);
    void updateLinked(const QStringList& names);
    /// Updates the linked symbols \a names, once the person agreed to.
    void updateLinkedNow(const QStringList& names);
    void refreshHistory();
    /// Edit > Repeat: the last Insert, Modify or Timeline command run, to
    /// run again on what is selected now.
    QAction* _repeatAction = nullptr;
    QPointer<QAction> _lastRepeatable;
    /// Workspaces: the dock layout as Phoenix first set it up, and the
    /// layouts saved by name.
    QByteArray _defaultLayout;
    bool _layoutRestored = false;
    /// Test Movie fills the screen (playMovie).
    bool _testMovieFills = false;
    void restoreLayout();
    void fillWorkspaceMenu(QMenu* menu);
    /// A workspace: the docks' arrangement, the tools' layout and the
    /// timeline's layers width, as JSON (what Export writes).
    QJsonObject currentWorkspace() const;
    // The Artist layout (main_window_artist.cpp).
    void buildArtistBars();
    void artistNewFrame(bool copy);
    void artistHold(int frames);
    void artistSetEase(const QString& ease);
    void refreshArtistContext();
    void artistBeginMove(const QPoint& viewPos);
    void artistEndMove();
    bool _artistLayout = false;
    QJsonObject _artistSavedWorkspace;
    QList<class QToolBar*> _artistBars;
    QDockWidget* _artistDock = nullptr;
    QAction* _artistLayoutAction = nullptr;
    class ColorSwatch* _artistStroke = nullptr;
    class ColorSwatch* _artistFill = nullptr;
    class QComboBox* _artistEase = nullptr;
    QWidget* _artistEaseBox = nullptr;
    class ArtistStage* _artistStage = nullptr;
    class StageDrawers* _artistDrawers = nullptr;
    class QToolButton* _artistProperties = nullptr;
    void placeArtistProperties();
    class ArtistTimeStrip* _artistStrip = nullptr;
    QAction* _artistStripAction = nullptr;
    void placeArtistStrip();
    /// A press held on the stage for the pop-up palette (touch screens), the
    /// button over a turned stage that sets it straight, and, with the menu
    /// bar put away (a phone), the strip's menu button: the other panels one
    /// at a time as a sheet, and the menu bar's menus.
    class StageHold* _artistHold = nullptr;
    QWidget* _artistStraighten = nullptr;
    void placeArtistStraighten();
    QPointer<QDockWidget> _artistSheet;
    void showArtistSheet(QDockWidget* dock);
    QAction* _artistMenuAction = nullptr;
    bool _artistCompact = false;
    /// The stage is fitted to the view until the window has come down to
    /// the page's size.
    bool _artistFitPending = false;
    struct ArtistMove;
    std::shared_ptr<ArtistMove> _artistMove;
    /// False when the docks' arrangement could not be used.
    bool applyWorkspace(const QJsonObject& workspace);
    void applyBuiltInWorkspace(const QString& name);
    void useWorkspace(const QString& name);
    void saveWorkspaceAs(const QString& name);
    QStringList savedWorkspaces() const;
    /// Floating panels, and the window, brought back onto a screen.
    void keepOnScreen();
    /// What Copy Motion copied, a motionObjectXML.
    std::string _copiedMotion;
    QDockWidget* _framePickerDock = nullptr;
    class ColorPanel* _colorPanel = nullptr;
    QDockWidget* _colorDock = nullptr;
    class SwatchesPanel* _swatchesPanel = nullptr;
    QDockWidget* _swatchesDock = nullptr;

    /// The Color panel's Apply to Selection: the selected shapes' fills
    /// become what new art is filled with, fitted to each.
    /// Whether \a element is still in \a document and that is the one open:
    /// for code that kept a pointer across a dialog or a wait.
    bool stillInDocument(const fla::FLADocument* document, const fla::DOMElement* element) const;
    void pinToText(fla::SymbolInstance* instance);
    void motionSketch();
    void applyFillToStrokes();
    void applyFillToSelection();
    /// Fills the selected shapes with the style's fill as one undo step
    /// named \a name; \a quiet says nothing when no shape is selected.
    void fillSelection(const char* name, bool quiet);

    /// A color picked for drawing goes onto the selected shapes too: their
    /// fills, or their strokes.
    void recolorSelection(bool stroke);
    /// A gradient swatch picked: new art and the selected shapes' fills
    /// take it.
    void useGradientSwatch(const fla::swatches::Gradient& gradient);
    /// The selected shapes' strokes take \a gradient as one undo step;
    /// false when no shape is selected.
    bool paintSelectedStrokes(const fla::swatches::Gradient& gradient);
    /// No Color for the fill (or stroke) takes it off the selected shapes,
    /// keeping it on any that would be left with neither.
    void removeFromSelection(bool stroke);

    /// Shows the selected graphic instance's frames in the Frame Picker.
    void updateFramePicker();
    /// The Frame Picker's choice of first frame, on a new keyframe with
    /// \a createKeyframe.
    void pickInstanceFrame(int frame, bool createKeyframe);

    /// Places an instance of a library item where it was dropped, centered
    /// there.
    void placeLibraryItem(const QString& kind, const QString& name, const QPointF& position);

    /// How Import Video brings a video in.
    struct VideoImportOptions
    {
        /// On a locked guide layer, which exports leave out.
        bool reference = true;
        /// No wider than the stage.
        bool fit = true;
        /// Its sound too, as a stream on the layer.
        bool sound = true;
        /// A bitmap on a keyframe for each frame, not one video.
        bool stills = false;
        /// Into the library only, on no layer.
        bool libraryOnly = false;
    };
    /// Brings the video file \a video into the timeline being edited, at
    /// its bottom. What goes wrong is shown, or with \a problems given goes
    /// there. False when nothing came in.
    bool importVideoFile(const QString& video, const VideoImportOptions& options, QStringList* problems = nullptr);
    /// Brings image and sound files into the library as one undo step,
    /// placing the images on the current frame with \a toStage: their
    /// top-left at the stage's, or centered on \a at when given. Sounds go on
    /// the current keyframe when dropped on the stage.
    /// \a problems, when given, gets what went wrong rather than a message.
    void importMedia(const QStringList& paths, bool toStage, const QPointF* at = nullptr, QStringList* problems = nullptr);
    /// Artwork or an image on a new stage of its own, fitted to it, for the
    /// viewer and the command line. False when nothing came in; \a problems
    /// gets what the import said.
    bool openArtwork(const QString& path, QStringList& problems);

    /// One SVG, Illustrator or PDF file, as drawing objects grouped on the
    /// stage (or a graphic symbol in the library), or a Photoshop document,
    /// as a layer for each of its layers and a folder for each group (or
    /// its layers' bitmaps in the library). Part of importMedia's step.
    void importArtwork(const QString& path, bool toStage, const QPointF* at, fla::Frame* frame,
        QStringList& problems, std::vector<fla::DOMElement*>& placed);

    /// Import to Stage of a numbered sequence: each image in its own blank
    /// keyframe on the current layer, from the playhead on.
    void importSequence(const QStringList& paths);

    /// Puts a library sound on the keyframe the playhead is in on the
    /// current layer, as dragging one onto the stage does.
    void attachSound(const QString& name);
    /// The same on \a layer at \a frame: where a sound dropped on the
    /// timeline goes.
    void attachSoundTo(fla::Layer* layer, int frame, const QString& name);

    /// The ffmpeg that ships with Phoenix; when it is missing, says so with
    /// \a title and gives an empty path.
    QString findFfmpeg(const QString& title);

    /// Ends whatever a tool or a panel is in the middle of, before an undo or
    /// redo moves the history under it.
    void settleGestures();

public:
    /// After an error nothing caught: closes any undo step it left open and
    /// writes a recovery copy.
    void settleAfterError();

private:

    /// After an undo or redo: lets go of whatever the document no longer
    /// holds (stage scope, selection, outliner, explorer and search results).
    void pruneToDocument();

    /// Which toolbox icon stands for \a tool, for the Properties panel's
    /// Tool tab.
    ToolIcons::Tool iconForTool(const Tool* tool) const;

    /// Symmetry, the drawing guides and the tool hints
    /// (main_window_drawing_aids.cpp): View > Symmetry and View > Drawing
    /// Guides in \a viewMenu, the stage's layer that shows them, and the
    /// status bar's hint.
    void createDrawingAids(QMenu* viewMenu);
    /// The toggle for symmetry drawing, for the menu and the toolbox.
    QAction* symmetryAction();
    /// Brings the toggles and the stage in line with the document's aids.
    void refreshDrawingAids();
    /// Hears the Properties panel's symmetry, guide and faucet options.
    void connectDrawingAidsPanel();
    QAction* _symmetryAction = nullptr;
    class ToolHintLabel* _toolHintLabel = nullptr;

    /// True while one of the tree and the stage is being brought in line
    /// with the other, so the change does not bounce back.
    bool _syncingSelection = false;
    QAction* _selectAllAction = nullptr;
    /// The snapping switches the document keeps.
    QAction* _snapToObjectsAction = nullptr;
    QAction* _snapGuidesAction = nullptr;
    QAction* _lockGuidesAction = nullptr;
    QAction* _deselectAllAction = nullptr;
    QAction* _cutAction = nullptr;
    QAction* _copyAction = nullptr;
    QAction* _pasteAction = nullptr;
    QAction* _pasteInPlaceAction = nullptr;
    QAction* _duplicateAction = nullptr;
    QAction* _groupAction = nullptr;
    QAction* _smoothAction = nullptr;
    QAction* _straightenAction = nullptr;
    QAction* _optimizeAction = nullptr;
    QAction* _linesToFillsAction = nullptr;
    QAction* _expandFillAction = nullptr;
    QAction* _softenFillAction = nullptr;
    /// Timeline commands on a right-click in the frames.
    QMenu* _framesMenu = nullptr;

    /// Frames copied with Copy Frames, one list of spans per layer copied,
    /// top layer first, each numbered from 0.
    /// Shared by every window, with the document they came from.
    static std::vector<std::vector<std::unique_ptr<fla::Frame>>>& _frameClipboard;
    static const fla::Document* _frameClipboardFrom;

    /// Points the copied frames' symbol instances at \a library's symbols
    /// (at nothing for null).
    void relinkFrameClipboard(const fla::SymbolList* library);
    QAction* _onionSkinAction = nullptr;

    /// Plays the document's sounds with the timeline.
    class TimelineAudio* _timelineAudio = nullptr;
    /// The scene's loudness a frame, for behaviors that follow sound:
    /// worked out from its sounds when they change.
    double loudnessAt(const fla::Document& document, int frame);
    /// The scene's sound's spectrum and wave on a frame, for behaviors.
    bool spectrumAt(const fla::Document& document, int frame, std::vector<double>& bands, std::vector<double>& wave);
    fla::audio::Analysis _spectrum;
    std::vector<double> _loudness;
    std::string _loudnessSounds;
    unsigned _loudnessRevision = 0;
    bool _loudnessChecked = false;
    QAction* _ungroupAction = nullptr;
    QAction* _breakApartAction = nullptr;
    QAction* _convertToSymbolAction = nullptr;
    QAction* _swapSymbolAction = nullptr;
    QAction* _templateFieldsAction = nullptr;
    QAction* _swapBitmapAction = nullptr;
    QAction* _traceBitmapAction = nullptr;
    QMenu* _transformMenu = nullptr;
    std::vector<QAction*> _transformActions;
    QAction* _distributeAction = nullptr;
    std::vector<QAction*> _combineActions;
    QAction* _arrangeActions[4] = {nullptr, nullptr, nullptr, nullptr};

    /// Copies of the shapes last cut or copied. Only shapes can be copied so
    /// far, since nothing else can be cloned yet.
    /// What Copy took: copies of the elements, of any kind, in stacking
    /// order. The system clipboard carries them too (see copy()).
    /// Shared by every window, with the document it came from, whose
    /// library items a paste into another document brings along.
    static std::vector<std::unique_ptr<fla::Element>>& _clipboard;
    static const fla::Document* _clipboardFrom;

    /// The shapes currently selected, in selection order.
    std::vector<fla::Shape*> selectedShapes() const;

    /// The elements currently selected, of any kind, in stacking order.
    std::vector<fla::Element*> selectedElements() const;

    /// Adds copies of \a sources to the current frame as one undo step and
    /// selects them. With \a centerInView the copies are moved so that they
    /// sit in the middle of the view, which is where a paste lands.
    void placeCopies(const std::vector<const fla::Element*>& sources, const char* name,
        bool centerInView,
        bool acrossFrames = false);

    /// The media type the system clipboard carries copied elements under,
    /// as an XFL document, between Phoenix windows.
    static constexpr const char* kElementsMime = "application/x-phoenix-xfl-elements";
    /// And the paint brushes their strokes draw with, as a
    /// PaintBrushDefinitions.xml, for the document they are pasted into.
    static constexpr const char* kPaintBrushesMime = "application/x-phoenix-paint-brushes";

    /// Puts what Copy took on the system clipboard as well.
    void putOnSystemClipboard();

    /// Pastes what another window or application put on the system
    /// clipboard: copied elements, or text as a text field. False when the
    /// clipboard holds this window's own copy, or nothing it can paste.
    bool pasteFromSystemClipboard(const char* name, bool centerInView);

    /// Whether Paste has something to paste.
    bool canPaste() const;
#ifdef PHOENIX_CLOUD
    /// Phoenix Cloud (main_window_cloud.cpp): File > Phoenix Cloud and
    /// Import > Open Library from Phoenix Cloud.
    void addCloudMenu(QMenu* fileMenu, QMenu* importMenu);
    /// The document shown or the tabs changed: the status bar's cloud part
    /// follows, and cloud documents no longer open let go of their locks.
    void cloudDocumentShown();
    /// A copy of a cloud document left on this computer, opened again: the
    /// cloud's version opens instead. False for any other file.
    bool openCloudCopy(const QString& path);
    /// Waits for saves still going up to Phoenix Cloud.
    void finishCloudSaves();
    /// File > Phoenix Cloud > Save a Copy to Cloud.
    void saveCopyToCloud();
    class CloudStatus* _cloudStatus = nullptr;
#endif
    QAction* _undoAction = nullptr;
    QAction* _redoAction = nullptr;
    /// Display name of the open file, without the modified marker.
    QString _documentName;
    /// Where the document was last saved or loaded from, for File > Save.
    QString _documentPath;
    /// Publishing: the folder an empty parent folder stands for (the
    /// document's own, or the last one chosen for a document never saved);
    /// the folder the last Publish wrote into; and the unsaved document
    /// whose settings the first Publish already showed.
    QString publishDocumentFolder() const;
    /// Edits the publish settings; \a done is told, once they are accepted,
    /// whether they were closed with Publish.
    void editPublishSettings(bool fromPublish, std::function<void(bool publish)> done);
    QString _publishedFolder;
    const fla::Document* _publishAskedFor = nullptr;
    /// What the last SWF export could not put in as it is.
    QStringList _swfNotes;
    /// How many frames the last SWF export wrote (every scene, one after
    /// another, when it kept the movie's structure).
    int _swfFrames = 0;
    Player* _player;
    Updater* _updater;
    DocumentView* _documentView;
    PhoenixView* _phoenixView;
    TimelineView* _timelineView;
    QMenu* _recentFilesMenu;

    QStringList _recentFiles;

    /// A new, empty document of that size, rate and stage color, in place
    /// of the one open; an HTML5 Canvas one with \a canvas.
    void createNewDocument(int width, int height, double frameRate, const QColor& stage, bool canvas = false);
    QString _lastDirectory;
    bool _highQualityAntiAliasing = true;

    // Friendlier ways in (main_window_friendly.cpp): the pop-up palette,
    // recent colors, the Simple workspace, first-use hints and starter
    // templates.
    void setupFriendly();
    void showPopupPalette(const QPoint& globalPos);
    /// Whether a right-click on the stage opens the pop-up palette rather
    /// than the stage menu: asked for in Preferences, with a drawing tool.
    bool popupPaletteOnRightClick() const;
    /// The fill or \a stroke color set as a swatch would set it; \a done
    /// when the pick is finished, which recolors the selection.
    void setStyleColor(const QColor& color, bool stroke, bool done);
    /// After each edit: notes the colors drawn with and shows a hint the
    /// edit earns.
    void noteFriendlyEdit();
    void showFirstUseHint(int event, const std::string& tween = std::string());
    /// The Simple workspace's docks and tools, over Phoenix's own layout.
    void applySimpleWorkspace();
    void rememberFullWorkspace();
    void prepareStartDialog(StartDialog& dialog);
    void openStarterTemplate(const QString& id);
    PopupPalette* _popupPalette = nullptr;
    HintBubble* _hintBubble = nullptr;
    fla::FirstUseHints _hints;
    const fla::Command* _friendlyTop = nullptr;
    size_t _friendlyIndex = 0;
    const void* _friendlyDocument = nullptr;
};
