#include "graph/graph_panel.h"

#include "graph/graph_layout.h"
#include "graph/graph_scene.h"
#include "graph/palette_widget.h"
#include "graph/rgraph_model.h"

#include <cmath>
#include <QtNodes/internal/GraphicsView.hpp>
#include <QtNodes/internal/GraphicsViewStyle.hpp>
#include <QtNodes/internal/StyleCollection.hpp>
#include "graph/graph_minimap.h"
#include <QtNodes/internal/NodeGraphicsObject.hpp>
#include <QtNodes/internal/UndoCommands.hpp>

#include <QAction>
#include <QApplication>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QCursor>
#include <QDropEvent>
#include <QMimeData>
#include <QUuid>
#include <algorithm>
#include <QComboBox>
#include <QJsonParseError>
#include <QJsonObject>
#include <QJsonDocument>
#include <QJsonArray>
#include <QCompleter>
#include <QCheckBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QInputDialog>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QIcon>
#include <QPixmap>
#include <QMenu>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextBlock>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace native::graph {

const char* const kVariableMime = "application/x-mapeditor-graph-variable";

// The variables list: dragging an item carries the variable's name for the canvas to turn into a Get or Set.
class VarListWidget : public QListWidget {
public:
    explicit VarListWidget(QWidget* parent) : QListWidget(parent) {
        setDragEnabled(true);
        setDragDropMode(QAbstractItemView::DragOnly);
        setDefaultDropAction(Qt::CopyAction);
    }
protected:
    QMimeData* mimeData(const QList<QListWidgetItem*>& items) const override {
        auto* m = new QMimeData();
        if (!items.isEmpty()) m->setData(QString::fromLatin1(kVariableMime), items.first()->data(Qt::UserRole).toString().toUtf8());
        return m;
    }
};

namespace {
// One edit of a node's properties or title, as an undo step (typed constants, the properties form, "Reset to default").
class SetNodeCommand : public QUndoCommand {
public:
    using Props = std::map<std::string, std::string>;
    SetNodeCommand(GraphPanel* panel, std::string guid, Props before, std::string beforeTitle, Props after, std::string afterTitle, const QString& text)
        : QUndoCommand(text), panel_(panel), guid_(std::move(guid)), before_(std::move(before)), beforeTitle_(std::move(beforeTitle)), after_(std::move(after)), afterTitle_(std::move(afterTitle)) {}
    void undo() override { panel_->applyNodeState(guid_, before_, beforeTitle_); }
    void redo() override { panel_->applyNodeState(guid_, after_, afterTitle_); }
private:
    GraphPanel* panel_;
    std::string guid_;
    Props before_;
    std::string beforeTitle_;
    Props after_;
    std::string afterTitle_;
};

// A variable edit (add, rename, type, default, exposure) as an undo step. The first redo is skipped: the edit was made already.
class SetVariablesCommand : public QUndoCommand {
public:
    SetVariablesCommand(GraphPanel* panel, GraphPanel::VarSnapshot before, GraphPanel::VarSnapshot after, const QString& text)
        : QUndoCommand(text), panel_(panel), before_(std::move(before)), after_(std::move(after)) {}
    void undo() override { panel_->applyVariableSnapshot(before_); }
    void redo() override { if (first_) { first_ = false; return; } panel_->applyVariableSnapshot(after_); }
private:
    GraphPanel* panel_;
    GraphPanel::VarSnapshot before_, after_;
    bool first_ = true;
};
} // namespace

namespace {

bool readFile(const QString& path, std::string& out, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) { if (error) *error = f.errorString(); return false; }
    out = f.readAll().toStdString();
    return true;
}

bool writeFile(const QString& path, const std::string& text, QString* error) {
    // An unchanged file is left alone: the game does not reload it, and its time stays the time of this version (stale run files are told by it).
    if (QFile old(path); old.open(QIODevice::ReadOnly) && old.size() == static_cast<qint64>(text.size()) && old.readAll() == QByteArray::fromStdString(text)) return true;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) { if (error) *error = f.errorString(); return false; }
    f.write(text.data(), static_cast<qint64>(text.size()));
    return true;
}

QString newGraphId() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }

const char* const kTypes[] = {"bool", "int32", "float", "double", "string", "int64", "vec3", "Entity", "int32[]", "float[]", "string[]", "bool[]", "Entity[]"};

} // namespace

GraphPanel::GraphPanel(QWidget* parent) : QWidget(parent) {
    buildUi();
    newGraph();
}

GraphPanel::~GraphPanel() = default;

void GraphPanel::buildUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(4, 4, 4, 4);

    auto* bar = new QHBoxLayout;
    const auto button = [&](const QString& text, auto&& fn) {
        auto* b = new QPushButton(text, this);
        connect(b, &QPushButton::clicked, this, fn);
        bar->addWidget(b);
        return b;
    };
    button(tr("Level graph"), [this] {
        if (isLevelGraph() || !maybeSave()) return;
        QString err;
        if (!openLevelGraph(&err)) status_->setText(err);
    })->setToolTip(tr("This map's own graph (like Unreal's Level Blueprint): saved by itself, run by the game when the level loads"));
    button(tr("New"), [this] { if (maybeSave()) newGraph(); });
    button(tr("Open..."), [this] { openDialog(); });
    button(tr("Save"), [this] { saveDialog(false); });
    button(tr("Save As..."), [this] { saveDialog(true); });
    {
        auto* b = new QPushButton(tr("Selected entity..."), this);
        bar->addWidget(b);
        connect(b, &QPushButton::clicked, this, [this, b] { showEntityMenu(b->mapToGlobal(QPoint(0, b->height()))); });
        b->setToolTip(tr("Events and functions of the entity selected in the level (also at the top of the right-click menu)"));
    }
    placeButton_ = button(tr("Place in level"), [this] {
        QString err;
        if (canAssign && canAssign()) {   // one logic_graph selected: the graph goes to it instead of a new entity (DX.8c)
            if (!assignToSelectedNow(&err)) status_->setText(err.isEmpty() ? tr("Could not assign the graph") : err);
        } else if (!placeInLevelNow(&err)) status_->setText(err.isEmpty() ? tr("Could not place the entity") : err);
    });
    placeButton_->setObjectName(QStringLiteral("placeButton"));
    placeButton_->setToolTip(tr("Save the graph and put a logic_graph entity that runs it into the level"));
    dockButton_ = button(tr("Dock"), [this] { if (setDocked) setDocked(!(isDocked && isDocked())); });
    dockButton_->setObjectName(QStringLiteral("dockButton"));
    dockButton_->setToolTip(tr("Move the graph editor between its own window and the dock area of the main window"));
    button(tr("Group"), [this] { groupSelection(); })->setToolTip(tr("Collapse the selected nodes into one Subgraph node"));
    button(tr("Ungroup"), [this] { ungroupSelection(); })->setToolTip(tr("Expand the selected Subgraph node"));
    snapAction_ = new QAction(tr("Snap"), this);
    snapAction_->setCheckable(true);
    snapAction_->setChecked(snapEnabled_);
    snapAction_->setToolTip(tr("Snap nodes to the grid (hold Alt while dragging for a free position)"));
    connect(snapAction_, &QAction::toggled, this, [this](bool on) {
        snapEnabled_ = on;
        if (scene_) scene_->snapEnabled = on;
        if (rememberSnap) rememberSnap(on);
    });
    {
        auto* b = new QToolButton(this);
        b->setDefaultAction(snapAction_);
        b->setToolTip(snapAction_->toolTip());
        bar->addWidget(b);
    }
    chip_ = new QPushButton(this);
    chip_->setFlat(true);
    chip_->setCursor(Qt::PointingHandCursor);
    chip_->setToolTip(tr("What the compiler says about this graph. Click to see the messages."));
    connect(chip_, &QPushButton::clicked, this, [this] { diagList_->setVisible(true); diagList_->setFocus(); });
    bar->addWidget(chip_);
    status_ = new QLabel(this);
    bar->addWidget(status_, 1);
    root->addLayout(bar);

    auto* split = new QSplitter(Qt::Horizontal, this);
    auto* left = new QWidget(split);
    auto* leftLay = new QVBoxLayout(left);
    leftLay->setContentsMargins(0, 0, 0, 0);
    leftLay->setSpacing(2);
    {   // variables, as in Unreal's My Blueprint: + to add, double-click to rename, drag onto the canvas for a Get or Set, right-click for the rest
        auto* head = new QHBoxLayout;
        auto* title = new QLabel(tr("<b>Variables</b>"), left);
        auto* plus = new QToolButton(left);
        plus->setText(QStringLiteral("+"));
        plus->setToolTip(tr("New variable"));
        head->addWidget(title);
        head->addStretch(1);
        head->addWidget(plus);
        leftLay->addLayout(head);
        varList_ = new VarListWidget(left);
        varList_->setMaximumHeight(130);
        varList_->setContextMenuPolicy(Qt::CustomContextMenu);
        varList_->setToolTip(tr("Double-click to rename. Drag onto the graph: Ctrl for Get, Alt for Set. Right-click for type and more."));
        leftLay->addWidget(varList_);
        connect(plus, &QToolButton::clicked, this, [this] {
            addVariable();
            if (QListWidgetItem* it = varList_->item(varList_->count() - 1)) { varList_->setCurrentItem(it); varList_->editItem(it); }
        });
        connect(varList_, &QListWidget::itemChanged, this, [this](QListWidgetItem* it) { varListRenamed(it); });
        connect(varList_, &QListWidget::customContextMenuRequested, this, [this](const QPoint& p) { varListMenu(p); });
    }
    palette_ = new PaletteWidget(left);
    leftLay->addWidget(palette_, 1);
    left->setMinimumWidth(160);
    {   // canvas: the editor's neutral dark grey (between darkTokens bg1 and bg2), lighter fine grid, darker coarse grid; nodes are darker than the ground
        QtNodes::GraphicsViewStyle gv;
        gv.BackgroundColor = QColor(37, 38, 41);
        gv.FineGridColor = QColor(43, 44, 48);
        gv.CoarseGridColor = QColor(25, 26, 29);
        QtNodes::StyleCollection::setGraphicsViewStyle(gv);
    }
    view_ = new QtNodes::GraphicsView(split);
    view_->setGridSteps(look::kGrid, 8.0 * look::kGrid);   // the grid a node snaps to
    new GraphMiniMap(view_);
    hint_ = new QLabel(view_);
    hint_->setAttribute(Qt::WA_TransparentForMouseEvents);
    hint_->setWordWrap(true);
    hint_->setStyleSheet(QStringLiteral("QLabel { color: rgba(220,220,220,150); background: transparent; padding: 6px; }"));
    hint_->move(0, 0);
    tabs_ = new QTabWidget(split);
    tabs_->setMinimumWidth(240);

    propsHost_ = new QWidget(tabs_);
    propsForm_ = new QFormLayout(propsHost_);
    tabs_->addTab(propsHost_, tr("Node"));

    auto* varHost = new QWidget(tabs_);
    auto* varLay = new QVBoxLayout(varHost);
    varTable_ = new QTableWidget(0, 4, varHost);
    varTable_->setHorizontalHeaderLabels({tr("Name"), tr("Type"), tr("Default"), tr("Expose")});
    varTable_->horizontalHeader()->setStretchLastSection(true);
    varTable_->verticalHeader()->hide();
    auto* varBtns = new QHBoxLayout;
    auto* add = new QPushButton(tr("Add"), varHost);
    auto* rem = new QPushButton(tr("Remove"), varHost);
    varBtns->addWidget(add);
    varBtns->addWidget(rem);
    varBtns->addStretch(1);
    varLay->addWidget(varTable_, 1);
    varLay->addLayout(varBtns);
    tabs_->addTab(varHost, tr("Variables"));
    connect(add, &QPushButton::clicked, this, [this] { addVariable(); });
    connect(rem, &QPushButton::clicked, this, [this] { removeVariable(); });
    connect(varTable_, &QTableWidget::cellChanged, this, [this](int r, int c) { variableEdited(r, c); });

    auto* srcHost = new QWidget(tabs_);
    auto* srcLay = new QVBoxLayout(srcHost);
    source_ = new QPlainTextEdit(srcHost);
    source_->setReadOnly(true);
    source_->setLineWrapMode(QPlainTextEdit::NoWrap);
    QFont mono(QStringLiteral("Consolas"));
    mono.setStyleHint(QFont::Monospace);
    source_->setFont(mono);
    diagList_ = new QListWidget(this);   // Compiler Results: a strip under the canvas, there only while there is something to say
    diagList_->setMaximumHeight(110);
    diagList_->hide();
    srcLay->addWidget(source_, 1);
    tabs_->addTab(srcHost, tr("Source"));
    connect(source_, &QPlainTextEdit::cursorPositionChanged, this, [this] {
        if (busy_) return;
        const std::string g = gen_.NodeAtLine(static_cast<uint32_t>(source_->textCursor().blockNumber() + 1));
        if (!g.empty()) { busy_ = true; selectNode(QString::fromStdString(g)); busy_ = false; }
    });
    connect(diagList_, &QListWidget::itemActivated, this, [this](QListWidgetItem* it) {
        const QString fixNode = it->data(Qt::UserRole + 1).toString();
        if (!fixNode.isEmpty()) { promoteToVariable(fixNode, it->data(Qt::UserRole + 2).toString()); return; }
        const QString g = it->data(Qt::UserRole).toString();
        if (!g.isEmpty()) selectNode(g);
    });

    // a node chosen in the palette lands at the middle of the view, nudged away from any node already there
    connect(palette_, &PaletteWidget::chosen, this, [this](const rgraph::PaletteEntry& e) { addNodeUndoable(e); });
    split->addWidget(left);
    auto* mid = new QWidget(split);   // the canvas with the messages strip under it
    auto* midLay = new QVBoxLayout(mid);
    midLay->setContentsMargins(0, 0, 0, 0);
    midLay->setSpacing(2);
    midLay->addWidget(view_, 1);
    midLay->addWidget(diagList_);
    split->addWidget(mid);
    split->addWidget(tabs_);
    split->setStretchFactor(1, 1);
    split->setSizes({200, 700, 320});
    root->addWidget(split, 1);

    regenTimer_ = new QTimer(this);
    regenTimer_->setSingleShot(true);
    regenTimer_->setInterval(120);
    connect(regenTimer_, &QTimer::timeout, this, [this] { regenerateNow(); });
    // the game rewrites GameData/script_api.json when its API changed: picked up while the panel is open
    apiTimer_ = new QTimer(this);
    apiTimer_->setInterval(2000);
    connect(apiTimer_, &QTimer::timeout, this, [this] { if (isVisible()) { refreshApi(); pollRunFiles(); } });
    apiTimer_->start();
    autosaveTimer_ = new QTimer(this);
    autosaveTimer_->setSingleShot(true);
    autosaveTimer_->setInterval(800);
    connect(autosaveTimer_, &QTimer::timeout, this, [this] {
        if (!isLevelGraph() || !dirty_) return;
        QString err;
        if (!saveFile(path_, &err)) { status_->setText(tr("Could not save the level graph: %1").arg(err)); return; }
        publishScript(gameRoot(), &err);   // the game runs scripts/levels/<map>.g.rscript by itself
    });
}

void GraphPanel::rebuildScene() {
    scene_.reset();
    model_.reset();
    model_ = std::make_unique<RGraphModel>(*doc_, lib_);
    scene_ = std::make_unique<GraphScene>(*model_);
    scene_->paletteSource = [this] { return fullPalette(); };
    scene_->openCategory = [this] { QString c; fullPalette(&c); return c; };
    scene_->onChosen = [this](const rgraph::PaletteEntry& e, QPointF pos) { placeEntry(e, pos); };
    scene_->pinMenu = [this](QtNodes::NodeId n, QtNodes::PortType t, QtNodes::PortIndex i) { return pinMenu(n, t, i); };
    scene_->extendNodeMenu = [this](QMenu* m, QtNodes::NodeId n) {
        addPinActions(m, n);
        addAlignActions(m);
        m->addSeparator();
        connect(m->addAction(tr("Straighten")), &QAction::triggered, this, [this] { straightenSelection(); });
    };
    scene_->extendSceneMenu = [this](QMenu* m) {
        m->addSeparator();
        connect(m->addAction(tr("Snap all to grid")), &QAction::triggered, this, [this] { snapAllToGrid(); });
    };
    scene_->snapEnabled = snapEnabled_;
    view_->setScene(scene_.get());
    view_->viewport()->installEventFilter(this);   // clicks on the constants of nodes (editConstantAt)
    view_->installEventFilter(this);   // Home, F, C and the held B, D, S keys
    view_->viewport()->setAcceptDrops(true);   // an entity dragged from the Outliner
    connect(scene_.get(), &QtNodes::BasicGraphicsScene::connectionDroppedOnEmpty, this, &GraphPanel::offerNodesFor);
    connect(scene_.get(), &QtNodes::BasicGraphicsScene::connectionDoubleClicked, this, [this](QtNodes::ConnectionId c) { insertReroute(c, view_->mapToScene(view_->viewport()->mapFromGlobal(QCursor::pos()))); });
    const auto touch = [this] { if (!busy_) markDirty(); };
    connect(model_.get(), &QtNodes::AbstractGraphModel::nodeCreated, this, touch);
    connect(model_.get(), &QtNodes::AbstractGraphModel::nodeDeleted, this, touch);
    connect(model_.get(), &QtNodes::AbstractGraphModel::connectionCreated, this, touch);
    connect(model_.get(), &QtNodes::AbstractGraphModel::connectionDeleted, this, touch);
    connect(model_.get(), &QtNodes::AbstractGraphModel::nodePositionUpdated, this, [this] { if (!busy_) { dirty_ = true; if (isLevelGraph()) autosaveTimer_->start(); Q_EMIT changed(); } });
    connect(scene_.get(), &QGraphicsScene::selectionChanged, this, [this] { onSelectionChanged(); });
    connect(scene_.get(), &QtNodes::BasicGraphicsScene::nodeDoubleClicked, this, [this](QtNodes::NodeId id) {
        const rgraph::Node* n = model_->nodeOf(id);
        if (n && n->kind == "util.comment") {   // a comment is edited where it is, like Unreal's
            bool ok = false;
            const QString text = QInputDialog::getMultiLineText(this, tr("Comment"), tr("Text"), QString::fromStdString(n->Prop("text")), &ok);
            if (ok) setConstant(n->guid, "text", text.toStdString());
            return;
        }
        tabs_->setCurrentIndex(0);
    });
}

void GraphPanel::newGraph() {
    doc_ = std::make_unique<rgraph::Document>();
    doc_->id = newGraphId().toStdString();
    doc_->name = "Untitled";
    doc_->includes = {};
    path_.clear();
    resetRunState();
    rebuildScene();
    // a new graph starts with an On Start node, the usual entry
    for (const rgraph::PaletteEntry& e : lib_.Palette(*doc_)) if (e.kind == "event.start") { model_->addPaletteNode(e, QPointF(0, 0)); break; }
    refreshPalette();
    refreshVariables();
    refreshProperties();
    setClean();
    regenerateNow();
}

void GraphPanel::setClean() {
    dirty_ = false;
    Q_EMIT changed();   // the window title follows the clean state as well as the dirty one (GB.1)
}

// Messages that belong to the graph that was open before: run-time faults, the execution trace and missing-entity faults (GB.2).
void GraphPanel::resetRunState() {
    faults_.clear();
    trace_.clear();
    entityFaults_.clear();
    faultsStamp_ = -1;
    traceStamp_ = -1;
}

void GraphPanel::refreshPalette() {
    QString open;
    auto all = fullPalette(&open);
    palette_->setEntries(std::move(all), open);
}

void GraphPanel::markDirty() {
    dirty_ = true;
    regenTimer_->start();
    if (isLevelGraph()) autosaveTimer_->start();
    Q_EMIT changed();
}

void GraphPanel::regenerateNow() {
    regenTimer_->stop();
    gen_ = rgraph::Generate(*doc_, lib_);
    source_->setPlainText(QString::fromStdString(gen_.source));
    diagList_->clear();
    std::vector<rgraph::Diagnostic> shown = gen_.diagnostics;
    bool apiUnknown = false;
    if (!lib_.HasGameApi()) {
        const auto unchecked = [](const rgraph::Diagnostic& d) { return d.message.rfind("the game has no function", 0) == 0; };
        apiUnknown = std::any_of(shown.begin(), shown.end(), unchecked);
        std::erase_if(shown, unchecked);
        if (apiUnknown) {
            rgraph::Diagnostic d;
            d.severity = rgraph::Diagnostic::Severity::Warning;
            d.message = "the game's API is not loaded: calls of the game cannot be checked or compiled (right-click the canvas: Find the game's API)";
            shown.push_back(d);
        }
    }
    shown.insert(shown.end(), faults_.begin(), faults_.end());
    shown.insert(shown.end(), entityFaults_.begin(), entityFaults_.end());
    for (const rgraph::Diagnostic& d : shown) {
        const bool err = d.severity == rgraph::Diagnostic::Severity::Error;
        QString where;
        if (const rgraph::Node* n = doc_->FindNode(d.nodeGuid)) where = QString::fromStdString(n->title.empty() ? n->symbol : n->title) + QStringLiteral(": ");
        auto* it = new QListWidgetItem((err ? QStringLiteral("error: ") : QStringLiteral("warning: ")) + where + QString::fromStdString(d.message), diagList_);
        it->setData(Qt::UserRole, QString::fromStdString(d.nodeGuid));
        if (!d.fixNode.empty()) {
            it->setData(Qt::UserRole + 1, QString::fromStdString(d.fixNode));
            it->setData(Qt::UserRole + 2, QString::fromStdString(d.fixPin));
        }
        it->setForeground(err ? QColor(220, 90, 90) : QColor(210, 170, 60));
    }
    for (const auto& kv : trace_) {   // execution trace: one grey-green line per node that ran (not a diagnostic: no badge)
        const rgraph::Node* n = doc_->FindNode(kv.first);
        if (!n) continue;
        auto* it = new QListWidgetItem(tr("ran %1x: %2").arg(kv.second).arg(QString::fromStdString(n->title.empty() ? n->symbol : n->title)), diagList_);
        it->setData(Qt::UserRole, QString::fromStdString(kv.first));
        it->setForeground(QColor(110, 190, 140));
    }
    diagList_->setVisible(diagList_->count() > 0);
    status_->setText(QStringLiteral("%1%2")
                         .arg(isLevelGraph() ? tr("Level graph of %1").arg(levelName()) : path_.isEmpty() ? tr("(unsaved)") : QFileInfo(path_).fileName(), dirty_ && !isLevelGraph() ? QStringLiteral(" *") : QString()));
    busy_ = true;
    model_->setDiagnostics(shown);
    busy_ = false;
    tabs_->setTabText(2, gen_.ok ? tr("Source") : tr("Source (!)"));
    if (chip_) {
        int errs = 0, warns = 0;
        for (const rgraph::Diagnostic& d : shown) (d.severity == rgraph::Diagnostic::Severity::Error ? errs : warns)++;
        const bool bad = errs > 0 || (!gen_.ok && !apiUnknown);
        const int e1 = std::max(errs, 1);
        chip_->setText(bad ? (e1 == 1 ? tr("1 error") : tr("%1 errors").arg(e1)) : warns ? (warns == 1 ? tr("1 warning") : tr("%1 warnings").arg(warns)) : tr("Compiled"));
        chip_->setStyleSheet(QStringLiteral("QPushButton { color: %1; font-weight: bold; border: none; padding: 2px 8px; }").arg(bad ? QStringLiteral("#e85a50") : warns ? QStringLiteral("#e0a838") : QStringLiteral("#58c07a")));
    }
    if (hint_) { hint_->setText(hintText()); hint_->setFixedWidth(std::max(200, view_->viewport()->width() - 160)); hint_->adjustSize(); }
}

QStringList GraphPanel::diagnosticTexts() const {
    QStringList out;
    for (int i = 0; i < diagList_->count(); ++i) out << diagList_->item(i)->text();
    return out;
}

int GraphPanel::diagnosticCount() const { return static_cast<int>(gen_.diagnostics.size()); }
QString GraphPanel::sourceText() const { return QString::fromStdString(gen_.source); }
QString GraphPanel::statusChipText() const { return chip_ ? chip_->text() : QString(); }

std::vector<std::string> GraphPanel::selectedGuids() const {
    std::vector<std::string> r;
    if (!scene_) return r;
    for (QGraphicsItem* it : scene_->selectedItems())
        if (auto* n = qgraphicsitem_cast<QtNodes::NodeGraphicsObject*>(it)) r.push_back(model_->guidOf(n->nodeId()));
    return r;
}

bool GraphPanel::groupSelection() {
    const auto sel = selectedGuids();
    if (sel.empty()) return false;
    busy_ = true;
    const QtNodes::NodeId id = model_->collapse(sel);
    busy_ = false;
    if (id == QtNodes::InvalidNodeId) return false;
    markDirty();
    selectNode(QString::fromStdString(model_->guidOf(id)));
    return true;
}

bool GraphPanel::ungroupSelection() {
    bool any = false;
    for (const std::string& g : selectedGuids()) {
        const rgraph::Node* n = doc_->FindNode(g);
        if (!n || n->kind != "util.subgraph") continue;
        busy_ = true;
        model_->deleteNode(model_->idOf(g));
        busy_ = false;
        any = true;
    }
    if (any) markDirty();
    return any;
}

std::string GraphPanel::selectedGuid() const {
    if (!scene_) return {};
    for (QGraphicsItem* it : scene_->selectedItems())
        if (auto* n = qgraphicsitem_cast<QtNodes::NodeGraphicsObject*>(it)) return model_->guidOf(n->nodeId());
    return {};
}

void GraphPanel::selectNode(const QString& guid) {
    const QtNodes::NodeId id = model_->idOf(guid.toStdString());
    if (id == QtNodes::InvalidNodeId) return;
    if (auto* go = scene_->nodeGraphicsObject(id)) {
        scene_->clearSelection();
        go->setSelected(true);
        view_->centerOn(go);
    }
}

void GraphPanel::onSelectionChanged() {
    if (busy_) return;
    busy_ = true;
    refreshProperties();
    highlightSource(selectedGuid());
    busy_ = false;
}

void GraphPanel::highlightSource(const std::string& guid) {
    QList<QTextEdit::ExtraSelection> sel;
    if (!guid.empty()) {
        for (uint32_t line : gen_.LinesOfNode(guid)) {
            QTextEdit::ExtraSelection s;
            s.format.setBackground(QColor(70, 90, 140, 120));
            s.format.setProperty(QTextFormat::FullWidthSelection, true);
            s.cursor = QTextCursor(source_->document()->findBlockByNumber(static_cast<int>(line) - 1));
            sel.push_back(s);
        }
    }
    source_->setExtraSelections(sel);
}

void GraphPanel::refreshProperties() {
    while (propsForm_->rowCount() > 0) propsForm_->removeRow(0);
    const std::string guid = selectedGuid();
    rgraph::Node* n = guid.empty() ? nullptr : doc_->FindNode(guid);
    if (!n) { propsForm_->addRow(new QLabel(tr("Select a node."), propsHost_)); return; }

    auto* title = new QLineEdit(QString::fromStdString(n->title), propsHost_);
    connect(title, &QLineEdit::editingFinished, this, [this, guid, title] {
        const std::string t = title->text().toStdString();
        editNode(guid, tr("Rename node"), [t](rgraph::Node& x) { x.title = t; });
    });
    propsForm_->addRow(tr("Title"), title);
    propsForm_->addRow(tr("Code name"), new QLabel(QString::fromStdString(n->symbol), propsHost_));
    propsForm_->addRow(tr("Kind"), new QLabel(QString::fromStdString(n->kind), propsHost_));

    const auto setProp = [this, guid](const std::string& key, const std::string& value, bool) {
        editNode(guid, tr("Change %1").arg(QString::fromStdString(key)), [key, value](rgraph::Node& x) { x.props[key] = value; });
    };
    if (n->kind == "flow.sequence" || n->kind == "flow.switch" || (n->kind == "flow.parallel" && n->Prop("mode") != "branch")) {
        auto* sp = new QSpinBox(propsHost_);
        sp->setRange(1, 16);
        sp->setValue(std::atoi(n->Prop("count", "2").c_str()));
        connect(sp, &QSpinBox::editingFinished, this, [setProp, sp] { setProp("count", std::to_string(sp->value()), true); });
        propsForm_->addRow(tr(n->kind == "flow.switch" ? "Cases" : "Outputs"), sp);
    }
    if (n->kind == "flow.switch") {
        const int count = std::max(1, std::min(16, std::atoi(n->Prop("count", "2").c_str())));
        for (int i = 0; i < count; ++i) {
            const std::string key = "case" + std::to_string(i);
            auto* le = new QLineEdit(QString::fromStdString(n->Prop(key)), propsHost_);
            connect(le, &QLineEdit::editingFinished, this, [setProp, le, key] { setProp(key, le->text().toStdString(), false); });
            propsForm_->addRow(tr("Case %1").arg(i), le);
        }
    }
    if (n->kind.rfind("lit.", 0) == 0) {
        auto* le = new QLineEdit(QString::fromStdString(n->Prop("value")), propsHost_);
        connect(le, &QLineEdit::editingFinished, this, [setProp, le] { setProp("value", le->text().toStdString(), false); });
        propsForm_->addRow(tr("Value"), le);
    }
    if (n->kind == "entity.ref") {
        // The level id is all a user has to give: the class and the title come from the entity itself (the level editor's lookup).
        auto* id = new QLineEdit(QString::fromStdString(n->Prop("id")), propsHost_);
        auto* cls = new QLineEdit(QString::fromStdString(n->Prop("class", "Entity")), propsHost_);
        cls->setToolTip(tr("Filled in from the entity; edit only to use a different script class"));
        connect(id, &QLineEdit::editingFinished, this, [this, guid, id] {
            EntityInfo info;
            const QString v = id->text().trimmed();
            if (findEntity && findEntity(v, info)) { applyEntityInfo(QString::fromStdString(guid), info); refreshProperties(); }
            else if (const rgraph::Node* x = doc_->FindNode(guid)) {   // unknown here (no level open, or a typo): keep the id as typed
                if (x->Prop("id") != v.toStdString()) { doc_->FindNode(guid)->props["id"] = v.toStdString(); markDirty(); }
                status_->setText(tr("No entity with level id %1 in the open level.").arg(v));
            }
        });
        propsForm_->addRow(tr("Level id"), id);
        connect(cls, &QLineEdit::editingFinished, this, [setProp, cls] { setProp("class", cls->text().trimmed().toStdString(), true); });
        propsForm_->addRow(tr("Class"), cls);
        auto* pick = new QPushButton(tr("Use selected entity"), propsHost_);
        pick->setEnabled(static_cast<bool>(pickEntity));
        connect(pick, &QPushButton::clicked, this, [this, guid] {
            EntityInfo info;
            if (pickEntity && pickEntity(info)) { applyEntityInfo(QString::fromStdString(guid), info); refreshProperties(); }
            else status_->setText(tr("Select one entity in the 3D view first."));
        });
        propsForm_->addRow(pick);
    }
    if (n->kind == "event.context") {   // which Subscribe node's stored values this reads
        auto* pick = new QComboBox(propsHost_);
        pick->addItem(tr("(none)"), QString());
        for (const rgraph::Node& m : doc_->nodes)
            if (m.kind == "event.subscribe") pick->addItem(QString::fromStdString(m.symbol + " (" + m.Prop("event", "Event") + ")"), QString::fromStdString(m.guid));
        const int cur = pick->findData(QString::fromStdString(n->Prop("sub")));
        pick->setCurrentIndex(cur < 0 ? 0 : cur);
        connect(pick, &QComboBox::activated, this, [setProp, pick] { setProp("sub", pick->currentData().toString().toStdString(), true); });
        propsForm_->addRow(tr("Subscribe node"), pick);
    }
    {   // text properties of the event, call, loop and utility nodes
        struct Field { const char* key; const char* label; bool pins; };
        std::vector<Field> fields;
        const std::string& k = n->kind;
        if (k == "event.custom") fields = {{"params", "Parameters (name:type; ...)", true}, {"returns", "Returns (type, empty = none)", true}};
        else if (k == "event.subscribe") fields = {{"class", "Class", true}, {"event", "Event", false}, {"handler", "Handler (Custom Event name)", false}, {"context", "Context values (name:type; ...)", true}};
        else if (k == "event.context") fields = {{"name", "Value name", true}};
        else if (k == "event.wait") fields = {{"class", "Class", true}, {"event", "Event", true}};
        else if (k == "flow.call") fields = {{"target", "Custom Event name", true}};
        else if (k == "flow.forEach") fields = {{"elem", "Element type", true}};
        else if (k == "flow.return") fields = {{"type", "Type (void, int32, ...)", true}};
        else if (k == "util.reroute") fields = {{"type", "Type (exec, int32, ...)", true}};
        else if (k == "util.comment") fields = {{"text", "Text", false}, {"w", "Width", false}, {"h", "Height", false}};
        for (const Field& f : fields) {
            auto* le = new QLineEdit(QString::fromStdString(n->Prop(f.key)), propsHost_);
            const std::string key = f.key;
            const bool pins = f.pins;
            connect(le, &QLineEdit::editingFinished, this, [setProp, le, key, pins] { setProp(key, le->text().trimmed().toStdString(), pins); });
            if ((k == "event.subscribe" || k == "event.wait") && (key == "event" || key == "class")) {   // suggestions from the loaded engine API
                QStringList words;
                const std::string cls = n->Prop("class", "Entity");
                for (const rgraph::EventSig& e : lib_.Events()) {
                    const QString w = QString::fromStdString(key == "event" ? e.name : e.cls);
                    if ((key == "class" || e.cls == cls) && !words.contains(w)) words << w;
                }
                if (!words.isEmpty()) {
                    auto* comp = new QCompleter(words, le);
                    comp->setCaseSensitivity(Qt::CaseInsensitive);
                    comp->setCompletionMode(QCompleter::UnfilteredPopupCompletion);
                    le->setCompleter(comp);
                    le->setPlaceholderText(tr("type or pick: %1").arg(words.join(QStringLiteral(", "))));
                }
            }
            propsForm_->addRow(tr(f.label), le);
        }
    }
    if (n->kind == "event.custom" || n->kind == "event.start") {   // re-entry policy (design 7.5)
        auto* re = new QComboBox(propsHost_);
        const std::pair<const char*, const char*> opts[] = {{"concurrent", "Run each firing independently"}, {"ignore", "Ignore while running"}, {"queue", "Queue (one after another)"}, {"restart", "Restart (cancel the running one)"}};
        for (const auto& o : opts) re->addItem(tr(o.second), QString::fromLatin1(o.first));
        const int at = re->findData(QString::fromStdString(n->Prop("reentry", "concurrent")));
        re->setCurrentIndex(at < 0 ? 0 : at);
        connect(re, &QComboBox::activated, this, [setProp, re] { setProp("reentry", re->currentData().toString().toStdString(), false); });
        propsForm_->addRow(tr("When fired again"), re);
    }
    // constants for the inputs nobody is wired to
    for (const rgraph::PinInfo& p : lib_.PinsOf(*n, *doc_)) {
        if (!p.input || p.IsExec()) continue;
        const bool wired = std::any_of(doc_->wires.begin(), doc_->wires.end(), [&](const rgraph::Wire& w) { return w.toNode == guid && w.toPin == p.name; });
        if (wired) continue;
        auto* le = new QLineEdit(QString::fromStdString(n->Prop(p.name, p.defaultText)), propsHost_);
        le->setPlaceholderText(QString::fromStdString(p.type));
        const std::string pin = p.name;
        connect(le, &QLineEdit::editingFinished, this, [setProp, le, pin] { setProp(pin, le->text().toStdString(), false); });
        propsForm_->addRow(QString::fromStdString(p.name) + QStringLiteral(" (") + QString::fromStdString(p.type) + QStringLiteral(")"), le);
    }
}

// ---- variables ---------------------------------------------------------------------------------------------------------------------------

void GraphPanel::refreshVariables() {
    const bool was = busy_;
    busy_ = true;
    if (varList_) {
        const QSignalBlocker block(varList_);
        varList_->clear();
        for (const rgraph::Variable& v : doc_->variables) {
            auto* it = new QListWidgetItem(QString::fromStdString(v.symbol), varList_);
            it->setData(Qt::UserRole, QString::fromStdString(v.symbol));
            it->setFlags(it->flags() | Qt::ItemIsEditable | Qt::ItemIsDragEnabled);
            QPixmap swatch(12, 12);
            swatch.fill(look::typeColor(QString::fromStdString(v.type)));
            it->setIcon(QIcon(swatch));
            it->setToolTip(QStringLiteral("%1 = %2%3").arg(QString::fromStdString(v.type), QString::fromStdString(v.defaultText.empty() ? std::string("0") : v.defaultText), v.expose ? tr("  (exposed)") : QString()));
        }
    }
    varTable_->setRowCount(0);
    for (const rgraph::Variable& v : doc_->variables) {
        const int r = varTable_->rowCount();
        varTable_->insertRow(r);
        varTable_->setItem(r, 0, new QTableWidgetItem(QString::fromStdString(v.symbol)));
        auto* type = new QComboBox(varTable_);
        for (const char* t : kTypes) type->addItem(QString::fromLatin1(t));
        type->setEditable(true);
        type->setCurrentText(QString::fromStdString(v.type));
        connect(type, &QComboBox::currentTextChanged, this, [this, r] { variableEdited(r, 1); });
        varTable_->setCellWidget(r, 1, type);
        varTable_->setItem(r, 2, new QTableWidgetItem(QString::fromStdString(v.defaultText)));
        auto* cb = new QCheckBox(varTable_);
        cb->setChecked(v.expose);
        connect(cb, &QCheckBox::toggled, this, [this, r] { variableEdited(r, 3); });
        varTable_->setCellWidget(r, 3, cb);
    }
    busy_ = was;
}

GraphPanel::VarSnapshot GraphPanel::variableSnapshot() const {
    VarSnapshot s;
    s.vars = doc_->variables;
    for (const rgraph::Node& n : doc_->nodes)
        if (n.kind == "var.get" || n.kind == "var.set") s.nodes.push_back({n.guid, n.Prop("var"), n.title});
    return s;
}

void GraphPanel::applyVariableSnapshot(const VarSnapshot& s) {
    doc_->variables = s.vars;
    for (const auto& n : s.nodes)
        if (rgraph::Node* x = doc_->FindNode(n[0])) { x->props["var"] = n[1]; x->title = n[2]; }
    busy_ = true;
    model_->variablesChanged();
    busy_ = false;
    refreshVariables();
    refreshPalette();
    markDirty();
}

void GraphPanel::pushVariableEdit(const VarSnapshot& before) {
    scene_->undoStack().push(new SetVariablesCommand(this, before, variableSnapshot(), tr("Edit variable")));
}

void GraphPanel::addVariable() {
    const VarSnapshot before = variableSnapshot();
    rgraph::Variable v;
    int i = static_cast<int>(doc_->variables.size()) + 1;
    do { v.symbol = "Variable" + std::to_string(i++); } while (doc_->FindVariable(v.symbol));
    v.type = "int32";
    v.defaultText = "0";
    doc_->variables.push_back(v);
    refreshVariables();
    refreshPalette();
    markDirty();
    pushVariableEdit(before);
}

QString GraphPanel::promoteToVariable(const QString& guid, const QString& pin) {
    const std::string sym = rgraph::PromoteToVariable(*doc_, lib_, guid.toStdString(), pin.toStdString());
    if (sym.empty()) return {};
    busy_ = true;
    model_->reset();   // the scene is rebuilt from the document
    scene_->undoStack().clear();   // the rebuilt scene may number its nodes anew: older steps would point at other nodes
    busy_ = false;
    refreshVariables();
    refreshPalette();
    markDirty();
    regenerateNow();
    return QString::fromStdString(sym);
}

QString GraphPanel::promoteInputToVariable(QtNodes::NodeId id, QtNodes::PortIndex index) {
    const rgraph::Node* node = model_->nodeOf(id);
    const auto pins = model_->pinsOf(id, true);
    if (!node || index >= pins.size() || pins[index].IsExec()) return {};
    const rgraph::PinInfo pin = pins[index];
    const std::string guid = node->guid;
    rgraph::Variable v;
    int i = static_cast<int>(doc_->variables.size()) + 1;
    do { v.symbol = "Variable" + std::to_string(i++); } while (doc_->FindVariable(v.symbol));
    v.type = pin.type;
    v.defaultText = !node->Prop(pin.name).empty() ? node->Prop(pin.name) : pin.defaultText;
    const QPointF at = model_->nodeData(id, QtNodes::NodeRole::Position).toPointF() - QPointF(190, 0);
    doc_->variables.push_back(v);
    refreshVariables();
    refreshPalette();
    rgraph::PaletteEntry get;
    for (const rgraph::PaletteEntry& e : lib_.Palette(*doc_)) if (e.kind == "var.get" && e.props.count("var") && e.props.at("var") == v.symbol) get = e;
    if (get.kind.empty()) return {};
    scene_->undoStack().beginMacro(tr("Promote to variable"));
    const size_t before = doc_->nodes.size();
    scene_->addEntry(get, at);
    if (doc_->nodes.size() == before + 1) {
        const rgraph::Node fresh = doc_->nodes.back();
        for (const rgraph::PinInfo& p : lib_.PinsOf(fresh, *doc_))
            if (!p.input && !p.IsExec()) { connectPins(QString::fromStdString(fresh.guid), QString::fromStdString(p.name), QString::fromStdString(guid), QString::fromStdString(pin.name)); break; }
    }
    scene_->undoStack().endMacro();
    return QString::fromStdString(v.symbol);
}

QMenu* GraphPanel::pinMenu(QtNodes::NodeId id, QtNodes::PortType type, QtNodes::PortIndex index) {
    const bool input = type == QtNodes::PortType::In;
    const rgraph::Node* node = model_->nodeOf(id);
    const auto pins = model_->pinsOf(id, input);
    if (!node || index >= pins.size()) return nullptr;
    const rgraph::PinInfo pin = pins[index];
    const std::string guid = node->guid;
    const auto wires = model_->connections(id, type, index);
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addSection(QString::fromStdString(rgraph::PrettyName(pin.name)));
    const auto breakWires = [this](std::vector<QtNodes::ConnectionId> w, const QString& text) {
        scene_->undoStack().beginMacro(text);
        for (const QtNodes::ConnectionId& c : w) scene_->undoStack().push(new QtNodes::DisconnectCommand(scene_.get(), c));
        scene_->undoStack().endMacro();
    };
    const std::vector<QtNodes::ConnectionId> all(wires.begin(), wires.end());
    QAction* breakAll = menu->addAction(all.size() > 1 ? tr("Break all %1 links").arg(all.size()) : tr("Break link"));
    breakAll->setEnabled(!all.empty());
    connect(breakAll, &QAction::triggered, this, [breakWires, all] { breakWires(all, QObject::tr("Break links")); });
    if (all.size() > 1) {
        for (const QtNodes::ConnectionId& c : all) {
            const QtNodes::NodeId other = input ? c.outNodeId : c.inNodeId;
            const QtNodes::PortIndex op = input ? c.outPortIndex : c.inPortIndex;
            const auto opins = model_->pinsOf(other, !input);
            const rgraph::Node* on = model_->nodeOf(other);
            const QString target = QStringLiteral("%1 > %2").arg(on ? QString::fromStdString(on->title) : QString(), op < opins.size() ? QString::fromStdString(rgraph::PrettyName(opins[op].name)) : QString());
            connect(menu->addAction(tr("Break link to %1").arg(target)), &QAction::triggered, this, [breakWires, c] { breakWires({c}, QObject::tr("Break link")); });
        }
    }
    if (!pin.IsExec()) {
        menu->addSeparator();
        if (input) {
            connect(menu->addAction(tr("Promote to variable")), &QAction::triggered, this, [this, id, index] { promoteInputToVariable(id, index); });
            QAction* reset = menu->addAction(tr("Reset to default value"));
            reset->setEnabled(!node->Prop(pin.name).empty());
            connect(reset, &QAction::triggered, this, [this, guid, pin] { setConstant(guid, pin.name, std::string()); });
        } else {
            connect(menu->addAction(tr("Promote to variable")), &QAction::triggered, this, [this, guid, pin] { promoteToVariable(QString::fromStdString(guid), QString::fromStdString(pin.name)); });
        }
    }
    addPinActions(menu, id);
    return menu;
}

void GraphPanel::addPinActions(QMenu* menu, QtNodes::NodeId id) {
    const rgraph::Node* n = model_->nodeOf(id);
    if (!n) return;
    if (n->kind == "event.custom") {
        menu->addSeparator();
        const std::string g = n->guid;
        connect(menu->addAction(tr("Add parameter")), &QAction::triggered, this, [this, g] { addEventParameter(g); });
        QAction* rem = menu->addAction(tr("Remove last parameter"));
        rem->setEnabled(!rgraph::ParseParams(n->Prop("params")).empty());
        connect(rem, &QAction::triggered, this, [this, g] { removeEventParameter(g); });
        return;
    }
    const bool counted = n->kind == "flow.sequence" || n->kind == "flow.switch" || (n->kind == "flow.parallel" && n->Prop("mode") != "branch");
    if (!counted) return;
    const std::string guid = n->guid;
    const int count = std::max(1, std::min(16, std::atoi(n->Prop("count", "2").c_str())));
    menu->addSeparator();
    QAction* add = menu->addAction(n->kind == "flow.switch" ? tr("Add case") : tr("Add pin"));
    add->setEnabled(count < 16);
    connect(add, &QAction::triggered, this, [this, guid, count] { setCount(guid, count + 1); });
    QAction* rem = menu->addAction(tr("Remove last pin"));
    rem->setEnabled(count > 1);
    connect(rem, &QAction::triggered, this, [this, guid, count] { setCount(guid, count - 1); });
}

void GraphPanel::addAlignActions(QMenu* menu) {
    if (selectedGuids().size() < 2) return;
    menu->addSeparator();
    QMenu* sub = menu->addMenu(tr("Align"));
    const struct { const char* text; Edge e; } items[] = {{"Left", Edge::Left}, {"Right", Edge::Right}, {"Top", Edge::Top}, {"Bottom", Edge::Bottom}};
    for (const auto& it : items) {
        const Edge e = it.e;
        connect(sub->addAction(tr(it.text)), &QAction::triggered, this, [this, e] { alignSelection(e); });
    }
}

void GraphPanel::alignSelection(Edge edge) {
    std::vector<std::pair<QtNodes::NodeId, QRectF>> sel;
    for (QGraphicsItem* it : scene_->selectedItems())
        if (auto* n = qgraphicsitem_cast<QtNodes::NodeGraphicsObject*>(it)) sel.push_back({n->nodeId(), n->sceneBoundingRect()});
    if (sel.size() < 2) return;
    double target = 0;
    for (size_t i = 0; i < sel.size(); ++i) {
        const QRectF& r = sel[i].second;
        const double v = edge == Edge::Left ? r.left() : edge == Edge::Right ? r.right() : edge == Edge::Top ? r.top() : r.bottom();
        if (i == 0) target = v;
        else if (edge == Edge::Left || edge == Edge::Top) target = std::min(target, v);
        else target = std::max(target, v);
    }
    scene_->undoStack().beginMacro(tr("Align"));
    for (const auto& s : sel) {
        const QRectF& r = s.second;
        const double cur = edge == Edge::Left ? r.left() : edge == Edge::Right ? r.right() : edge == Edge::Top ? r.top() : r.bottom();
        const double d = target - cur;
        if (std::abs(d) < 0.5) continue;
        const QPointF diff = (edge == Edge::Left || edge == Edge::Right) ? QPointF(d, 0) : QPointF(0, d);
        QtNodes::MoveNodeCommand::beginMove();
        scene_->undoStack().push(new QtNodes::MoveNodeCommand(scene_.get(), std::unordered_set<QtNodes::NodeId>{s.first}, diff));
    }
    if (snapEnabled_) {   // snap after aligning, in the same undo step: equal shapes stay aligned on the grid
        for (const auto& s : sel) {
            const QPointF cur = scene_->graphModel().nodeData(s.first, QtNodes::NodeRole::Position).toPointF();
            const QPointF tgt = snapTopLeft(layoutNode(*model_, s.first), cur);
            if (std::abs(tgt.x() - cur.x()) < 0.01 && std::abs(tgt.y() - cur.y()) < 0.01) continue;
            QtNodes::MoveNodeCommand::beginMove();
            scene_->undoStack().push(new QtNodes::MoveNodeCommand(scene_.get(), std::unordered_set<QtNodes::NodeId>{s.first}, tgt - cur));
        }
    }
    scene_->undoStack().endMacro();
}

// ---- snapping -------------------------------------------------------------------------------------------------------------------------

void GraphPanel::setSnapEnabled(bool on) {
    snapEnabled_ = on;
    if (snapAction_) { QSignalBlocker b(snapAction_); snapAction_->setChecked(on); }
    if (scene_) scene_->snapEnabled = on;
}

void GraphPanel::snapNewNode(QtNodes::NodeId id) {
    if (!snapEnabled_ || id == QtNodes::InvalidNodeId) return;
    const QPointF cur = model_->nodeData(id, QtNodes::NodeRole::Position).toPointF();
    model_->setNodeData(id, QtNodes::NodeRole::Position, snapTopLeft(layoutNode(*model_, id), cur));
}

void GraphPanel::straightenSelection() {
    std::vector<QtNodes::NodeId> ids;
    for (QGraphicsItem* it : scene_->selectedItems())
        if (auto* n = qgraphicsitem_cast<QtNodes::NodeGraphicsObject*>(it)) ids.push_back(n->nodeId());
    std::sort(ids.begin(), ids.end(), [this](QtNodes::NodeId a, QtNodes::NodeId b) {
        return model_->nodeData(a, QtNodes::NodeRole::Position).toPointF().x() < model_->nodeData(b, QtNodes::NodeRole::Position).toPointF().x();
    });
    // the anchor input of each node: the first connected Exec input, else the first connected input
    std::vector<std::pair<QtNodes::NodeId, int>> anchors;   // node, input port index
    for (QtNodes::NodeId id : ids) {
        const NodeLayout L = layoutNode(*model_, id);
        const auto connected = [&](size_t i) { return !model_->connections(id, QtNodes::PortType::In, static_cast<QtNodes::PortIndex>(i)).empty(); };
        int anchor = -1;
        for (size_t i = 0; i < L.in.size(); ++i) if (L.in[i].exec && connected(i)) { anchor = static_cast<int>(i); break; }
        if (anchor < 0) for (size_t i = 0; i < L.in.size(); ++i) if (connected(i)) { anchor = static_cast<int>(i); break; }
        if (anchor >= 0) anchors.push_back({id, anchor});
    }
    if (anchors.empty()) { status_->setText(tr("Straighten: select nodes with a wire into them")); return; }
    // one undo step; the moves apply one after another, so a node whose source is another selected node sees its new position
    scene_->undoStack().beginMacro(tr("Straighten"));
    for (const auto& a : anchors) {
        const QtNodes::NodeId id = a.first;
        const NodeLayout L = layoutNode(*model_, id);
        const QtNodes::ConnectionId c = *model_->connections(id, QtNodes::PortType::In, static_cast<QtNodes::PortIndex>(a.second)).begin();
        const QPointF srcPin = model_->nodeData(c.outNodeId, QtNodes::NodeRole::Position).toPointF()
                               + scene_->nodeGeometry().portPosition(c.outNodeId, QtNodes::PortType::Out, c.outPortIndex);
        const QPointF anchorPin = model_->nodeData(id, QtNodes::NodeRole::Position).toPointF() + L.in[a.second].pos;
        QtNodes::MoveNodeCommand::beginMove();
        scene_->undoStack().push(new QtNodes::MoveNodeCommand(scene_.get(), std::unordered_set<QtNodes::NodeId>{id}, QPointF(0, srcPin.y() - anchorPin.y())));
    }
    scene_->undoStack().endMacro();
}

void GraphPanel::snapAllToGrid() {
    std::vector<std::pair<QtNodes::NodeId, QPointF>> moves;
    for (QGraphicsItem* it : scene_->items()) {
        auto* n = qgraphicsitem_cast<QtNodes::NodeGraphicsObject*>(it);
        if (!n) continue;
        const QPointF cur = model_->nodeData(n->nodeId(), QtNodes::NodeRole::Position).toPointF();
        const QPointF tgt = snapTopLeft(layoutNode(*model_, n->nodeId()), cur);
        if (std::abs(tgt.x() - cur.x()) > 0.01 || std::abs(tgt.y() - cur.y()) > 0.01)
            moves.push_back({n->nodeId(), tgt - cur});
    }
    if (moves.empty()) return;
    scene_->undoStack().beginMacro(tr("Snap all to grid"));
    for (const auto& m : moves) {
        QtNodes::MoveNodeCommand::beginMove();
        scene_->undoStack().push(new QtNodes::MoveNodeCommand(scene_.get(), std::unordered_set<QtNodes::NodeId>{m.first}, m.second));
    }
    scene_->undoStack().endMacro();
}

void GraphPanel::addEventParameter(const std::string& guid) {
    const rgraph::Node* n = doc_->FindNode(guid);
    if (!n || n->kind != "event.custom") return;
    const auto existing = rgraph::ParseParams(n->Prop("params"));
    int i = static_cast<int>(existing.size()) + 1;
    const auto taken = [&](const std::string& s) { for (const auto& e : existing) if (e.first == s) return true; return false; };
    std::string name;
    do { name = "param" + std::to_string(i++); } while (taken(name));
    const std::string cur = n->Prop("params");
    const std::string next = cur.empty() ? name + ":int32" : cur + ";" + name + ":int32";
    editNode(guid, tr("Add parameter"), [next](rgraph::Node& x) { x.props["params"] = next; });
}

void GraphPanel::removeEventParameter(const std::string& guid) {
    const rgraph::Node* n = doc_->FindNode(guid);
    if (!n || n->kind != "event.custom") return;
    auto params = rgraph::ParseParams(n->Prop("params"));
    if (params.empty()) return;
    params.pop_back();
    std::string next;
    for (const auto& p : params) next += (next.empty() ? "" : ";") + p.first + ":" + p.second;
    editNode(guid, tr("Remove parameter"), [next](rgraph::Node& x) { x.props["params"] = next; });
}

void GraphPanel::setCount(const std::string& guid, int count) {
    editNode(guid, tr("Change pins"), [count](rgraph::Node& x) { x.props["count"] = std::to_string(count); });
    // wires of a pin that no longer exists go with it (the model drops them when the node changes)
}

void GraphPanel::addNodeUndoable(const rgraph::PaletteEntry& e) {
    // the middle of the view, moved aside (one node width) while another node already sits there (otherwise a new node hides the one under it)
    QPointF pos = view_->mapToScene(view_->viewport()->rect().center());
    for (bool moved = true; moved;) {
        moved = false;
        for (const rgraph::Node& n : doc_->nodes)
            if (std::abs(n.x - pos.x()) < 150 && std::abs(n.y - pos.y()) < 60) { pos += QPointF(180, 30); moved = true; break; }
    }
    placeEntry(e, pos);
}
void GraphPanel::undo() { scene_->undoStack().undo(); }
void GraphPanel::redo() { scene_->undoStack().redo(); }

void GraphPanel::removeVariable() { removeVariableAt(varTable_->currentRow()); }

void GraphPanel::removeVariableAt(int r) {
    if (r < 0 || static_cast<size_t>(r) >= doc_->variables.size()) return;
    const std::string sym = doc_->variables[static_cast<size_t>(r)].symbol;
    // nodes that use it are removed with it: a Get or Set of a variable that does not exist cannot generate code
    std::vector<QtNodes::NodeId> gone;
    for (const rgraph::Node& n : doc_->nodes) if ((n.kind == "var.get" || n.kind == "var.set") && n.Prop("var") == sym) gone.push_back(model_->idOf(n.guid));
    for (QtNodes::NodeId id : gone) model_->deleteNode(id);
    doc_->variables.erase(doc_->variables.begin() + r);
    scene_->undoStack().clear();   // its nodes were deleted outside the stack
    refreshVariables();
    refreshPalette();
    markDirty();
}

void GraphPanel::varListRenamed(QListWidgetItem* item) {
    const int row = varList_->row(item);
    if (busy_ || row < 0 || static_cast<size_t>(row) >= doc_->variables.size()) return;
    const QString name = item->text().trimmed();
    const QString old = item->data(Qt::UserRole).toString();
    const bool valid = QRegularExpression(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$")).match(name).hasMatch();
    if (name != old && valid && !doc_->FindVariable(name.toStdString())) varTable_->item(row, 0)->setText(name);   // the table's edit renames the nodes too
    else if (name != old) status_->setText(valid ? tr("A variable called %1 exists already").arg(name) : tr("A variable's name uses letters, digits and _ and does not start with a digit"));
    refreshVariables();
}

void GraphPanel::varListMenu(const QPoint& pos) {
    QListWidgetItem* item = varList_->itemAt(pos);
    QMenu menu(this);
    if (!item) {
        connect(menu.addAction(tr("New variable")), &QAction::triggered, this, [this] { addVariable(); });
        menu.exec(varList_->viewport()->mapToGlobal(pos));
        return;
    }
    const int row = varList_->row(item);
    if (row < 0 || static_cast<size_t>(row) >= doc_->variables.size()) return;
    const rgraph::Variable v = doc_->variables[static_cast<size_t>(row)];
    const auto place = [this, v](const char* kind) {
        for (const rgraph::PaletteEntry& e : lib_.Palette(*doc_))
            if (e.kind == kind && e.props.count("var") && e.props.at("var") == v.symbol) { addNodeUndoable(e); return; }
    };
    connect(menu.addAction(tr("Get %1").arg(QString::fromStdString(v.symbol))), &QAction::triggered, this, [place] { place("var.get"); });
    connect(menu.addAction(tr("Set %1").arg(QString::fromStdString(v.symbol))), &QAction::triggered, this, [place] { place("var.set"); });
    menu.addSeparator();
    QMenu* types = menu.addMenu(tr("Type"));
    for (const char* t : kTypes) {
        QAction* a = types->addAction(QString::fromLatin1(t));
        a->setCheckable(true);
        a->setChecked(v.type == t);
        connect(a, &QAction::triggered, this, [this, row, t] {
            static_cast<QComboBox*>(varTable_->cellWidget(row, 1))->setCurrentText(QString::fromLatin1(t));
            refreshVariables();
        });
    }
    QAction* ex = menu.addAction(tr("Exposed in the level editor"));
    ex->setCheckable(true);
    ex->setChecked(v.expose);
    connect(ex, &QAction::triggered, this, [this, row](bool on) {
        static_cast<QCheckBox*>(varTable_->cellWidget(row, 3))->setChecked(on);
        refreshVariables();
    });
    menu.addAction(tr("Rename"), this, [this, item] { varList_->editItem(item); });
    menu.addSeparator();
    connect(menu.addAction(tr("Delete")), &QAction::triggered, this, [this, row, v] {
        int uses = 0;
        for (const rgraph::Node& n : doc_->nodes) if ((n.kind == "var.get" || n.kind == "var.set") && n.Prop("var") == v.symbol) ++uses;
        if (uses > 0 && QMessageBox::question(this, tr("Delete variable"), tr("%1 is used by %2 node(s). Delete the variable and those nodes?").arg(QString::fromStdString(v.symbol)).arg(uses)) != QMessageBox::Yes) return;
        removeVariableAt(row);
    });
    menu.exec(varList_->viewport()->mapToGlobal(pos));
}

QString GraphPanel::dropVariable(const QString& symbol, QPointF scenePos, Qt::KeyboardModifiers mods, QPoint screenPos, bool ask) {
    if (!doc_->FindVariable(symbol.toStdString())) return QString();
    const auto entry = [&](const char* kind) {
        for (const rgraph::PaletteEntry& e : lib_.Palette(*doc_))
            if (e.kind == kind && e.props.count("var") && e.props.at("var") == symbol.toStdString()) return e;
        return rgraph::PaletteEntry();
    };
    bool set = mods.testFlag(Qt::AltModifier);
    if (!set && !mods.testFlag(Qt::ControlModifier) && ask) {   // no key held: ask, like Unreal's Get / Set menu
        QMenu menu(this);
        QAction* get = menu.addAction(tr("Get %1").arg(symbol));
        QAction* setA = menu.addAction(tr("Set %1").arg(symbol));
        QAction* chosen = menu.exec(screenPos.isNull() ? QCursor::pos() : screenPos);
        if (!chosen) return QString();
        set = chosen == setA;
        Q_UNUSED(get);
    }
    const rgraph::PaletteEntry e = entry(set ? "var.set" : "var.get");
    return e.kind.empty() ? QString() : placeEntry(e, scenePos);
}

void GraphPanel::variableEdited(int row, int col) {
    if (busy_ || row < 0 || static_cast<size_t>(row) >= doc_->variables.size()) return;
    const VarSnapshot before = variableSnapshot();
    rgraph::Variable& v = doc_->variables[static_cast<size_t>(row)];
    const std::string old = v.symbol;
    if (col == 0) {
        std::string s = varTable_->item(row, 0)->text().trimmed().toStdString();
        if (s.empty() || (s != old && doc_->FindVariable(s))) return;
        v.symbol = s;
        for (rgraph::Node& n : doc_->nodes) if ((n.kind == "var.get" || n.kind == "var.set") && n.Prop("var") == old) { n.props["var"] = s; n.title = (n.kind == "var.get" ? "Get " : "Set ") + s; }
    } else if (col == 1) {
        v.type = static_cast<QComboBox*>(varTable_->cellWidget(row, 1))->currentText().trimmed().toStdString();
    } else if (col == 2) {
        v.defaultText = varTable_->item(row, 2)->text().toStdString();
    } else if (col == 3) {
        v.expose = static_cast<QCheckBox*>(varTable_->cellWidget(row, 3))->isChecked();
    }
    busy_ = true;
    model_->variablesChanged();
    busy_ = false;
    refreshPalette();
    markDirty();
    pushVariableEdit(before);
}

// ---- files -------------------------------------------------------------------------------------------------------------------------------

bool GraphPanel::openFile(const QString& path, QString* error) {
    std::string text;
    if (!readFile(path, text, error)) return false;
    auto doc = std::make_unique<rgraph::Document>();
    std::string err;
    if (!rgraph::Document::Load(text, *doc, &err)) { if (error) *error = QString::fromStdString(err); return false; }
    doc_ = std::move(doc);
    path_ = path;
    resetRunState();
    rebuildScene();
    refreshPalette();
    refreshVariables();
    refreshProperties();
    setClean();
    refreshApi();       // calls of the game's API are checked against it from the first message on, not two seconds later
    syncEntities();     // missing and renamed entities of this level (a rename marks the graph changed)
    regenerateNow();
    view_->centerScene();
    return true;
}

bool GraphPanel::saveFile(const QString& path, QString* error) {
    regenerateNow();
    if (doc_->name.empty() || doc_->name == "Untitled") doc_->name = QFileInfo(path).baseName().section('.', 0, 0).toStdString();
    QDir().mkpath(QFileInfo(path).absolutePath());
    if (!writeFile(path, doc_->ToJson().Dump(2), error)) return false;
    path_ = path;
    // <name>.rgraph.json -> <name>.g.rscript next to it, only when the graph generates cleanly: a broken graph must not overwrite a good file
    if (gen_.ok) {
        QString base = QFileInfo(path).fileName();
        base = base.section('.', 0, 0);
        const QString out = QFileInfo(path).dir().filePath(base + QStringLiteral(".g.rscript"));
        if (!writeFile(out, gen_.source, error)) return false;
    }
    setClean();
    regenerateNow();
    return true;
}

// The graph file's path inside the game folder (the folder the level editor and the game share): where it already lives, or scripts/<name>.rgraph.json
// (publishScript copies it there). The entity names this file; the game derives the compiled script from it (<name>.g.rscript beside it).
// ---- constants edited on the node itself ---------------------------------------------------------------------------------------------

// A left click on the value box of an unwired input (or of a literal node): a check box toggles, anything else opens a small editor right on the
// node. Returns true when the click was used (the view must not start a drag or a selection with it).
bool GraphPanel::editConstantAt(const QPoint& viewportPos) {
    const QPointF scenePos = view_->mapToScene(viewportPos);
    for (QGraphicsItem* it : scene_->items(scenePos)) {
        auto* ngo = qgraphicsitem_cast<QtNodes::NodeGraphicsObject*>(it);
        if (!ngo) continue;
        const QtNodes::NodeId id = ngo->nodeId();
        const rgraph::Node* n = model_->nodeOf(id);
        if (!n) return false;
        const QPointF local = scenePos - ngo->pos();
        const NodeLayout L = layoutNode(*model_, id);
        if (!L.addRow.isNull() && L.addRow.contains(local)) {   // the "+ Add pin" row
            if (n->kind == "event.custom") { addEventParameter(n->guid); return true; }
            const int count = std::max(1, std::min(16, std::atoi(n->Prop("count", "2").c_str())));
            if (count < 16) setCount(n->guid, count + 1);
            return true;
        }
        const PinSlot* hit = nullptr;
        std::string key;
        for (const PinSlot& s : L.in)
            if (s.editable && !s.valueBox.isNull() && s.valueBox.contains(local) && model_->connections(id, QtNodes::PortType::In, static_cast<QtNodes::PortIndex>(s.index)).empty()) {
                hit = &s;
                key = s.name.toStdString();
                break;
            }
        if (!hit && n->kind.rfind("lit.", 0) == 0 && !L.out.empty() && L.out[0].valueBox.contains(local)) { hit = &L.out[0]; key = "value"; }
        if (!hit) return false;
        const std::string guid = n->guid;
        if (hit->boolValue) {
            const std::string cur = n->Prop(key, "false");
            setConstant(guid, key, (cur == "true" || cur == "1") ? "false" : "true");
            return true;
        }
        // the editor sits exactly over the value box, at the view's zoom
        const QRectF sceneBox = hit->valueBox.translated(ngo->pos());
        const QRect box = view_->mapFromScene(sceneBox).boundingRect().adjusted(-2, -2, 2, 2);
        delete constantEdit_;
        auto* le = new QLineEdit(QString::fromStdString(n->Prop(key)), view_->viewport());
        constantEdit_ = le;
        le->setGeometry(box.x(), box.y(), std::max(box.width(), 90), std::max(box.height(), 20));
        le->setFrame(false);
        le->show();
        le->setFocus();
        le->selectAll();
        const auto commit = [this, le, guid, key] {
            if (constantEdit_ != le) return;
            constantEdit_ = nullptr;
            setConstant(guid, key, le->text().toStdString());
            le->deleteLater();
        };
        connect(le, &QLineEdit::editingFinished, this, commit);   // Enter or focus lost
        return true;
    }
    return false;
}

void GraphPanel::setConstant(const std::string& guid, const std::string& key, const std::string& value) {
    editNode(guid, tr("Change %1").arg(QString::fromStdString(key)), [key, value](rgraph::Node& x) { x.props[key] = value; });
}

void GraphPanel::editNode(const std::string& guid, const QString& text, const std::function<void(rgraph::Node&)>& change) {
    const rgraph::Node* x = doc_->FindNode(guid);
    if (!x) return;
    rgraph::Node after = *x;
    change(after);
    if (after.props == x->props && after.title == x->title) return;
    scene_->undoStack().push(new SetNodeCommand(this, guid, x->props, x->title, after.props, after.title, text));
}

void GraphPanel::applyNodeState(const std::string& guid, const std::map<std::string, std::string>& props, const std::string& title) {
    rgraph::Node* x = doc_->FindNode(guid);
    if (!x) return;
    const bool wasSelected = selectedGuid() == guid;
    const bool eventShapeChanged = x->Prop("params") != (props.count("params") ? props.at("params") : std::string()) || x->Prop("returns") != (props.count("returns") ? props.at("returns") : std::string());
    x->props = props;
    x->title = title;
    busy_ = true;
    if (eventShapeChanged)   // Call nodes take their inputs from the event's parameters
        for (const rgraph::Node& m : std::vector<rgraph::Node>(doc_->nodes)) if (m.kind == "flow.call") model_->nodeChanged(m.guid);
    model_->nodeChanged(guid);
    if (wasSelected) selectNode(QString::fromStdString(guid));
    busy_ = false;
    markDirty();
    refreshProperties();
}

void GraphPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (path_.isEmpty() && !dirty_ && doc_ && doc_->nodes.size() <= 1) openLevelGraph();   // first look: the map's own graph
}

bool GraphPanel::eventFilter(QObject* watched, QEvent* event) {
    if (view_ && watched == view_ && (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease)) {
        auto* ke = static_cast<QKeyEvent*>(event);
        const int k = ke->key();
        if (event->type() == QEvent::KeyRelease) { if (k == heldKey_) heldKey_ = 0; }
        else if (k == Qt::Key_S && (ke->modifiers() & Qt::ControlModifier) && !(ke->modifiers() & Qt::AltModifier)) {   // one save for the map and its graph
            if (!ke->isAutoRepeat()) saveEverything();
            return true;
        }
        else if (!ke->isAutoRepeat()) {
            if (k == Qt::Key_B || k == Qt::Key_D || k == Qt::Key_S) { if (!(ke->modifiers() & (Qt::ControlModifier | Qt::AltModifier))) heldKey_ = k; }
            else if (canvasKey(k, ke->modifiers())) return true;
        }
    }
    if (view_ && watched == view_->viewport() && event->type() == QEvent::MouseButtonPress && heldKey_) {
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() == Qt::LeftButton && !view_->itemAt(me->pos())) { placeHeldKeyNode(view_->mapToScene(me->pos())); return true; }
    }
    if (view_ && watched == view_->viewport()) {
        const QString mime = QStringLiteral("application/x-mapeditor-entity");
        const QString palMime = QString::fromLatin1(PaletteWidget::kMime);
        if (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove) {
            auto* de = static_cast<QDropEvent*>(event);
            if (de->mimeData()->hasFormat(palMime)) { de->setDropAction(Qt::CopyAction); de->accept(); return true; }
        } else if (event->type() == QEvent::Drop) {
            auto* de = static_cast<QDropEvent*>(event);
            if (de->mimeData()->hasFormat(palMime)) {
                de->setDropAction(Qt::CopyAction);
                de->accept();
                dropPaletteEntry(de->mimeData()->data(palMime).toInt(), view_->mapToScene(de->position().toPoint()));
                return true;
            }
        }
        const QString varMime = QString::fromLatin1(kVariableMime);
        if (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove) {
            auto* de = static_cast<QDropEvent*>(event);
            if (de->mimeData()->hasFormat(varMime)) { de->setDropAction(Qt::CopyAction); de->accept(); return true; }
        } else if (event->type() == QEvent::Drop) {
            auto* de = static_cast<QDropEvent*>(event);
            if (de->mimeData()->hasFormat(varMime)) {
                const QString sym = QString::fromUtf8(de->mimeData()->data(varMime));
                const QPointF at = view_->mapToScene(de->position().toPoint());
                const QPoint global = view_->viewport()->mapToGlobal(de->position().toPoint());
                de->setDropAction(Qt::CopyAction);
                de->accept();
                dropVariable(sym, at, de->modifiers(), global);
                return true;
            }
        }
        if (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove) {
            auto* de = static_cast<QDropEvent*>(event);
            if (de->mimeData()->hasFormat(mime)) { de->setDropAction(Qt::CopyAction); de->accept(); return true; }
        } else if (event->type() == QEvent::Drop) {
            auto* de = static_cast<QDropEvent*>(event);
            if (de->mimeData()->hasFormat(mime)) {
                const QString id = QString::fromUtf8(de->mimeData()->data(mime));
                const QPointF at = view_->mapToScene(de->position().toPoint());
                const QPoint global = view_->viewport()->mapToGlobal(de->position().toPoint());
                de->setDropAction(Qt::CopyAction);
                de->accept();
                dropEntity(id, at, true, global);
                return true;
            }
        }
    }
    if (view_ && watched == view_->viewport() && event->type() == QEvent::MouseButtonPress) {
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() == Qt::LeftButton && me->modifiers() == Qt::NoModifier && editConstantAt(me->pos())) return true;
    }
    if (view_ && hint_ && watched == view_->viewport() && event->type() == QEvent::Resize) {
        hint_->setFixedWidth(std::max(200, view_->viewport()->width() - 160));   // clear of the minimap corner
        hint_->adjustSize();
    }
    return QWidget::eventFilter(watched, event);
}

// ---- dragging a wire into empty space (Unreal: the filtered action menu) --------------------------------------------------------------

// The name of the pin of `cand` that a wire from/to the dragged pin could use, "" when none: exec meets exec, data meets a convertible type.
// Dragged from an output (draggedIsOutput) the wire needs an input of the candidate; dragged from an input it needs an output.
// The pins of `cand` that a wire from/to the dragged pin could use, in pin order: exec meets exec, data meets a convertible type.
// Dragged from an output (draggedIsOutput) the wire needs an input of the candidate; dragged from an input it needs an output.
static std::vector<std::string> compatiblePins(const rgraph::Library& lib, const rgraph::Document& doc, const rgraph::Node& cand, const rgraph::PinInfo& dragged, bool draggedIsOutput) {
    std::vector<std::string> r;
    for (const rgraph::PinInfo& p : lib.PinsOf(cand, doc)) {
        if (p.input != draggedIsOutput) continue;   // the candidate's pin faces the other way
        if (p.IsExec() || dragged.IsExec()) { if (p.IsExec() && dragged.IsExec()) r.push_back(p.name); continue; }
        const bool ok = draggedIsOutput ? lib.Compatible(dragged.type, p.type) : lib.Compatible(p.type, dragged.type);
        if (ok) r.push_back(p.name);
    }
    return r;
}


static const char* const kPinProp = "__pin";   // palette-only: which pin of the new node the dragged wire goes to

std::vector<rgraph::PaletteEntry> GraphPanel::entriesFor(QtNodes::NodeId node, QtNodes::PortType type, QtNodes::PortIndex index, QString* openCategory) const {
    std::vector<rgraph::PaletteEntry> first, rest;
    const auto pins = model_->pinsOf(node, type == QtNodes::PortType::In);
    if (index >= pins.size()) return first;
    const rgraph::PinInfo& dragged = pins[index];
    const bool draggedIsOutput = type == QtNodes::PortType::Out;
    const rgraph::Node* from = model_->nodeOf(node);
    // dragged off an entity: what that entity does comes first, in one open section (Unreal: drag off an actor reference)
    const bool entity = draggedIsOutput && dragged.type.rfind("Entity", 0) == 0;
    const std::string own = from ? (from->title.empty() ? lib_.DefaultTitle(*from) : from->title) : std::string("Entity");
    if (entity && openCategory) *openCategory = QString::fromStdString(own);
    if (entity && from && from->kind == "entity.ref" && !from->Prop("id").empty()) {   // its events, bound to the same level entity
        const std::string cls = from->Prop("class", "Entity");
        for (const rgraph::EventSig& ev : lib_.Events()) {
            if (ev.cls != cls && ev.cls != "Entity") continue;
            rgraph::PaletteEntry e;
            e.kind = "event.entity";
            e.title = rgraph::PrettyName(ev.name);
            e.category = own;
            e.keywords = "event when " + ev.name;
            e.props = {{"class", cls}, {"event", ev.name}, {"id", from->Prop("id")}, {"name", from->title}};
            first.push_back(std::move(e));
        }
    }
    for (rgraph::PaletteEntry& e : lib_.Palette(*doc_)) {
        const rgraph::Node tmp = lib_.MakeNode(e, *doc_);
        const auto fits = compatiblePins(lib_, *doc_, tmp, dragged, draggedIsOutput);
        if (fits.empty()) continue;
        // several pins fit (Gate: Enter, Open, Close; Make Vec3: X, Y, Z): one entry per pin, like Unreal. Symmetric math keeps one entry.
        const bool symmetric = e.kind == "math.binop" || e.kind == "math.select" || e.kind == "math.neg";
        if (fits.size() > 1 && !symmetric) {
            for (const std::string& pin : fits) {
                rgraph::PaletteEntry v = e;
                v.title = e.title + ": " + pin;
                v.props[kPinProp] = pin;
                rest.push_back(std::move(v));
            }
            continue;
        }
        const rgraph::FunctionSig* f = e.kind == "call" ? lib_.FindFunction(e.props["function"]) : nullptr;
        if (entity && f && f->method && !f->params.empty() && (f->params[0].type == dragged.type || f->params[0].type == "Entity")) {
            e.category = own;
            first.push_back(std::move(e));
        } else {
            rest.push_back(std::move(e));
        }
    }
    for (rgraph::PaletteEntry& e : rest) first.push_back(std::move(e));
    return first;
}

QString GraphPanel::addConnectedNode(const rgraph::PaletteEntry& e, QtNodes::NodeId node, QtNodes::PortType type, QtNodes::PortIndex index, QPointF scenePos) {
    scene_->undoStack().beginMacro(tr("Add %1").arg(QString::fromStdString(e.title)));
    const QString guid = addConnectedNodeImpl(e, node, type, index, scenePos);
    scene_->undoStack().endMacro();
    return guid;
}

QString GraphPanel::addConnectedNodeImpl(const rgraph::PaletteEntry& entry, QtNodes::NodeId node, QtNodes::PortType type, QtNodes::PortIndex index, QPointF scenePos) {
    rgraph::PaletteEntry e = entry;
    std::string wanted;   // the pin the user picked ("Gate: Open"); the node keeps its own title
    if (auto it = e.props.find(kPinProp); it != e.props.end()) {
        wanted = it->second;
        e.props.erase(it);
        const size_t cut = e.title.rfind(": ");
        if (cut != std::string::npos) e.title.resize(cut);
    }
    const rgraph::Node* from = model_->nodeOf(node);
    const auto pins = model_->pinsOf(node, type == QtNodes::PortType::In);
    if (!from || index >= pins.size()) return QString();
    const std::string fromGuid = from->guid;
    const rgraph::PinInfo dragged = pins[index];
    const bool draggedIsOutput = type == QtNodes::PortType::Out;
    const size_t before = doc_->nodes.size();
    scene_->addEntry(e, scenePos);
    if (doc_->nodes.size() != before + 1) return QString();
    const rgraph::Node fresh = doc_->nodes.back();
    const auto fits = compatiblePins(lib_, *doc_, fresh, dragged, draggedIsOutput);
    std::string pin = fits.empty() ? std::string() : fits.front();
    if (!wanted.empty() && std::find(fits.begin(), fits.end(), wanted) != fits.end()) pin = wanted;
    if (!pin.empty()) {
        const QtNodes::NodeId freshId = model_->idOf(fresh.guid);
        if (!draggedIsOutput && freshId != QtNodes::InvalidNodeId) {   // the new node sits to the left of the pin it feeds
            const QSize sz = scene_->nodeGeometry().size(freshId);
            model_->setNodeData(freshId, QtNodes::NodeRole::Position, scenePos - QPointF(sz.width(), 0));
        }
        if (draggedIsOutput) connectPins(QString::fromStdString(fromGuid), QString::fromStdString(dragged.name), QString::fromStdString(fresh.guid), QString::fromStdString(pin));
        else connectPins(QString::fromStdString(fresh.guid), QString::fromStdString(pin), QString::fromStdString(fromGuid), QString::fromStdString(dragged.name));
        // The wire lands straight: the connected pin takes exactly the scene y of the source pin; the node sits a grid gap
        // right of the source (downstream) or to its left (upstream), x on the grid. Part of the same undo step.
        if (freshId != QtNodes::InvalidNodeId) {
            const auto freshPins = model_->pinsOf(freshId, draggedIsOutput);   // the new node's pin: an input when the source is an output
            QtNodes::PortIndex freshIdx = QtNodes::InvalidPortIndex;
            for (size_t i = 0; i < freshPins.size(); ++i)
                if (freshPins[i].name == pin) { freshIdx = static_cast<QtNodes::PortIndex>(i); break; }
            const NodeLayout fl = layoutNode(*model_, freshId);
            const auto& row = draggedIsOutput ? fl.in : fl.out;
            if (freshIdx != QtNodes::InvalidPortIndex && freshIdx < row.size()) {
                const QPointF srcPos = model_->nodeData(node, QtNodes::NodeRole::Position).toPointF();
                const QPointF srcPin = srcPos + scene_->nodeGeometry().portPosition(node, type, index);
                double x = draggedIsOutput ? srcPos.x() + scene_->nodeGeometry().size(node).width() + 4.0 * look::kGrid
                                           : srcPos.x() - 4.0 * look::kGrid - fl.size.width();
                x = std::round(x / look::kGrid) * look::kGrid;
                model_->setNodeData(freshId, QtNodes::NodeRole::Position, QPointF(x, srcPin.y() - row[freshIdx].pos.y()));
            }
        }
    }
    return QString::fromStdString(fresh.guid);
}

void GraphPanel::frameAll() {
    const QRectF r = scene_->itemsBoundingRect();
    if (!r.isEmpty()) view_->fitInView(r.adjusted(-60, -60, 60, 60), Qt::KeepAspectRatio);
}

static QRectF selectionBounds(QtNodes::BasicGraphicsScene* scene) {
    QRectF r;
    for (QGraphicsItem* it : scene->selectedItems())
        if (qgraphicsitem_cast<QtNodes::NodeGraphicsObject*>(it)) r = r.isNull() ? it->sceneBoundingRect() : r.united(it->sceneBoundingRect());
    return r;
}

void GraphPanel::frameSelection() {
    const QRectF r = selectionBounds(scene_.get());
    if (r.isEmpty()) { frameAll(); return; }
    view_->fitInView(r.adjusted(-80, -80, 80, 80), Qt::KeepAspectRatio);
}

QString GraphPanel::commentSelection() {
    const QRectF r = selectionBounds(scene_.get());
    if (r.isEmpty()) return QString();
    for (rgraph::PaletteEntry e : lib_.Palette(*doc_)) {
        if (e.kind != "util.comment") continue;
        const QRectF box = r.adjusted(-24, -48, 24, 24);
        e.props["w"] = std::to_string(static_cast<int>(std::lround(box.width())));
        e.props["h"] = std::to_string(static_cast<int>(std::lround(box.height())));
        return placeEntry(e, box.topLeft());
    }
    return QString();
}

QString GraphPanel::placeHeldKeyNode(QPointF scenePos) {
    const char* kind = heldKey_ == Qt::Key_B ? "flow.branch" : heldKey_ == Qt::Key_D ? "flow.delay" : heldKey_ == Qt::Key_S ? "flow.sequence" : nullptr;
    if (!kind) return QString();
    for (const rgraph::PaletteEntry& e : lib_.Palette(*doc_))
        if (e.kind == kind) return placeEntry(e, scenePos);
    return QString();
}

bool GraphPanel::canvasKey(int key, Qt::KeyboardModifiers mods) {
    if (mods & (Qt::ControlModifier | Qt::AltModifier)) return false;
    switch (key) {
        case Qt::Key_Home: frameAll(); return true;
        case Qt::Key_F: frameSelection(); return true;
        case Qt::Key_C: return !commentSelection().isEmpty();
        case Qt::Key_Q: straightenSelection(); return true;
        default: return false;
    }
}

QString GraphPanel::insertReroute(QtNodes::ConnectionId c, QPointF scenePos) {
    const auto outs = model_->pinsOf(c.outNodeId, false);
    const auto ins = model_->pinsOf(c.inNodeId, true);
    if (c.outPortIndex >= outs.size() || c.inPortIndex >= ins.size()) return QString();
    const rgraph::PinInfo from = outs[c.outPortIndex], to = ins[c.inPortIndex];
    const std::string fromGuid = model_->guidOf(c.outNodeId), toGuid = model_->guidOf(c.inNodeId);
    rgraph::PaletteEntry knot;
    for (const rgraph::PaletteEntry& e : lib_.Palette(*doc_)) if (e.kind == "util.reroute") { knot = e; break; }
    if (knot.kind.empty()) return QString();
    knot.props["type"] = from.type;
    knot.title = "Reroute";
    scene_->undoStack().beginMacro(tr("Add reroute"));
    scene_->undoStack().push(new QtNodes::DisconnectCommand(scene_.get(), c));
    const size_t before = doc_->nodes.size();
    scene_->addEntry(knot, scenePos);
    QString guid;
    if (doc_->nodes.size() == before + 1) {
        guid = QString::fromStdString(doc_->nodes.back().guid);
        snapNewNode(model_->idOf(guid.toStdString()));
        const std::string in = from.IsExec() ? "In" : "In", out = from.IsExec() ? "Then" : "Out";
        connectPins(QString::fromStdString(fromGuid), QString::fromStdString(from.name), guid, QString::fromStdString(in));
        connectPins(guid, QString::fromStdString(out), QString::fromStdString(toGuid), QString::fromStdString(to.name));
    }
    scene_->undoStack().endMacro();
    return guid;
}

QString GraphPanel::referenceSelected() {
    EntityInfo info;
    if (!pickEntity || !pickEntity(info) || info.levelId.isEmpty()) return QString();
    QPointF at = view_->mapToScene(view_->viewport()->rect().center());
    for (bool moved = true; moved;) {   // not on top of another node
        moved = false;
        for (const rgraph::Node& n : doc_->nodes)
            if (std::abs(n.x - at.x()) < 150 && std::abs(n.y - at.y()) < 60) { at += QPointF(0, 90); moved = true; break; }
    }
    return dropEntity(info.levelId, at, true, view_->viewport()->mapToGlobal(view_->viewport()->rect().center() + QPoint(160, 0)));
}

void GraphPanel::saveEverything() {
    QString err;
    if (isLevelGraph()) {
        if (!saveFile(path_, &err)) { status_->setText(tr("Could not save the level graph: %1").arg(err)); return; }
        publishScript(gameRoot ? gameRoot() : QString(), &err);
    } else if (!path_.isEmpty()) {
        if (!saveFile(path_, &err)) { status_->setText(tr("Could not save: %1").arg(err)); return; }
    } else {
        saveDialog(false);
    }
    if (saveMap) saveMap();
}

QString GraphPanel::dropPaletteEntry(int index, QPointF scenePos) {
    const rgraph::PaletteEntry* e = palette_->entryAt(index);
    return e ? placeEntry(*e, scenePos) : QString();
}

QString GraphPanel::dropEntity(const QString& levelId, QPointF scenePos, bool openMenu, QPoint screenPos) {
    EntityInfo info;
    if (!findEntity || !findEntity(levelId, info) || info.levelId.isEmpty()) return QString();
    QString guid;
    for (const rgraph::Node& n : doc_->nodes)
        if (n.kind == "entity.ref" && n.Prop("id") == info.levelId.toStdString()) { guid = QString::fromStdString(n.guid); break; }   // one reference per entity
    if (guid.isEmpty()) {
        for (const rgraph::PaletteEntry& e : entityEntries(info))
            if (e.kind == "entity.ref") { guid = placeEntry(e, scenePos); break; }
    }
    if (guid.isEmpty()) return QString();
    selectNode(guid);
    const QtNodes::NodeId id = model_->idOf(guid.toStdString());
    if (openMenu && id != QtNodes::InvalidNodeId) {
        const QSize sz = scene_->nodeGeometry().size(id);
        const QPointF at = model_->nodeData(id, QtNodes::NodeRole::Position).toPointF();
        offerNodesFor(id, QtNodes::PortType::Out, 0, at + QPointF(sz.width() + 60, 0), screenPos.isNull() ? QCursor::pos() : screenPos);
    }
    return guid;
}

void GraphPanel::offerNodesFor(QtNodes::NodeId node, QtNodes::PortType type, QtNodes::PortIndex index, QPointF scenePos, QPoint screenPos) {
    QString open;
    std::vector<rgraph::PaletteEntry> entries = entriesFor(node, type, index, &open);
    if (entries.empty()) { status_->setText(tr("No node fits that pin.")); return; }
    auto* popup = new PaletteWidget(nullptr);
    popup->setWindowFlags(Qt::Popup);
    popup->setAttribute(Qt::WA_DeleteOnClose);
    popup->setEntries(std::move(entries), open);
    popup->resize(300, 360);
    popup->move(screenPos);
    connect(popup, &PaletteWidget::chosen, this, [this, popup, node, type, index, scenePos](const rgraph::PaletteEntry& e) {
        popup->close();
        addConnectedNode(e, node, type, index, scenePos);
    });
    popup->show();
    popup->focusSearch();
}

// ---- the selected level entity (Unreal: right-click with an actor selected) ----------------------------------------------------------

namespace {
const char* const kEntId = "__ent_id";        // palette-only props of an entity's function: stripped when the node is placed
const char* const kEntClass = "__ent_class";
const char* const kEntName = "__ent_name";
const char* const kEntLevelClass = "__ent_lclass";
}

QString GraphPanel::entityCategory(const EntityInfo& info) {
    const QString who = info.name.isEmpty() ? info.levelClass + QStringLiteral(" #") + info.levelId : info.name;
    return tr("Selected: %1").arg(who);
}

std::vector<rgraph::PaletteEntry> GraphPanel::entityEntries(const EntityInfo& info) const {
    std::vector<rgraph::PaletteEntry> out;
    if (info.levelId.isEmpty()) return out;
    const std::string cls = scriptClassFor(info.levelClass).toStdString();
    const std::string id = info.levelId.toStdString(), name = info.name.toStdString();
    const std::string cat = entityCategory(info).toStdString();
    if (!lib_.HasGameApi()) {   // no API: say so where the events would be, and offer to find it
        rgraph::PaletteEntry find;
        find.kind = "__find_api";
        find.title = tr("Find the game's API (needed for events and functions)...").toStdString();
        find.category = cat;
        find.keywords = "api events functions game";
        out.push_back(std::move(find));
    }
    const auto mine = [&](const std::string& c) { return c == cls || c == "Entity"; };
    for (const rgraph::EventSig& ev : lib_.Events()) {
        if (!mine(ev.cls)) continue;
        rgraph::PaletteEntry e;
        e.kind = "event.entity";
        e.title = rgraph::PrettyName(ev.name);
        e.category = cat;
        e.keywords = "event when " + ev.name + " " + ev.doc;
        e.props = {{"class", ev.cls == "Entity" ? cls : ev.cls}, {"event", ev.name}, {"id", id}, {"name", name}};
        out.push_back(std::move(e));
    }
    for (const rgraph::FunctionSig& f : lib_.Functions()) {
        if (!f.method || f.params.empty()) continue;
        if (f.category == "Cast") continue;   // the casts have their own "Cast To ..." nodes in the general palette; here they would be a second node for the same call
        const std::string& t = f.params[0].type;
        if (!(t == "Entity" || t == "Entity<" + cls + ">")) continue;
        const size_t dot = f.name.find_last_of('.');
        rgraph::PaletteEntry e;
        e.kind = "call";
        e.title = rgraph::PrettyName(dot == std::string::npos ? f.name : f.name.substr(dot + 1));
        e.category = cat;
        e.keywords = f.name + " " + f.doc;
        e.props = {{"function", f.name}, {"pure", f.pure ? "1" : ""}, {kEntId, id}, {kEntClass, cls}, {kEntName, name}, {kEntLevelClass, info.levelClass.toStdString()}};
        out.push_back(std::move(e));
    }
    rgraph::PaletteEntry ref;
    ref.kind = "entity.ref";
    ref.title = tr("Reference to %1").arg(info.name.isEmpty() ? info.levelClass : info.name).toStdString();
    ref.category = cat;
    ref.keywords = "entity reference object get";
    ref.props = {{"class", cls}, {"id", id}, {kEntName, name}, {kEntLevelClass, info.levelClass.toStdString()}};
    out.push_back(std::move(ref));
    return out;
}

std::vector<rgraph::PaletteEntry> GraphPanel::fullPalette(QString* openCategory) const {
    std::vector<rgraph::PaletteEntry> all;
    EntityInfo info;
    if (pickEntity && pickEntity(info) && !info.levelId.isEmpty()) {
        all = entityEntries(info);
        if (openCategory) *openCategory = entityCategory(info);
    }
    if (!recent_.empty()) {
        for (const rgraph::PaletteEntry& r : recent_) { rgraph::PaletteEntry c = r; c.category = "Recent"; all.push_back(std::move(c)); }
        if (openCategory && openCategory->isEmpty()) *openCategory = QStringLiteral("Recent");
    }
    for (rgraph::PaletteEntry& e : lib_.Palette(*doc_)) all.push_back(std::move(e));
    return all;
}

void GraphPanel::levelSelectionChanged() {
    refreshPalette();
    updatePlaceButton();
}

// "Place in level" becomes "Assign to selected" while exactly one logic_graph entity is selected (DX.8c).
void GraphPanel::updatePlaceButton() {
    if (!placeButton_) return;
    const bool assign = canAssign && canAssign();
    placeButton_->setText(assign ? tr("Assign to selected") : tr("Place in level"));
    placeButton_->setToolTip(assign ? tr("Save the graph and make the selected logic_graph run it")
                                    : tr("Save the graph and put a logic_graph entity that runs it into the level"));
}

// The "Dock / Float" button follows the host's isDocked(); it is hidden while the host sets no setDocked (DX.8c).
void GraphPanel::dockStateChanged() {
    if (!dockButton_) return;
    dockButton_->setText(isDocked && isDocked() ? tr("Float") : tr("Dock"));
    dockButton_->setVisible(setDocked != nullptr);
}

void GraphPanel::noteRecent(const rgraph::PaletteEntry& e) {
    if (e.kind.rfind("__", 0) == 0 || e.kind == "util.comment") return;
    for (const auto& kv : e.props) if (kv.first.rfind("__", 0) == 0) return;   // entity-bound entries belong to one entity, not to the list
    for (auto it = recent_.begin(); it != recent_.end(); ++it)
        if (it->kind == e.kind && it->title == e.title && it->props == e.props) { recent_.erase(it); break; }
    recent_.insert(recent_.begin(), e);
    if (recent_.size() > 8) recent_.resize(8);
    refreshPalette();
}

std::vector<std::string> GraphPanel::recentTitles() const {
    std::vector<std::string> t;
    for (const auto& e : recent_) t.push_back(e.title);
    return t;
}

QString GraphPanel::placeEntry(const rgraph::PaletteEntry& entry, QPointF scenePos) {
    if (entry.kind == "__find_api") { findApiDialog(); return QString(); }
    // one user action, one undo step (the node, a new reference and the wire)
    scene_->undoStack().beginMacro(tr("Add %1").arg(QString::fromStdString(entry.title)));
    const QString guid = placeEntryImpl(entry, scenePos);
    scene_->undoStack().endMacro();
    if (!guid.isEmpty()) noteRecent(entry);
    return guid;
}

QString GraphPanel::placeEntryImpl(const rgraph::PaletteEntry& entry, QPointF scenePos) {
    rgraph::PaletteEntry e = entry;
    const auto take = [&e](const char* k) { std::string v; auto it = e.props.find(k); if (it != e.props.end()) { v = it->second; e.props.erase(it); } return v; };
    const std::string id = take(kEntId), cls = take(kEntClass), name = take(kEntName), lclass = take(kEntLevelClass);
    if (e.kind == "call") e.title.clear();   // the node shows "Open"; the palette's text is only a label
    if (e.kind == "entity.ref" && !name.empty()) e.title = name;
    const size_t before = doc_->nodes.size();
    scene_->addEntry(e, scenePos);
    if (doc_->nodes.size() != before + 1) return QString();
    const std::string guid = doc_->nodes.back().guid;
    snapNewNode(model_->idOf(guid));
    if (e.kind == "entity.ref") {   // named after the entity, like the pipette does
        EntityInfo info;
        info.levelId = QString::fromStdString(e.props["id"]);
        info.levelClass = QString::fromStdString(lclass);
        info.name = QString::fromStdString(name);
        applyEntityInfo(QString::fromStdString(guid), info);
    }
    if (!id.empty() && e.kind == "call") {   // the function of a level entity: its Target is that entity
        std::string ref;
        for (const rgraph::Node& m : doc_->nodes) if (m.kind == "entity.ref" && m.Prop("id") == id) { ref = m.guid; break; }
        if (ref.empty()) {
            rgraph::PaletteEntry r;
            r.kind = "entity.ref";
            r.title = name.empty() ? lclass : name;   // the script names the reference after the entity
            r.props = {{"class", cls}, {"id", id}};
            const QtNodes::NodeId nid = model_->idOf(guid);
            scene_->addEntry(r, scenePos + QPointF(-200, nid != QtNodes::InvalidNodeId ? 40 : 0));
            ref = doc_->nodes.back().guid;
            snapNewNode(model_->idOf(ref));
            EntityInfo info;
            info.levelId = QString::fromStdString(id);
            info.levelClass = QString::fromStdString(lclass);
            info.name = QString::fromStdString(name);
            applyEntityInfo(QString::fromStdString(ref), info);
        }
        const rgraph::Node* call = doc_->FindNode(guid);
        if (call) for (const rgraph::PinInfo& p : lib_.PinsOf(*call, *doc_))
            if (p.input && !p.IsExec()) { connectPins(QString::fromStdString(ref), QStringLiteral("Entity"), QString::fromStdString(guid), QString::fromStdString(p.name)); break; }
    }
    selectNode(QString::fromStdString(guid));
    return QString::fromStdString(guid);
}

void GraphPanel::showEntityMenu(QPoint globalPos) {
    EntityInfo info;
    if (!pickEntity || !pickEntity(info) || info.levelId.isEmpty()) {
        status_->setText(tr("Select an entity in the level first (click it in the 3D view)."));
        return;
    }
    auto entries = entityEntries(info);
    auto* popup = new PaletteWidget(nullptr);
    popup->setWindowFlags(Qt::Popup);
    popup->setAttribute(Qt::WA_DeleteOnClose);
    popup->setEntries(std::move(entries), entityCategory(info));
    popup->resize(300, 360);
    popup->move(globalPos);
    connect(popup, &PaletteWidget::chosen, this, [this, popup](const rgraph::PaletteEntry& e) {
        popup->close();
        addNodeUndoable(e);
    });
    popup->show();
    popup->focusSearch();
}

QString GraphPanel::compiledPathInGame() const {
    if (path_.isEmpty() || !gameRoot || gameRoot().isEmpty()) return QString();
    QString p = QDir(gameRoot()).filePath(graphPathInGame());
    if (p.endsWith(QStringLiteral(".rgraph.json"))) p.chop(12);
    else p = QFileInfo(p).path() + QLatin1Char('/') + QFileInfo(p).completeBaseName();
    return p + QStringLiteral(".g.rscript");
}

bool GraphPanel::pollRunFiles() {
    const QString base = compiledPathInGame();
    if (base.isEmpty()) return false;
    bool any = false;
    const QFileInfo script(base);
    // -1 = nothing to show: no file, or one the game wrote for an earlier version of the script
    const auto stampOf = [&script](const QFileInfo& fi) -> qint64 {
        if (!fi.exists() || (script.exists() && fi.lastModified() < script.lastModified())) return -1;
        return fi.lastModified().toMSecsSinceEpoch() ^ (fi.size() << 1);
    };
    const QFileInfo faults(base + QStringLiteral(".faults.json")), trace(base + QStringLiteral(".trace.json"));
    if (const qint64 s = stampOf(faults); s != faultsStamp_) {
        faultsStamp_ = s;
        if (s >= 0) {
            QString err;
            const int n = loadFaultsFile(faults.absoluteFilePath(), &err);
            if (n > 0) status_->setText(tr("The game reported %1 fault(s): shown on the nodes").arg(n));
        } else {
            faults_.clear();
            regenerateNow();
        }
        any = true;
    }
    if (const qint64 s = stampOf(trace); s != traceStamp_) {
        traceStamp_ = s;
        if (s >= 0) { QString err; loadTraceFile(trace.absoluteFilePath(), &err); }
        else { trace_.clear(); regenerateNow(); }
        any = true;
    }
    return any;
}

QString GraphPanel::hintText() const {
    if (!lib_.HasGameApi())
        return (gameExe && !gameExe().isEmpty())
                   ? tr("Reading the game's API (entities, functions, events) ... it appears in the palette in a moment.")
                   : tr("The game's API is not known yet, so entities show no events or functions. Select an entity and right-click: \"Find the game's API...\", or set the game in Settings > General > Run game.");
    return tr("Right-click: add a node.  Select an entity in the level first: its events and functions come first.  "
              "Drag from a pin into empty space: nodes that fit.  Right mouse drag: pan.  Wheel: zoom.");
}

// ---- the level graph (Unreal: the Level Blueprint) ---------------------------------------------------------------------------------------

QString GraphPanel::levelGraphPath() const {
    const QString name = levelName ? levelName() : QString();
    const QString root = gameRoot ? gameRoot() : QString();
    if (name.isEmpty() || root.isEmpty()) return QString();
    return QDir(root).filePath(QStringLiteral("scripts/levels/") + name + QStringLiteral(".rgraph.json"));
}

bool GraphPanel::isLevelGraph() const {
    const QString p = levelGraphPath();
    return !p.isEmpty() && !path_.isEmpty() && QFileInfo(p).absoluteFilePath() == QFileInfo(path_).absoluteFilePath();
}

bool GraphPanel::openLevelGraph(QString* error) {
    const QString p = levelGraphPath();
    if (p.isEmpty()) {
        if (error) *error = tr("Save the map first: its graph is stored under the map's name in scripts/levels/.");
        return false;
    }
    shownLevel_ = p;
    if (QFileInfo::exists(p)) {
        if (!openFile(p, error)) return false;
    } else {
        newGraph();
        path_ = p;
        doc_->name = levelName().toStdString();
        setClean();   // the title names the file
    }
    regenerateNow();
    return true;
}

void GraphPanel::syncEntities() {
    if (!findEntity || !doc_ || !model_) return;
    std::vector<rgraph::Diagnostic> faults;
    std::vector<std::string> renamed;
    int references = 0;
    for (rgraph::Node& n : doc_->nodes) {
        if (n.kind != "entity.ref" && n.kind != "event.entity") continue;
        const std::string id = n.Prop("id");
        if (id.empty()) continue;
        ++references;
        EntityInfo info;
        if (!findEntity(QString::fromStdString(id), info)) {
            rgraph::Diagnostic d;
            d.nodeGuid = n.guid;
            d.message = "this entity no longer exists in the level: pick another one, or delete this node";
            faults.push_back(d);
            continue;
        }
        const std::string name = info.name.toStdString();
        if (n.Prop("name") != name) {   // renamed in the level
            n.props["name"] = name;
            n.title = n.kind == "entity.ref" ? (name.empty() ? n.title : name) : lib_.DefaultTitle(n);
            renamed.push_back(n.guid);
        }
    }
    if (faults.size() >= 2 && static_cast<int>(faults.size()) == references) {   // none of them is here: a graph of another level
        rgraph::Diagnostic d;
        d.severity = rgraph::Diagnostic::Severity::Warning;
        d.message = "none of the entities this graph refers to is in the open level: it belongs to another map";
        faults.assign(1, d);
    }
    const bool faultsChanged = faults.size() != entityFaults_.size() || (!faults.empty() && faults.front().nodeGuid != entityFaults_.front().nodeGuid);
    entityFaults_ = std::move(faults);
    if (renamed.empty() && !faultsChanged) return;
    busy_ = true;
    for (const std::string& g : renamed) model_->nodeChanged(g);
    busy_ = false;
    if (!renamed.empty()) markDirty();
    regenerateNow();
}

void GraphPanel::levelChanged() {
    const QString p = levelGraphPath();
    if (p.isEmpty() || p == shownLevel_) return;
    const bool followable = (path_.isEmpty() && !dirty_) || (!shownLevel_.isEmpty() && path_ == shownLevel_);
    if (!followable) return;   // the user is working on another graph: keep it
    if (dirty_ && !path_.isEmpty()) { QString e; saveFile(path_, &e); }
    openLevelGraph();
}

QString GraphPanel::scriptClassFor(const QString& levelClass) {
    static const QMap<QString, QString> table = {
        {QStringLiteral("func_door"), QStringLiteral("Door")},
        {QStringLiteral("trigger"), QStringLiteral("Trigger")},
        {QStringLiteral("triggerOnce"), QStringLiteral("Trigger")},
        {QStringLiteral("trigger_damage"), QStringLiteral("Trigger")},
        {QStringLiteral("counter"), QStringLiteral("Counter")},
        {QStringLiteral("spawner"), QStringLiteral("Spawner")},
        {QStringLiteral("destructible"), QStringLiteral("Destructible")},
    };
    return table.value(levelClass, QStringLiteral("Entity"));
}

void GraphPanel::applyEntityInfo(const QString& nodeGuid, const EntityInfo& info) {
    rgraph::Node* n = doc_->FindNode(nodeGuid.toStdString());
    if (!n || n->kind != "entity.ref") return;
    n->props["id"] = info.levelId.toStdString();
    n->props["class"] = scriptClassFor(info.levelClass).toStdString();
    n->title = (info.name.isEmpty() ? info.levelClass : info.name).toStdString();
    busy_ = true;
    model_->nodeChanged(nodeGuid.toStdString());
    busy_ = false;
    markDirty();
}

QString GraphPanel::addSelectedEntity(QString* error) {
    EntityInfo info;
    if (!pickEntity || !pickEntity(info) || info.levelId.isEmpty()) {
        if (error) *error = tr("Select one entity in the 3D view first.");
        return QString();
    }
    for (const rgraph::Node& m : doc_->nodes)   // already there: select it instead of adding a second reference
        if (m.kind == "entity.ref" && m.Prop("id") == info.levelId.toStdString()) {
            selectNode(QString::fromStdString(m.guid));
            return QString::fromStdString(m.guid);
        }
    const QString guid = addNode(QStringLiteral("entity.ref"), {});
    if (guid.isEmpty()) { if (error) *error = tr("Could not add the node."); return QString(); }
    applyEntityInfo(guid, info);
    selectNode(guid);
    return guid;
}

QString GraphPanel::graphPathIn(const QString& root) const {
    const QFileInfo fi(path_);
    if (!root.isEmpty() && !path_.isEmpty()) {
        const QString rel = QDir(root).relativeFilePath(fi.absoluteFilePath());
        if (!rel.startsWith(QStringLiteral("..")) && !QDir::isAbsolutePath(rel)) return rel;
    }
    return QStringLiteral("scripts/") + fi.fileName();
}

QString GraphPanel::graphPathInGame() const { return graphPathIn(gameRoot ? gameRoot() : QString()); }

std::vector<std::pair<std::string, std::string>> GraphPanel::levelKeyvalues() const {
    std::vector<std::pair<std::string, std::string>> kv;
    kv.emplace_back("graph", graphPathInGame().toStdString());
    for (const rgraph::Variable& v : doc_->variables)
        if (v.expose && !v.defaultText.empty()) kv.emplace_back("var_" + v.symbol, v.defaultText);
    return kv;
}

bool GraphPanel::placeInLevelNow(QString* error) {
    const auto fail = [error](const QString& m) { if (error) *error = m; return false; };
    if (!placeInLevel) return fail(tr("No level is open"));
    if (path_.isEmpty()) return fail(tr("Save the graph first (the entity names the graph file)"));
    QString saveErr;
    if (!saveFile(path_, &saveErr)) return fail(saveErr.isEmpty() ? tr("Save failed") : saveErr);
    if (!placeInLevel(levelKeyvalues())) return fail(tr("The level refused the entity"));
    if (error) *error = tr("logic_graph placed (graph %1)").arg(QString::fromStdString(levelKeyvalues().front().second));
    return true;
}

// Like placeInLevelNow, but the graph goes to the selected logic_graph entity instead of a new one (DX.8c).
bool GraphPanel::assignToSelectedNow(QString* error) {
    const auto fail = [error](const QString& m) { if (error) *error = m; return false; };
    if (!assignToSelected) return fail(tr("No level is open"));
    if (path_.isEmpty()) return fail(tr("Save the graph first (the entity names the graph file)"));
    QString saveErr;
    if (!saveFile(path_, &saveErr)) return fail(saveErr.isEmpty() ? tr("Save failed") : saveErr);
    for (const auto& [key, value] : levelKeyvalues()) {
        if (key != "graph") continue;
        if (!assignToSelected(value)) return fail(tr("The level refused the entity"));
        if (error) *error = tr("Assigned to the selected entity (graph %1)").arg(QString::fromStdString(value));
        return true;
    }
    return fail(tr("The graph has no path"));
}

int GraphPanel::loadFaultsFile(const QString& path, QString* error) {
    std::string text;
    if (!readFile(path, text, error)) return -1;
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(text), &pe);
    if (!doc.isArray()) { if (error) *error = tr("not a faults file: %1").arg(pe.errorString()); return -1; }
    faults_.clear();
    for (const QJsonValue& v : doc.array()) {
        const QJsonObject o = v.toObject();
        rgraph::Diagnostic d;
        d.severity = rgraph::Diagnostic::Severity::Error;
        d.nodeGuid = o.value(QStringLiteral("node")).toString().toStdString();
        if (!d.nodeGuid.empty() && !doc_->FindNode(d.nodeGuid)) d.nodeGuid.clear();   // a node deleted since the run
        d.message = (tr("at run time (line %1): ").arg(o.value(QStringLiteral("line")).toInt()) + o.value(QStringLiteral("message")).toString()).toStdString();
        faults_.push_back(std::move(d));
    }
    regenerateNow();
    return static_cast<int>(faults_.size());
}

int GraphPanel::loadTraceFile(const QString& path, QString* error) {
    std::string text;
    if (!readFile(path, text, error)) return -1;
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(text), &pe);
    if (!doc.isObject()) { if (error) *error = tr("not a trace file: %1").arg(pe.errorString()); return -1; }
    trace_.clear();
    const QJsonObject o = doc.object();
    for (auto it = o.begin(); it != o.end(); ++it)
        if (doc_->FindNode(it.key().toStdString())) trace_[it.key().toStdString()] = static_cast<unsigned long long>(it.value().toDouble());   // a node deleted since the run is skipped
    regenerateNow();
    return static_cast<int>(trace_.size());
}

void GraphPanel::clearFaults() {
    faults_.clear();
    regenerateNow();
}

bool GraphPanel::publishScript(const QString& root, QString* error) {
    if (path_.isEmpty() || root.isEmpty()) return true;
    regenerateNow();
    if (!gen_.ok) { if (error) *error = tr("the graph has errors: the script was not published"); return false; }
    // the graph file lives in the game folder (copied there when it was saved elsewhere); the compiled, traced script goes beside it
    const QDir dir(root);
    const QString rel = graphPathIn(root);
    const QString graphDest = dir.filePath(rel);
    if (QFileInfo(graphDest).absoluteFilePath() != QFileInfo(path_).absoluteFilePath()) {
        if (!dir.mkpath(QFileInfo(rel).path())) { if (error) *error = tr("cannot create the folder of %1").arg(graphDest); return false; }
        QFile::remove(graphDest);
        if (!QFile::copy(path_, graphDest)) { if (error) *error = tr("cannot copy the graph to %1").arg(graphDest); return false; }
    }
    QString compiled = graphDest;
    if (compiled.endsWith(QStringLiteral(".rgraph.json"))) compiled.chop(12);
    else compiled = QFileInfo(compiled).path() + QLatin1Char('/') + QFileInfo(compiled).completeBaseName();
    return writeFile(compiled + QStringLiteral(".g.rscript"), rgraph::Generate(*doc_, lib_, true).source, error);
}

QString GraphPanel::apiFile() const {
    QStringList c;
    if (apiFileSetting) c << apiFileSetting();
    if (gameRoot && !gameRoot().isEmpty()) c << QDir(gameRoot()).filePath(QStringLiteral("script_api.json"));
    if (gameWorkingDir && !gameWorkingDir().isEmpty()) c << QDir(gameWorkingDir()).filePath(QStringLiteral("GameData/script_api.json"));
    if (gameExe && !gameExe().isEmpty()) {
        const QDir exeDir = QFileInfo(gameExe()).absoluteDir();
        c << exeDir.filePath(QStringLiteral("GameData/script_api.json")) << exeDir.filePath(QStringLiteral("../GameData/script_api.json"));
    }
    for (const QString& p : c) if (!p.isEmpty() && QFileInfo::exists(p)) return QFileInfo(p).absoluteFilePath();
    return QString();
}

bool GraphPanel::refreshApi() {
    if (!gameRoot) return false;
    const QString found = apiFile();
    // no API file yet, or the game was rebuilt since: ask the game for it (headless, it writes the file and exits); picked up on a later tick
    const QFileInfo exe(gameExe ? gameExe() : QString());
    const QString target = found.isEmpty() ? QDir(gameRoot()).filePath(QStringLiteral("script_api.json")) : found;
    const QFileInfo fi(target);
    if (exe.exists() && (!fi.exists() || exe.lastModified() > fi.lastModified()) && exe.lastModified().toMSecsSinceEpoch() != dumpedFor_) {
        dumpedFor_ = exe.lastModified().toMSecsSinceEpoch();
        if (QProcess::startDetached(exe.absoluteFilePath(), {QStringLiteral("--dump-script-api"), fi.absoluteFilePath()}, exe.absolutePath()))
            status_->setText(tr("Reading the game's API ..."));
    }
    if (found.isEmpty()) return false;
    const qint64 stamp = fi.lastModified().toMSecsSinceEpoch() ^ (fi.size() << 1) ^ qHash(found);
    if (stamp == apiStamp_) return false;
    QString err;
    if (!loadApiFile(found, &err)) { status_->setText(tr("Cannot read the script API: %1").arg(err)); return false; }
    apiStamp_ = stamp;
    return true;
}

void GraphPanel::findApiDialog() {
    const QString p = QFileDialog::getOpenFileName(this, tr("The game's script API (script_api.json) or the game itself"), gameWorkingDir ? gameWorkingDir() : QString(),
                                                   tr("Script API or game (script_api.json *.exe);;All files (*)"));
    if (p.isEmpty()) return;
    if (p.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)) {   // the game: it writes the API into this folder
        const QString out = QDir(gameRoot ? gameRoot() : QFileInfo(p).absolutePath()).filePath(QStringLiteral("script_api.json"));
        if (QProcess::execute(p, {QStringLiteral("--dump-script-api"), out}) != 0 || !QFileInfo::exists(out)) {
            status_->setText(tr("%1 did not write its API").arg(QFileInfo(p).fileName()));
            return;
        }
        if (rememberApiFile) rememberApiFile(out);
    } else if (rememberApiFile) {
        rememberApiFile(p);
    }
    apiStamp_ = -1;
    if (!refreshApi()) { QString err; if (!loadApiFile(p.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive) ? apiFile() : p, &err)) status_->setText(err); }
}

bool GraphPanel::loadApiFile(const QString& path, QString* error) {
    std::string text;
    if (!readFile(path, text, error)) return false;
    std::string err;
    if (!lib_.LoadFunctionsJson(text, &err)) { if (error) *error = QString::fromStdString(err); return false; }
    refreshPalette();
    regenerateNow();
    return true;
}

bool GraphPanel::maybeSave() {
    if (!dirty_) return true;
    if (isLevelGraph()) { QString e; return saveFile(path_, &e); }   // the level graph saves itself: no question
    const auto r = QMessageBox::question(this, tr("Graph"), tr("Save changes to the graph?"), QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (r == QMessageBox::Cancel) return false;
    if (r == QMessageBox::Save) saveDialog(false);
    return !dirty_ || r == QMessageBox::Discard;
}

void GraphPanel::openDialog() {
    if (!maybeSave()) return;
    const QString p = QFileDialog::getOpenFileName(this, tr("Open graph"), path_, tr("Graphs (*.rgraph.json);;All files (*)"));
    QString err;
    if (!p.isEmpty() && !openFile(p, &err)) QMessageBox::warning(this, tr("Graph"), tr("Cannot open %1: %2").arg(p, err));
}

void GraphPanel::saveDialog(bool as) {
    QString p = path_;
    if (p.isEmpty() || as) {
        p = QFileDialog::getSaveFileName(this, tr("Save graph"), p.isEmpty() ? QStringLiteral("graph.rgraph.json") : p, tr("Graphs (*.rgraph.json)"));
        if (p.isEmpty()) return;
        if (!p.endsWith(QStringLiteral(".rgraph.json"))) p += QStringLiteral(".rgraph.json");
    }
    QString err;
    if (!saveFile(p, &err)) QMessageBox::warning(this, tr("Graph"), tr("Cannot save %1: %2").arg(p, err));
}

// ---- scripted editing (tests and automation) -----------------------------------------------------------------------------------------

QString GraphPanel::addNode(const QString& kind, const QMap<QString, QString>& props, QPointF offset) {
    for (rgraph::PaletteEntry e : lib_.Palette(*doc_)) {
        if (e.kind != kind.toStdString()) continue;
        bool match = true;
        for (auto it = props.begin(); it != props.end(); ++it) {
            auto f = e.props.find(it.key().toStdString());
            if (f == e.props.end() || f->second != it.value().toStdString()) match = false;
        }
        if (!match) continue;
        const QPointF c = view_->mapToScene(view_->viewport()->rect().center()) + offset;
        const QtNodes::NodeId id = model_->addPaletteNode(e, c);
        return QString::fromStdString(model_->guidOf(id));
    }
    return {};
}

bool GraphPanel::connectPins(const QString& fromGuid, const QString& fromPin, const QString& toGuid, const QString& toPin) {
    const rgraph::Node* a = doc_->FindNode(fromGuid.toStdString());
    const rgraph::Node* b = doc_->FindNode(toGuid.toStdString());
    if (!a || !b) return false;
    QtNodes::ConnectionId c{model_->idOf(a->guid), QtNodes::InvalidPortIndex, model_->idOf(b->guid), QtNodes::InvalidPortIndex};
    unsigned o = 0, i = 0;
    for (const rgraph::PinInfo& p : lib_.PinsOf(*a, *doc_)) if (!p.input) { if (p.name == fromPin.toStdString()) c.outPortIndex = o; ++o; }
    for (const rgraph::PinInfo& p : lib_.PinsOf(*b, *doc_)) if (p.input) { if (p.name == toPin.toStdString()) c.inPortIndex = i; ++i; }
    if (c.outPortIndex == QtNodes::InvalidPortIndex || c.inPortIndex == QtNodes::InvalidPortIndex) return false;
    if (!model_->connectionPossible(c)) return false;
    scene_->undoStack().push(new QtNodes::ConnectCommand(scene_.get(), c));   // undoable; a replaced wire comes back on undo
    return true;
}

} // namespace native::graph
