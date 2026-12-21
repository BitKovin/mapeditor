// graph/graph_panel -- the Graph dock: node canvas (QtNodes), searchable palette, properties of the selected node, variables, and the
// generated .rscript with diagnostics. The graph is an rgraph::Document; saving writes <name>.rgraph.json and the generated <name>.g.rscript
// (docs/VISUAL_SCRIPTING_DESIGN.md sections 7, 8, 18). Nothing runs inside the editor.
// Thread: UI thread only.
#pragma once

#include <map>
#include <QPoint>
#include <QPointF>
#include <QtNodes/Definitions>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <rgraph/rgraph.h>

#include <array>
#include <functional>
#include <memory>

class QAction;
class QLabel;
class QPushButton;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPlainTextEdit;
class QTabWidget;
class QTimer;
class QFormLayout;
class QTableWidget;

namespace QtNodes { class GraphicsView; }

namespace native::graph {

class GraphScene;
class PaletteWidget;
class RGraphModel;

/// What the level editor knows about an entity the graph can refer to.
struct EntityInfo {
    QString levelId;      // the id the exporter writes as levelId
    QString levelClass;   // the level classname (func_door, trigger, ...)
    QString name;         // its targetname, when it has one
};

class GraphPanel : public QWidget {
    Q_OBJECT
public:
    explicit GraphPanel(QWidget* parent = nullptr);
    ~GraphPanel() override;

    // ---- document ------------------------------------------------------------------------------------------------------------------
    void newGraph();
    bool openFile(const QString& path, QString* error = nullptr);
    bool saveFile(const QString& path, QString* error = nullptr);   // also writes the generated .g.rscript beside it
    bool loadApiFile(const QString& path, QString* error = nullptr);
    /// Loads <gameRoot>/script_api.json (written by the game when the registered API changed) if it is new or changed since the last load. True when it loaded.
    bool refreshApi();
    /// Set by the host: the level id of the entity selected in the 3D view (false = nothing usable selected). The pipette of Entity Reference nodes.
    std::function<bool(EntityInfo&)> pickEntity;
    /// Set by the host: saves the map too. Ctrl+S in the Graph saves the graph (a level graph saves itself anyway) and the map together.
    std::function<void()> saveMap;
    /// Set by the host: the entity with this level id in the open level (false = none). Typing an id into an Entity Reference node uses it.
    std::function<bool(const QString& levelId, EntityInfo&)> findEntity;
    /// Set by the host: puts a logic_graph entity into the level with these keyvalues ("script" and one "var_<symbol>" per exposed variable).
    std::function<bool(const std::vector<std::pair<std::string, std::string>>& keyvalues)> placeInLevel;
    /// Set by the host: whether the graph editor is docked in the main window's dock area (the "Dock / Float" toolbar button, DX.8c).
    std::function<bool()> isDocked;
    /// Set by the host: docks (true) or floats (false) the graph editor as its own window; keeps the setting in step.
    std::function<void(bool)> setDocked;
    /// Set by the host: true when exactly one logic_graph entity is selected -- the "Place in level" button becomes "Assign to selected".
    std::function<bool()> canAssign;
    /// Set by the host: saves the graph and gives the selected logic_graph entity this graph (its "graph" keyvalue).
    std::function<bool(const std::string& graphPath)> assignToSelected;
    /// The keyvalues of the logic_graph entity for this graph: the generated script's file name and the exposed variables with their defaults.
    std::vector<std::pair<std::string, std::string>> levelKeyvalues() const;
    QString graphPathInGame() const;   // the graph file relative to the game folder
    /// The script class a level classname is exposed as (func_door -> Door); "Entity" for the rest. Matches the engine's RS_CLASS_AS names.
    static QString scriptClassFor(const QString& levelClass);
    /// Fills an Entity Reference node from what the level knows about the entity: level id, class and a title with its name.
    void applyEntityInfo(const QString& nodeGuid, const EntityInfo& info);
    /// Adds an Entity Reference node for the entity selected in the 3D view, everything filled in. Returns its guid ("" and an error when nothing usable is selected).
    QString addSelectedEntity(QString* error = nullptr);
    /// Unreal Level Blueprint: what can be done with one level entity: its events ("On Opened"), its functions ("Open", wired to the entity) and a
    /// reference. All in one category named after the entity.
    std::vector<rgraph::PaletteEntry> entityEntries(const EntityInfo& info) const;
    static QString entityCategory(const EntityInfo& info);
    /// Adds a palette entry at a scene position. A function of the selected entity also gets a reference to it (reused when the graph has one)
    /// wired into its Target. Returns the new node's guid.
    QString placeEntry(const rgraph::PaletteEntry& e, QPointF scenePos);
    /// The host calls this when the level selection changes: the palette's entity section follows it.
    void levelSelectionChanged();
    /// The host calls this when another map is opened or the map is saved under a new name: the panel shows that level's graph (unless another
    /// graph with changes is open).
    void levelChanged();
    /// Opens (or starts) the open map's own graph, like Unreal's Level Blueprint. It saves itself and the game runs it without any entity.
    bool openLevelGraph(QString* error = nullptr);
    QString levelGraphPath() const;
    bool isLevelGraph() const;
    /// The selected entity's events and functions as a popup at a screen position (toolbar button).
    void showEntityMenu(QPoint globalPos);
    /// Where the published script of this graph lives in the game folder ("" while unsaved).
    QString compiledPathInGame() const;
    /// Loads the faults and trace files the game wrote after the last Play when they changed. True when something was loaded.
    bool pollRunFiles();
    /// The script_api.json the panel reads: a picked file, <game folder>/script_api.json, or GameData/script_api.json of the configured game. "" = none.
    QString apiFile() const;
    /// Asks for the game's API file or executable (a missing API: the entity section and the hint offer this).
    void findApiDialog();
    QString hintText() const;
    /// The palette the context menu and the side list show: the selected entity's section first.
    std::vector<rgraph::PaletteEntry> fullPalette(QString* openCategory = nullptr) const;
    QString graphPathIn(const QString& root) const;   // ... relative to this root
    bool eventFilter(QObject* watched, QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    QString placeEntryImpl(const rgraph::PaletteEntry& e, QPointF scenePos);
    /// Moves a freshly placed node onto the grid (when snapping is on); the node must exist (its layout decides the anchor).
    void snapNewNode(QtNodes::NodeId id);
    QString addConnectedNodeImpl(const rgraph::PaletteEntry& e, QtNodes::NodeId node, QtNodes::PortType type, QtNodes::PortIndex index, QPointF scenePos);
    /// Palette entries that have a pin a wire from/to this port could use (the dragged-pin search).
    std::vector<rgraph::PaletteEntry> entriesFor(QtNodes::NodeId node, QtNodes::PortType type, QtNodes::PortIndex index, QString* openCategory = nullptr) const;
    /// Adds the node at scenePos and wires its first fitting pin to the port. Returns the new node's guid.
    QString addConnectedNode(const rgraph::PaletteEntry& e, QtNodes::NodeId node, QtNodes::PortType type, QtNodes::PortIndex index, QPointF scenePos);
    void offerNodesFor(QtNodes::NodeId node, QtNodes::PortType type, QtNodes::PortIndex index, QPointF scenePos, QPoint screenPos);
    /// An entity dropped on the canvas (dragged from the Outliner): its reference node, made or found, and (openMenu) the entity's events and functions
    /// at the drop point, like Unreal's Level Blueprint. Returns the reference node's guid, "" when the id is unknown.
    /// A node dragged out of the side list: the list entry at `index`, placed where it is dropped. Returns its guid.
    QString dropPaletteEntry(int index, QPointF scenePos);
    /// "Add to Graph" on the selected entity: its reference node in the middle of the view, with its events and functions open beside it.
    QString referenceSelected();
    /// Ctrl+S on the canvas: the graph is saved (a level graph also published to the game) and the host saves the map.
    void saveEverything();
    /// Follows the level: a reference or event node whose entity was renamed takes the new name; one whose entity is gone gets an error ("this entity no
    /// longer exists"). Called when the level changes.
    void syncEntities();
    /// Titles of the "Recent" entries, newest first (tests).
    std::vector<std::string> recentTitles() const;
    /// Double-click on a wire: a reroute node of the wire's type where the wire is, splitting it in two (one undo step). Returns its guid.
    QString insertReroute(QtNodes::ConnectionId wire, QPointF scenePos);
    /// Home / F / C on the canvas: frame everything, frame the selection, put a comment box around the selection (also callable from tests).
    void frameAll();
    void frameSelection();
    QString commentSelection();
    /// A key pressed on the canvas (B, D, S + click, Home, F, C); true when it was one of these.
    bool canvasKey(int key, Qt::KeyboardModifiers mods);
    /// A click on empty ground with B, D or S held: places that node. Returns its guid, "" when no key is held.
    QString placeHeldKeyNode(QPointF scenePos);
    QString dropEntity(const QString& levelId, QPointF scenePos, bool openMenu = true, QPoint screenPos = QPoint());
    /// A variable dropped on the canvas (dragged from the variables list): Ctrl makes a Get, Alt a Set, otherwise a small menu asks. Returns the new node's guid.
    QString dropVariable(const QString& symbol, QPointF scenePos, Qt::KeyboardModifiers mods, QPoint screenPos = QPoint(), bool ask = true);
    /// The names of the variables as the left column lists them (tests).
    QListWidget* variableList() const { return varList_; }
    /// A click at this viewport position on the constant of an unwired input: toggles a bool, opens the in-node editor otherwise. True when used.
    bool editConstantAt(const QPoint& viewportPos);
    void setConstant(const std::string& guid, const std::string& key, const std::string& value);
    /// Changes a node (its props and title) as one undo step; nothing happens when `change` leaves it as it is.
    void editNode(const std::string& guid, const QString& text, const std::function<void(rgraph::Node&)>& change);
    /// Puts a node's props and title back to a stored state (the undo commands call this).
    void applyNodeState(const std::string& guid, const std::map<std::string, std::string>& props, const std::string& title);
    /// Writes the generated script to <gameRoot>/scripts/<name>.g.rscript, where the logic_graph entity finds it ("scripts/<name>.g.rscript").
    /// True when there is nothing to publish (no saved graph) or it was written; false when the graph has errors or the write failed.
    bool publishScript(const QString& root, QString* error = nullptr);
    /// Runtime faults reported by the running game (<script>.faults.json, written by the logic_graph entity): shown as errors on the nodes.
    /// Returns the number loaded, -1 when the file cannot be read.
    int loadFaultsFile(const QString& path, QString* error = nullptr);
    void clearFaults();
    /// Reads a <script>.trace.json the game wrote ({"<node guid>": run count}) and lists how often each node ran. Returns the node count, -1 on error.
    int loadTraceFile(const QString& path, QString* error = nullptr);
    int traceCount() const { return static_cast<int>(trace_.size()); }
    int faultCount() const { return static_cast<int>(faults_.size()); }
    QString faultNodeGuid(int i) const { return QString::fromStdString(faults_.at(static_cast<size_t>(i)).nodeGuid); }
    /// Set by the host: the game (assets) folder, where the Load faults button looks for scripts/<name>.g.rscript.faults.json.
    std::function<QString()> gameRoot;
    /// Set by the host: the open map's name ("" while the map is unsaved). Its level graph is <game>/scripts/levels/<name>.rgraph.json.
    std::function<QString()> levelName;
    /// Set by the host: the game executable ("" when not configured). Run with --dump-script-api when the API file is missing or older.
    std::function<QString()> gameExe;
    /// Set by the host: the game's working folder ("" = unknown). Its GameData/script_api.json is where the game writes the API.
    std::function<QString()> gameWorkingDir;
    /// Set by the host: a script_api.json the user picked for this folder ("" = none), and how to remember a new pick.
    std::function<QString()> apiFileSetting;
    std::function<void(const QString&)> rememberApiFile;
    /// Set by the host: whether nodes snap to the grid (the "Snap" toggle), and how to remember a new setting.
    std::function<bool()> snapSetting;
    std::function<void(bool)> rememberSnap;
    /// Grid snapping of node placements and drags (default on); the tool bar toggle and the host set it.
    bool snapEnabled() const { return snapEnabled_; }
    void setSnapEnabled(bool on);
    /// Saves, then asks the host to place the entity. False when the graph has errors or no host is attached.
    bool placeInLevelNow(QString* error = nullptr);
    /// Saves, then asks the host to give the selected logic_graph entity this graph. False when the graph has errors or no host is attached.
    bool assignToSelectedNow(QString* error = nullptr);
    /// The host calls this when the graph dock floats or docks: the toolbar button's text follows isDocked(); it is hidden while the
    /// host sets no setDocked.
    void dockStateChanged();
    QString filePath() const { return path_; }
    bool dirty() const { return dirty_; }

    rgraph::Document& document() { return *doc_; }
    rgraph::Library& library() { return lib_; }
    const rgraph::GenerateResult& generated() const { return gen_; }
    /// Runs the generator now (otherwise it runs shortly after the last edit).
    void regenerateNow();
    /// Adds a node from the library at the middle of the view; returns its guid ("" when the kind is unknown).
    QString addNode(const QString& kind, const QMap<QString, QString>& props = {}, QPointF offset = QPointF());
    bool connectPins(const QString& fromGuid, const QString& fromPin, const QString& toGuid, const QString& toPin);
    void selectNode(const QString& guid);
    /// Collapses the selected nodes into one Subgraph node / expands the selected Subgraph nodes (editor-only grouping).
    bool groupSelection();
    bool ungroupSelection();
    /// The "not available here" quick-fix: stores output `pin` of node `guid` in a new variable; returns its name ("" = not possible).
    QString promoteToVariable(const QString& guid, const QString& pin);
    /// The right-click menu of a pin: break its links (all, or one), promote it to a variable, reset its constant. Every action is one undo step.
    QMenu* pinMenu(QtNodes::NodeId node, QtNodes::PortType type, QtNodes::PortIndex index);
    /// "Add pin" / "Remove last pin" for the nodes that have a count (Sequence, Switch, Parallel); one undo step each.
    void addPinActions(QMenu* menu, QtNodes::NodeId node);
    void addAlignActions(QMenu* menu);   // Align left / right / top / bottom for two or more selected nodes
    /// Straightens the selection: each node with a wire into it moves vertically so its anchor input pin is level with the
    /// source pin (one undo step, "Straighten"). Q on the canvas or the node menu.
    void straightenSelection();
    /// Every node onto the grid (one undo step, "Snap all to grid").
    void snapAllToGrid();
    enum class Edge { Left, Right, Top, Bottom };
    /// Moves the selected nodes so their `edge` lines up (one undo step).
    void alignSelection(Edge edge);

    void setCount(const std::string& guid, int count);
    /// A new parameter (param1:int32 ...) on a Custom Event: its Call nodes get the input too. One undo step.
    void addEventParameter(const std::string& guid);
    void removeEventParameter(const std::string& guid);
    /// An input gets a new variable (its constant as the default) and a Get node wired in. Returns the variable's symbol.
    QString promoteInputToVariable(QtNodes::NodeId node, QtNodes::PortIndex index);
    void addNodeUndoable(const rgraph::PaletteEntry& e);   // what the palette does
    void undo();
    void redo();
    void removeVariableAt(int row);   // also removes the nodes that use it
    void refreshVariables();   // the list and the table follow the document
    void addVariable();        // a new variable (one undo step)
    /// The variables with the names their Get and Set nodes carry: what one undo step of a variable edit stores.
    struct VarSnapshot {
        std::vector<rgraph::Variable> vars;
        std::vector<std::array<std::string, 3>> nodes;   // guid, var, title
    };
    VarSnapshot variableSnapshot() const;
    void applyVariableSnapshot(const VarSnapshot& s);
    void pushVariableEdit(const VarSnapshot& before);   // the document already holds the new state; makes it an undo step
    QString sourceText() const;
    /// The compile chip in the toolbar: "Compiled", "1 warning", "2 errors".
    QString statusChipText() const;
    int diagnosticCount() const;
    QStringList diagnosticTexts() const;   // the lines of the messages strip, in order

Q_SIGNALS:
    void changed();

private:
    void buildUi();
    void refreshPalette();
    void refreshProperties();
    void markDirty();
    void setClean();        // the graph equals its file: the title loses its "*"
    void resetRunState();   // drops the messages of the graph that was open before
    void onSelectionChanged();
    void highlightSource(const std::string& guid);
    void rebuildScene();
    bool maybeSave();
    void openDialog();
    void saveDialog(bool as);
    void removeVariable();
    void variableEdited(int row, int col);
    std::string selectedGuid() const;
    std::vector<std::string> selectedGuids() const;

    rgraph::Library lib_;
    std::unique_ptr<rgraph::Document> doc_;
    std::unique_ptr<RGraphModel> model_;
    std::unique_ptr<GraphScene> scene_;
    QtNodes::GraphicsView* view_ = nullptr;
    PaletteWidget* palette_ = nullptr;
    QTabWidget* tabs_ = nullptr;
    QWidget* propsHost_ = nullptr;
    QFormLayout* propsForm_ = nullptr;
    QTableWidget* varTable_ = nullptr;
    QPushButton* chip_ = nullptr;   // compile result: "Compiled", "2 errors", "1 warning"; a click shows the list
    QListWidget* varList_ = nullptr;   // the left column's list of variables ("My Blueprint"): add, rename in place, drag onto the canvas
    void varListMenu(const QPoint& pos);
    void varListRenamed(QListWidgetItem* item);
    QPlainTextEdit* source_ = nullptr;
    QListWidget* diagList_ = nullptr;
    QLabel* status_ = nullptr;
    QTimer* regenTimer_ = nullptr;
    QTimer* apiTimer_ = nullptr;
    QLineEdit* constantEdit_ = nullptr;   // the editor open over a constant, if any
    qint64 apiStamp_ = -1;   // modification time (ms) and size of the API file last loaded
    qint64 faultsStamp_ = -1, traceStamp_ = -1;   // the run files last loaded (picked up by themselves after Play)
    QLabel* hint_ = nullptr;   // the how-to line over the canvas
    QTimer* autosaveTimer_ = nullptr;   // the level graph saves (and publishes) itself shortly after each change
    QString shownLevel_;   // level graph path the panel last followed
    qint64 dumpedFor_ = -1;   // modification time of the game executable the API was last asked from

    rgraph::GenerateResult gen_;
    std::vector<rgraph::Diagnostic> faults_;   // runtime faults of the last run, kept across regeneration
    std::map<std::string, unsigned long long> trace_;   // node guid -> times it ran in the last traced run
    QString path_;
    bool dirty_ = false;
    bool snapEnabled_ = true;   // nodes snap to the grid when placed and dragged (Alt while dragging = free position)
    QAction* snapAction_ = nullptr;   // the tool bar toggle
    QPushButton* placeButton_ = nullptr;   // "Place in level" / "Assign to selected" (DX.8c)
    QPushButton* dockButton_ = nullptr;   // "Dock" / "Float" (DX.8c)
    void updatePlaceButton();
    bool busy_ = false;   // programmatic changes (no feedback loops between selection, source view and forms)
    int heldKey_ = 0;   // B, D or S held on the canvas: the next click on empty ground places Branch, Delay or Sequence
    std::vector<rgraph::Diagnostic> entityFaults_;   // entities the nodes point at that the level no longer has
    std::vector<rgraph::PaletteEntry> recent_;   // the last nodes placed from the palette (newest first), offered under "Recent"
    void noteRecent(const rgraph::PaletteEntry& e);
};

} // namespace native::graph
