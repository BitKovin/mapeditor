// graph/graph_panel -- the Graph dock: node canvas (QtNodes), searchable palette, properties of the selected node, variables, and the
// generated .rscript with diagnostics. The graph is an rgraph::Document; saving writes <name>.rgraph.json and the generated <name>.g.rscript
// (docs/VISUAL_SCRIPTING_DESIGN.md sections 7, 8, 18). Nothing runs inside the editor.
// Thread: UI thread only.
#pragma once

#include <map>
#include <QPointF>
#include <QString>
#include <QWidget>

#include <rgraph/rgraph.h>

#include <functional>
#include <memory>

class QLabel;
class QListWidget;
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
    std::function<bool(QString& levelId)> pickEntity;
    /// Set by the host: puts a logic_graph entity into the level with these keyvalues ("script" and one "var_<symbol>" per exposed variable).
    std::function<bool(const std::vector<std::pair<std::string, std::string>>& keyvalues)> placeInLevel;
    /// The keyvalues of the logic_graph entity for this graph: the generated script's file name and the exposed variables with their defaults.
    std::vector<std::pair<std::string, std::string>> levelKeyvalues() const;
    QString graphPathInGame() const;   // the graph file relative to the game folder
    QString graphPathIn(const QString& root) const;   // ... relative to this root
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
    /// Saves, then asks the host to place the entity. False when the graph has errors or no host is attached.
    bool placeInLevelNow(QString* error = nullptr);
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
    void addNodeUndoable(const rgraph::PaletteEntry& e);   // what the palette does
    void undo();
    void redo();
    void removeVariableAt(int row);   // also removes the nodes that use it
    QString sourceText() const;
    int diagnosticCount() const;

Q_SIGNALS:
    void changed();

private:
    void buildUi();
    void refreshPalette();
    void refreshVariables();
    void refreshProperties();
    void markDirty();
    void onSelectionChanged();
    void highlightSource(const std::string& guid);
    void rebuildScene();
    bool maybeSave();
    void openDialog();
    void saveDialog(bool as);
    void addVariable();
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
    QPlainTextEdit* source_ = nullptr;
    QListWidget* diagList_ = nullptr;
    QLabel* status_ = nullptr;
    QTimer* regenTimer_ = nullptr;
    QTimer* apiTimer_ = nullptr;
    qint64 apiStamp_ = -1;   // modification time (ms) and size of the API file last loaded

    rgraph::GenerateResult gen_;
    std::vector<rgraph::Diagnostic> faults_;   // runtime faults of the last run, kept across regeneration
    std::map<std::string, unsigned long long> trace_;   // node guid -> times it ran in the last traced run
    QString path_;
    bool dirty_ = false;
    bool busy_ = false;   // programmatic changes (no feedback loops between selection, source view and forms)
};

} // namespace native::graph
