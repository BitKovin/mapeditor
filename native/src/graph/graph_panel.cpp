#include "graph/graph_panel.h"

#include "graph/graph_scene.h"
#include "graph/palette_widget.h"
#include "graph/rgraph_model.h"

#include <cmath>
#include <QtNodes/internal/GraphicsView.hpp>
#include <QtNodes/internal/GraphicsViewStyle.hpp>
#include <QtNodes/internal/StyleCollection.hpp>
#include "graph/graph_minimap.h"
#include <QtNodes/internal/NodeGraphicsObject.hpp>

#include <QApplication>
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
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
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

namespace {

bool readFile(const QString& path, std::string& out, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) { if (error) *error = f.errorString(); return false; }
    out = f.readAll().toStdString();
    return true;
}

bool writeFile(const QString& path, const std::string& text, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) { if (error) *error = f.errorString(); return false; }
    f.write(text.data(), static_cast<qint64>(text.size()));
    return true;
}

QString newGraphId() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }

const char* const kTypes[] = {"bool", "int32", "float", "double", "string", "int64"};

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
    button(tr("New"), [this] { if (maybeSave()) newGraph(); });
    button(tr("Open..."), [this] { openDialog(); });
    button(tr("Save"), [this] { saveDialog(false); });
    button(tr("Save As..."), [this] { saveDialog(true); });
    button(tr("Place in level"), [this] {
        QString err;
        if (!placeInLevelNow(&err)) status_->setText(err.isEmpty() ? tr("Could not place the entity") : err);
    })->setToolTip(tr("Save the graph and put a logic_graph entity that runs it into the level"));
    button(tr("Load faults"), [this] {
        QString p;
        if (gameRoot && !path_.isEmpty())
            p = QDir(gameRoot()).filePath(QStringLiteral("scripts/") + QFileInfo(path_).completeBaseName().section(QLatin1Char('.'), 0, 0) + QStringLiteral(".g.rscript.faults.json"));
        if (p.isEmpty() || !QFileInfo::exists(p)) p = QFileDialog::getOpenFileName(this, tr("Runtime faults"), p, tr("Faults (*.faults.json);;All files (*)"));
        if (p.isEmpty()) return;
        QString err;
        const int n = loadFaultsFile(p, &err);
        status_->setText(n < 0 ? err : (n == 0 ? tr("no runtime faults") : tr("%1 runtime fault(s) shown on the nodes").arg(n)));
    })->setToolTip(tr("Show the faults the game reported while running this graph's script"));
    button(tr("Load trace"), [this] {
        QString p;
        if (gameRoot && !path_.isEmpty())
            p = QDir(gameRoot()).filePath(QStringLiteral("scripts/") + QFileInfo(path_).completeBaseName().section(QLatin1Char('.'), 0, 0) + QStringLiteral(".g.rscript.trace.json"));
        if (p.isEmpty() || !QFileInfo::exists(p)) p = QFileDialog::getOpenFileName(this, tr("Execution trace"), p, tr("Traces (*.trace.json);;All files (*)"));
        if (p.isEmpty()) return;
        QString err;
        const int n = loadTraceFile(p, &err);
        status_->setText(n < 0 ? err : tr("%1 node(s) ran; the list shows how often").arg(n));
    })->setToolTip(tr("Show how often each node ran in the last Play (the published script counts them)"));
    button(tr("Group"), [this] { groupSelection(); })->setToolTip(tr("Collapse the selected nodes into one Subgraph node"));
    button(tr("Ungroup"), [this] { ungroupSelection(); })->setToolTip(tr("Expand the selected Subgraph node"));
    status_ = new QLabel(this);
    bar->addWidget(status_, 1);
    root->addLayout(bar);

    auto* split = new QSplitter(Qt::Horizontal, this);
    palette_ = new PaletteWidget(split);
    palette_->setMinimumWidth(160);
    {   // canvas: the editor's neutral dark grey (between darkTokens bg1 and bg2), lighter fine grid, darker coarse grid; nodes are darker than the ground
        QtNodes::GraphicsViewStyle gv;
        gv.BackgroundColor = QColor(37, 38, 41);
        gv.FineGridColor = QColor(43, 44, 48);
        gv.CoarseGridColor = QColor(25, 26, 29);
        QtNodes::StyleCollection::setGraphicsViewStyle(gv);
    }
    view_ = new QtNodes::GraphicsView(split);
    new GraphMiniMap(view_);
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
    diagList_ = new QListWidget(srcHost);
    diagList_->setMaximumHeight(140);
    srcLay->addWidget(source_, 1);
    srcLay->addWidget(diagList_);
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
    split->addWidget(palette_);
    split->addWidget(view_);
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
    connect(apiTimer_, &QTimer::timeout, this, [this] { if (isVisible()) refreshApi(); });
    apiTimer_->start();
}

void GraphPanel::rebuildScene() {
    scene_.reset();
    model_.reset();
    model_ = std::make_unique<RGraphModel>(*doc_, lib_);
    scene_ = std::make_unique<GraphScene>(*model_);
    scene_->paletteSource = [this] { return lib_.Palette(*doc_); };
    view_->setScene(scene_.get());
    const auto touch = [this] { if (!busy_) markDirty(); };
    connect(model_.get(), &QtNodes::AbstractGraphModel::nodeCreated, this, touch);
    connect(model_.get(), &QtNodes::AbstractGraphModel::nodeDeleted, this, touch);
    connect(model_.get(), &QtNodes::AbstractGraphModel::connectionCreated, this, touch);
    connect(model_.get(), &QtNodes::AbstractGraphModel::connectionDeleted, this, touch);
    connect(model_.get(), &QtNodes::AbstractGraphModel::nodePositionUpdated, this, [this] { if (!busy_) { dirty_ = true; Q_EMIT changed(); } });
    connect(scene_.get(), &QGraphicsScene::selectionChanged, this, [this] { onSelectionChanged(); });
    connect(scene_.get(), &QtNodes::BasicGraphicsScene::nodeDoubleClicked, this, [this] { tabs_->setCurrentIndex(0); });
}

void GraphPanel::newGraph() {
    doc_ = std::make_unique<rgraph::Document>();
    doc_->id = newGraphId().toStdString();
    doc_->name = "Untitled";
    doc_->includes = {};
    path_.clear();
    rebuildScene();
    // a new graph starts with an On Start node, the usual entry
    for (const rgraph::PaletteEntry& e : lib_.Palette(*doc_)) if (e.kind == "event.start") { model_->addPaletteNode(e, QPointF(0, 0)); break; }
    dirty_ = false;
    refreshPalette();
    refreshVariables();
    refreshProperties();
    regenerateNow();
}

void GraphPanel::refreshPalette() { palette_->setEntries(lib_.Palette(*doc_)); }

void GraphPanel::markDirty() {
    dirty_ = true;
    regenTimer_->start();
    Q_EMIT changed();
}

void GraphPanel::regenerateNow() {
    regenTimer_->stop();
    gen_ = rgraph::Generate(*doc_, lib_);
    source_->setPlainText(QString::fromStdString(gen_.source));
    diagList_->clear();
    std::vector<rgraph::Diagnostic> shown = gen_.diagnostics;
    shown.insert(shown.end(), faults_.begin(), faults_.end());
    for (const rgraph::Diagnostic& d : shown) {
        const bool err = d.severity == rgraph::Diagnostic::Severity::Error;
        QString where;
        if (const rgraph::Node* n = doc_->FindNode(d.nodeGuid)) where = QString::fromStdString(n->title.empty() ? n->symbol : n->title) + QStringLiteral(": ");
        auto* it = new QListWidgetItem((err ? QStringLiteral("error: ") : QStringLiteral("warning: ")) + where + QString::fromStdString(d.message), diagList_);
        it->setData(Qt::UserRole, QString::fromStdString(d.nodeGuid));
        if (!d.fixNode.empty()) {
            it->setData(Qt::UserRole + 1, QString::fromStdString(d.fixNode));
            it->setData(Qt::UserRole + 2, QString::fromStdString(d.fixPin));
            it->setText(it->text() + tr("   [double-click: promote to variable]"));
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
    status_->setText(QStringLiteral("%1%2   %3")
                         .arg(path_.isEmpty() ? tr("(unsaved)") : QFileInfo(path_).fileName(), dirty_ ? QStringLiteral(" *") : QString(),
                              gen_.ok ? tr("%1 warning(s)").arg(diagnosticCount()) : tr("errors: %1").arg(diagnosticCount())));
    busy_ = true;
    model_->setDiagnostics(shown);
    busy_ = false;
    tabs_->setTabText(2, gen_.ok ? tr("Source") : tr("Source (!)"));
}

int GraphPanel::diagnosticCount() const { return static_cast<int>(gen_.diagnostics.size()); }
QString GraphPanel::sourceText() const { return QString::fromStdString(gen_.source); }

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
        if (rgraph::Node* x = doc_->FindNode(guid)) { x->title = title->text().toStdString(); markDirty(); model_->nodeChanged(guid); }
    });
    propsForm_->addRow(tr("Title"), title);
    propsForm_->addRow(tr("Code name"), new QLabel(QString::fromStdString(n->symbol), propsHost_));
    propsForm_->addRow(tr("Kind"), new QLabel(QString::fromStdString(n->kind), propsHost_));

    const auto setProp = [this, guid](const std::string& key, const std::string& value, bool pinsChange) {
        if (rgraph::Node* x = doc_->FindNode(guid)) {
            x->props[key] = value;
            markDirty();
            if (key == "params" || key == "returns") {   // Call nodes take their inputs from the event's parameters
                std::vector<std::string> calls;
                for (const rgraph::Node& m : doc_->nodes) if (m.kind == "flow.call") calls.push_back(m.guid);
                busy_ = true;
                for (const std::string& g : calls) model_->nodeChanged(g);
                busy_ = false;
            }
            if (pinsChange) { busy_ = true; model_->nodeChanged(guid); selectNode(QString::fromStdString(guid)); busy_ = false; refreshProperties(); }
        }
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
        auto* cls = new QLineEdit(QString::fromStdString(n->Prop("class", "Entity")), propsHost_);
        connect(cls, &QLineEdit::editingFinished, this, [setProp, cls] { setProp("class", cls->text().trimmed().toStdString(), true); });
        propsForm_->addRow(tr("Class"), cls);
        auto* id = new QLineEdit(QString::fromStdString(n->Prop("id")), propsHost_);
        connect(id, &QLineEdit::editingFinished, this, [setProp, id] { setProp("id", id->text().trimmed().toStdString(), false); });
        propsForm_->addRow(tr("Level id"), id);
        auto* pick = new QPushButton(tr("Use selected entity"), propsHost_);
        pick->setEnabled(static_cast<bool>(pickEntity));
        connect(pick, &QPushButton::clicked, this, [this, setProp, id] {
            QString v;
            if (pickEntity && pickEntity(v)) { id->setText(v); setProp("id", v.toStdString(), false); }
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

void GraphPanel::addVariable() {
    rgraph::Variable v;
    int i = static_cast<int>(doc_->variables.size()) + 1;
    do { v.symbol = "Variable" + std::to_string(i++); } while (doc_->FindVariable(v.symbol));
    v.type = "int32";
    v.defaultText = "0";
    doc_->variables.push_back(v);
    refreshVariables();
    refreshPalette();
    markDirty();
}

QString GraphPanel::promoteToVariable(const QString& guid, const QString& pin) {
    const std::string sym = rgraph::PromoteToVariable(*doc_, lib_, guid.toStdString(), pin.toStdString());
    if (sym.empty()) return {};
    busy_ = true;
    model_->reset();   // the scene is rebuilt from the document
    busy_ = false;
    refreshVariables();
    refreshPalette();
    markDirty();
    regenerateNow();
    return QString::fromStdString(sym);
}

void GraphPanel::addNodeUndoable(const rgraph::PaletteEntry& e) {
    // the middle of the view, moved aside (one node width) while another node already sits there (otherwise a new node hides the one under it)
    QPointF pos = view_->mapToScene(view_->viewport()->rect().center());
    for (bool moved = true; moved;) {
        moved = false;
        for (const rgraph::Node& n : doc_->nodes)
            if (std::abs(n.x - pos.x()) < 150 && std::abs(n.y - pos.y()) < 60) { pos += QPointF(180, 30); moved = true; break; }
    }
    scene_->addEntry(e, pos);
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
    refreshVariables();
    refreshPalette();
    markDirty();
}

void GraphPanel::variableEdited(int row, int col) {
    if (busy_ || row < 0 || static_cast<size_t>(row) >= doc_->variables.size()) return;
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
    rebuildScene();
    dirty_ = false;
    refreshPalette();
    refreshVariables();
    refreshProperties();
    regenerateNow();
    view_->centerScene();
    return true;
}

bool GraphPanel::saveFile(const QString& path, QString* error) {
    regenerateNow();
    if (doc_->name.empty() || doc_->name == "Untitled") doc_->name = QFileInfo(path).baseName().section('.', 0, 0).toStdString();
    if (!writeFile(path, doc_->ToJson().Dump(2), error)) return false;
    path_ = path;
    // <name>.rgraph.json -> <name>.g.rscript next to it, only when the graph generates cleanly: a broken graph must not overwrite a good file
    if (gen_.ok) {
        QString base = QFileInfo(path).fileName();
        base = base.section('.', 0, 0);
        const QString out = QFileInfo(path).dir().filePath(base + QStringLiteral(".g.rscript"));
        if (!writeFile(out, gen_.source, error)) return false;
    }
    dirty_ = false;
    regenerateNow();
    return true;
}

// The graph file's path inside the game folder (the folder the level editor and the game share): where it already lives, or scripts/<name>.rgraph.json
// (publishScript copies it there). The entity names this file; the game derives the compiled script from it (<name>.g.rscript beside it).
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

bool GraphPanel::refreshApi() {
    if (!gameRoot) return false;
    const QFileInfo fi(QDir(gameRoot()).filePath(QStringLiteral("script_api.json")));
    if (!fi.exists()) return false;
    const qint64 stamp = fi.lastModified().toMSecsSinceEpoch() ^ (fi.size() << 1);
    if (stamp == apiStamp_) return false;
    QString err;
    if (!loadApiFile(fi.absoluteFilePath(), &err)) { status_->setText(tr("Cannot read the script API: %1").arg(err)); return false; }
    apiStamp_ = stamp;
    return true;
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
    model_->addConnection(c);
    return true;
}

} // namespace native::graph
