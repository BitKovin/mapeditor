// ui/place_panel -- see place_panel.h.
#include "ui/place_panel.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDirIterator>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QStatusBar>
#include <QPainter>
#include <QPixmap>
#include <QPolygonF>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <iterator>

#include "core/entdef.h"
#include "scene/point_box.h"
#include "tools/prefab_preview.h"
#include "ui/icons.h"
#include "ui/main_window.h"

namespace native::ui {

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

struct Starter {
    const char* classname;
    const char* label;
    const char* sub;
};

// With no entity definitions: the built-in starter list (the Shell's ENTITIES / LIGHTS).
const Starter kEntities[] = {
    {"info_player_start", "Player Start", ""}, {"info_player_deathmatch", "Deathmatch Spawn", ""}, {"info_notnull", "Info Notnull", ""},
    {"target_position", "Target Position", ""}, {"misc_model", "Model", ""},
};
const Starter kLights[] = {
    {"light_point", "Point Light", "shines in every direction"}, {"light_spot", "Spot Light", "a cone along its arrow"},
    {"light_directional", "Directional Light", "the sun: parallel rays"}, {"light_rect", "Rect Light", "a width x height panel"},
    {"light_sky", "Sky Light", "the upper hemisphere"},
};

bool isModernLight(const std::string& name) {
    for (const Starter& l : kLights)
        if (name == l.classname) return true;
    return false;
}

bool isLightClass(const std::string& name) {
    std::string l = name;
    for (char& c : l) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return l.rfind("light", 0) == 0;
}

struct ShapeEntry {
    tools::ShapeId id;
    const char* label;
    const char* key;
};
const ShapeEntry kShapes[] = {
    {tools::ShapeId::Box, "Box", "B"},       {tools::ShapeId::Cylinder, "Cylinder", ""}, {tools::ShapeId::Wedge, "Wedge", ""},
    {tools::ShapeId::Arch, "Arch", ""},      {tools::ShapeId::Stairs, "Stairs", ""},     {tools::ShapeId::Sphere, "Sphere", ""},
    {tools::ShapeId::Polygon, "Polygon", ""}, {tools::ShapeId::Points, "Points", ""},
};

QIcon boxPicture(const scene::Box& box, const std::optional<std::array<double, 3>>& color) {
    constexpr int kPx = 56;   // drawn at twice the list's size, so it stays sharp on a scaled screen
    const tools::IconModel m = tools::boxIcon(box, color, kPx);
    QPixmap pm(kPx, kPx);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    for (const tools::IconPoly& poly : m.polys) {
        QPolygonF shape;
        for (const auto& q : poly.points) shape << QPointF(q[0], q[1]);
        p.setPen(QPen(QColor(255, 255, 255, 140), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(QColor::fromRgbF(static_cast<float>(poly.color[0]), static_cast<float>(poly.color[1]), static_cast<float>(poly.color[2])));
        p.drawPolygon(shape);
    }
    p.end();
    return QIcon(pm);
}

enum ParamRow { RowSides, RowSteps, RowSegments, RowRings, RowSmooth, RowArchSegments, RowArchThickness, RowTurn };

} // namespace

PlacePanel::PlacePanel(MainWindow& window, QWidget* parent) : QWidget(parent), win_(window) {
    setObjectName(QStringLiteral("placePanel"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    tabs_ = new QTabWidget(this);
    tabs_->setObjectName(QStringLiteral("placeTabs"));
    layout->addWidget(tabs_);

    auto* shapes = new QWidget;
    buildShapes(shapes);
    tabs_->addTab(shapes, QStringLiteral("Shapes"));
    refreshTooltips();
    QObject::connect(&win_, &MainWindow::keymapChanged, this, [this] { refreshTooltips(); });

    auto* prefabPage = new QWidget;
    auto* pl = new QVBoxLayout(prefabPage);
    pl->setContentsMargins(0, 4, 0, 0);
    auto* top = new QHBoxLayout;
    prefabFilter_ = new QLineEdit;
    prefabFilter_->setObjectName(QStringLiteral("prefabFilter"));
    prefabFilter_->setPlaceholderText(QStringLiteral("Filter prefabs…"));
    auto* refresh = new QPushButton(QStringLiteral("↻"));
    refresh->setObjectName(QStringLiteral("prefabRescan"));
    refresh->setToolTip(QStringLiteral("Rescan the prefab folder"));
    refresh->setFixedWidth(28);
    top->addWidget(prefabFilter_, 1);
    top->addWidget(refresh);
    pl->addLayout(top);
    prefabs_ = new QListWidget;
    prefabs_->setObjectName(QStringLiteral("prefabList"));
    pl->addWidget(prefabs_, 1);
    prefabInfo_ = new QLabel;
    prefabInfo_->setWordWrap(true);
    prefabInfo_->setEnabled(false);
    pl->addWidget(prefabInfo_);
    tabs_->addTab(prefabPage, QStringLiteral("Prefabs"));

    auto* entityPage = new QWidget;
    auto* el = new QVBoxLayout(entityPage);
    el->setContentsMargins(0, 4, 0, 0);
    entityFilter_ = new QLineEdit;
    entityFilter_->setObjectName(QStringLiteral("entityFilter"));
    entityFilter_->setPlaceholderText(QStringLiteral("Filter entities…"));
    el->addWidget(entityFilter_);
    entities_ = new QListWidget;
    entities_->setObjectName(QStringLiteral("entityList"));
    entities_->setIconSize(QSize(28, 28));
    el->addWidget(entities_, 1);
    tabs_->addTab(entityPage, QStringLiteral("Entities"));

    lights_ = new QListWidget;
    lights_->setObjectName(QStringLiteral("lightList"));
    lights_->setIconSize(QSize(28, 28));
    tabs_->addTab(lights_, QStringLiteral("Lights"));

    auto* decals = new QWidget;
    buildDecals(decals);
    tabs_->addTab(decals, QStringLiteral("Decals"));

    // a click adds the thing where the camera looks
    for (QListWidget* list : {entities_, lights_, prefabs_}) list->viewport()->installEventFilter(this);   // drag out of a list: see eventFilter
    QObject::connect(entities_, &QListWidget::itemClicked, this, [this](QListWidgetItem* it) {
        const std::string cls = it->data(Qt::UserRole).toString().toStdString();
        const auto kv = keyvalues_.find(cls);
        win_.placeEntity(cls, kv == keyvalues_.end() ? std::vector<std::pair<std::string, std::string>>{} : kv->second);
    });
    QObject::connect(lights_, &QListWidget::itemClicked, this, [this](QListWidgetItem* it) { win_.placeEntity(it->data(Qt::UserRole).toString().toStdString()); });
    QObject::connect(prefabs_, &QListWidget::itemClicked, this, [this](QListWidgetItem* it) { win_.placePrefab(it->data(Qt::UserRole).toString().toStdString()); });
    QObject::connect(entityFilter_, &QLineEdit::textChanged, this, [this](const QString& t) { fillEntityList(entities_, entityClasses_, t); });
    QObject::connect(prefabFilter_, &QLineEdit::textChanged, this, [this] { drawPrefabs(); });
    QObject::connect(refresh, &QPushButton::clicked, this, [this] { rescanPrefabs(); });
    prefabs_->setIconSize(QSize(40, 40));
    iconTimer_.setSingleShot(true);
    iconTimer_.setInterval(0);
    QObject::connect(&iconTimer_, &QTimer::timeout, this, [this] {
        makeNextIcon();
        if (!iconQueue_.empty()) iconTimer_.start();
    });
    QObject::connect(&win_, &MainWindow::entityDefinitionsChanged, this, [this] {
        rebuildClasses();
        rescanPrefabs();
    });
    QObject::connect(&win_, &MainWindow::prefabFileWritten, this, [this] { rescanPrefabs(); });
    QObject::connect(&win_, &MainWindow::toolChanged, this, [this] { syncShape(); });
    QTimer::singleShot(0, this, [this] {   // the window is still being built: the lists are filled when it is up
        rebuildClasses();
        rescanPrefabs();
        syncShape();
    });
}

PlacePanel::~PlacePanel() = default;

// ---- prefab pictures -----------------------------------------------------------------------------------------------------------------

QIcon PlacePanel::prefabIcon(const std::string& file) const {
    const auto it = icons_.find(file);
    return it == icons_.end() ? QIcon() : it->second;
}

void PlacePanel::applyIcon(const std::string& file) {
    const auto icon = icons_.find(file);
    if (icon == icons_.end()) return;
    for (int i = 0; i < prefabs_->count(); ++i) {
        QListWidgetItem* it = prefabs_->item(i);
        if (it->data(Qt::UserRole).toString().toStdString() != file) continue;
        it->setIcon(icon->second);
        const auto tip = iconTips_.find(file);
        it->setToolTip(qs(file) + (tip == iconTips_.end() || tip->second.isEmpty() ? QString() : QStringLiteral("\n") + tip->second) + QStringLiteral("\nClick to add an instance"));
    }
}

void PlacePanel::makeNextIcon() {
    while (!iconQueue_.empty()) {
        const std::string file = iconQueue_.front();
        iconQueue_.pop_front();
        if (icons_.count(file)) continue;
        if (!previews_) previews_ = std::make_unique<tools::PrefabPreviews>(win_.assetsRoot());
        const tools::PreviewContent content = previews_->get(file);
        const core::EntityDefinitions* defs = win_.entityDefinitions();
        const scene::BoxOf boxOf = scene::classBoxes(defs);
        const tools::ColorOf colorOf = [defs](const std::string& name) -> std::optional<std::array<double, 3>> {
            const core::EntClass* c = defs ? defs->find(name) : nullptr;
            if (!c) return std::nullopt;
            return std::array<double, 3>{c->color[0], c->color[1], c->color[2]};
        };
        constexpr int kPx = 64;
        QIcon icon;
        QString tip;
        if (content.entities) {
            const tools::IconModel m = tools::iconOf(*content.entities, boxOf, colorOf, kPx, 3);
            if (!m.polys.empty()) {
                QPixmap pm(kPx, kPx);
                pm.fill(QColor(33, 37, 45));
                QPainter p(&pm);
                p.setRenderHint(QPainter::Antialiasing, true);
                for (const tools::IconPoly& poly : m.polys) {
                    QPolygonF shape;
                    for (const auto& q : poly.points) shape << QPointF(q[0], q[1]);
                    const QColor fill = QColor::fromRgbF(poly.color[0], poly.color[1], poly.color[2]);
                    p.setPen(QPen(fill.darker(160), 0.8));
                    p.setBrush(fill);
                    p.drawPolygon(shape);
                }
                p.end();
                icon = QIcon(pm);
                tip = QStringLiteral("%1 x %2 x %3 m (width x depth x height)")
                          .arg(m.bounds.max[0] - m.bounds.min[0], 0, 'g', 3)
                          .arg(m.bounds.max[2] - m.bounds.min[2], 0, 'g', 3)
                          .arg(m.bounds.max[1] - m.bounds.min[1], 0, 'g', 3);
            }
        } else {
            tip = QStringLiteral("No picture: ") + qs(content.error);
        }
        icons_[file] = icon;
        iconTips_[file] = tip;
        applyIcon(file);
        return;
    }
}

int PlacePanel::renderPrefabIcons(int limit) {
    int done = 0;
    while (!iconQueue_.empty() && (limit < 0 || done < limit)) {
        makeNextIcon();
        ++done;
    }
    return done;
}

// ---- shapes --------------------------------------------------------------------------------------------------------------------------

void PlacePanel::refreshTooltips() {
    shapeTips_.clear();
    for (size_t i = 0; i < shapeButtons_.size(); ++i) {
        const std::string keys = win_.keymap().displayText("shape.set", {{"shape", tools::shapeName(kShapes[i].id)}});
        QString tip = QString::fromLatin1(kShapes[i].label);
        if (!keys.empty()) tip += QStringLiteral(" (") + QString::fromStdString(keys) + QLatin1Char(')');
        tip += QStringLiteral(": drag on a surface (the start snaps to the grid), release, move for height, click. Shift = equal sides, Esc = cancel");
        shapeButtons_[i]->setToolTip(tip);
        shapeTips_.push_back(tip);
    }
    if (turn_) {
        const std::string keys = win_.keymap().displayText("shape.turn");
        turn_->setToolTip(QStringLiteral("Which way the shape faces in the box you draw (quarter turns about its height); editable later")
                          + (keys.empty() ? QString() : QStringLiteral(" - turn while drawing: ") + QString::fromStdString(keys)));
    }
}

void PlacePanel::buildShapes(QWidget* page) {
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(0, 4, 0, 0);
    auto* grid = new QGridLayout;
    auto* group = new QButtonGroup(page);
    group->setExclusive(true);
    int i = 0;
    for (const ShapeEntry& s : kShapes) {
        auto* b = new QToolButton;
        b->setObjectName(QStringLiteral("shape:") + QString::fromLatin1(tools::shapeName(s.id)));
        b->setText(QString::fromLatin1(s.label));
        b->setCheckable(true);
        b->setIcon(icon(tools::shapeName(s.id)));
        b->setIconSize(QSize(22, 22));
        b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        b->setProperty("card", true);   // a bordered tile (theme.cpp)
        b->setMinimumHeight(52);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        b->setToolTip(QString::fromLatin1(s.label) + QStringLiteral(": drag on a surface (the start snaps to the grid), release, move for height, click. Shift = equal sides, Esc = cancel"));
        group->addButton(b);
        grid->addWidget(b, i / 2, i % 2);
        shapeButtons_.push_back(b);
        const tools::ShapeId id = s.id;
        QObject::connect(b, &QToolButton::clicked, this, [this, id] {
            if (!syncing_) win_.setShape(id);
        });
        ++i;
    }
    v->addLayout(grid);

    auto* form = new QFormLayout;
    form->setContentsMargins(0, 8, 0, 0);
    const auto addRow = [&](ParamRow row, const QString& label, QWidget* w) {
        auto* holder = new QWidget;
        auto* h = new QHBoxLayout(holder);
        h->setContentsMargins(0, 0, 0, 0);
        h->addWidget(new QLabel(label));
        h->addWidget(w, 1);
        paramRows_[row] = holder;
        v->addWidget(holder);
    };
    (void)form;
    const auto spin = [&](ParamRow row, const char* name, const QString& label, int lo, int hi) {
        auto* s = new QSpinBox;
        s->setObjectName(QString::fromLatin1(name));
        s->setRange(lo, hi);
        s->setKeyboardTracking(false);
        addRow(row, label, s);
        QObject::connect(s, &QSpinBox::valueChanged, this, [this] { applyParams(); });
        return s;
    };
    sides_ = spin(RowSides, "param:sides", QStringLiteral("Sides"), 3, 64);
    steps_ = spin(RowSteps, "param:steps", QStringLiteral("Steps"), 2, 64);
    segments_ = spin(RowSegments, "param:segments", QStringLiteral("Segments"), 4, 32);
    rings_ = spin(RowRings, "param:rings", QStringLiteral("Rings"), 2, 16);
    smooth_ = new QCheckBox;
    smooth_->setObjectName(QStringLiteral("param:smooth"));
    smooth_->setToolTip(QStringLiteral("Mark the round edges smooth: the light bake and the export shade it round"));
    addRow(RowSmooth, QStringLiteral("Smooth"), smooth_);
    QObject::connect(smooth_, &QCheckBox::clicked, this, [this] { applyParams(); });
    archSegments_ = spin(RowArchSegments, "param:archSegments", QStringLiteral("Arch segments"), 3, 64);
    archThickness_ = new QDoubleSpinBox;
    archThickness_->setObjectName(QStringLiteral("param:archThickness"));
    archThickness_->setRange(0.05, 20);
    archThickness_->setSingleStep(0.05);
    archThickness_->setDecimals(2);
    archThickness_->setKeyboardTracking(false);
    addRow(RowArchThickness, QStringLiteral("Wall thickness (m)"), archThickness_);
    QObject::connect(archThickness_, &QDoubleSpinBox::valueChanged, this, [this] { applyParams(); });
    turn_ = new QComboBox;
    turn_->setObjectName(QStringLiteral("param:turn"));
    turn_->setToolTip(QStringLiteral("Which way the shape faces in the box you draw (quarter turns about its height); editable later"));
    for (int t = 0; t < 4; ++t) turn_->addItem(QString::number(t * 90) + QStringLiteral("°"), t);
    addRow(RowTurn, QStringLiteral("Orientation"), turn_);
    QObject::connect(turn_, &QComboBox::activated, this, [this](int) { applyParams(); });
    shapeHint_ = new QLabel;
    shapeHint_->setWordWrap(true);
    shapeHint_->setEnabled(false);
    v->addWidget(shapeHint_);
    v->addStretch(1);
}

void PlacePanel::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() != QEvent::PaletteChange && event->type() != QEvent::StyleChange) return;
    for (size_t i = 0; i < shapeButtons_.size() && i < std::size(kShapes); ++i) shapeButtons_[i]->setIcon(icon(tools::shapeName(kShapes[i].id)));
}

bool PlacePanel::eventFilter(QObject* watched, QEvent* event) {
    QListWidget* list = nullptr;
    for (QListWidget* l : {entities_, lights_, prefabs_})
        if (l && watched == l->viewport()) list = l;
    if (!list) return QWidget::eventFilter(watched, event);
    const auto type = event->type();
    if (type != QEvent::MouseButtonPress && type != QEvent::MouseMove && type != QEvent::MouseButtonRelease) return false;
    auto* me = static_cast<QMouseEvent*>(event);
    if (type == QEvent::MouseButtonPress) {
        pressList_ = nullptr;
        pressId_.clear();
        spawning_ = false;
        if (me->button() == Qt::LeftButton)
            if (const QListWidgetItem* it = list->itemAt(me->position().toPoint())) {
                pressList_ = list;
                pressId_ = it->data(Qt::UserRole).toString();
                pressPos_ = me->position().toPoint();
            }
        return false;
    }
    if (list != pressList_) return false;
    const auto dropOf = [this](const QListWidget* from) {   // what a drag from that list carries
        MainWindow::PlaceDrop drop;
        drop.id = pressId_.toStdString();
        drop.prefab = from == prefabs_;
        if (from == entities_)
            if (const auto kv = keyvalues_.find(drop.id); kv != keyvalues_.end()) drop.keyvalues = kv->second;
        return drop;
    };
    if (type == QEvent::MouseMove) {
        if (!spawning_ && (me->buttons() & Qt::LeftButton) && (me->position().toPoint() - pressPos_).manhattanLength() >= QApplication::startDragDistance()) {
            spawning_ = true;
            QGuiApplication::setOverrideCursor(Qt::DragCopyCursor);
        }
        if (spawning_) win_.dragPlaceable(me->globalPosition().toPoint(), dropOf(list));   // PG.12: the ghost follows
        return spawning_;
    }
    // the release
    if (!spawning_) {
        pressList_ = nullptr;
        return false;   // a click: the list's own itemClicked places it
    }
    spawning_ = false;
    pressList_ = nullptr;
    QGuiApplication::restoreOverrideCursor();
    win_.endDragPlaceable();
    const MainWindow::PlaceDrop drop = dropOf(list);
    if (!drop.id.empty() && !win_.dropPlaceable(me->globalPosition().toPoint(), drop)) win_.statusBar()->showMessage(QStringLiteral("Drop it on a viewport to place it"), 4000);
    return true;   // no click after a drag
}

void PlacePanel::buildDecals(QWidget* page) {
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(0, 4, 0, 0);
    auto* go = new QPushButton(QStringLiteral("Decal tool"));
    go->setObjectName(QStringLiteral("decalTool"));
    go->setCheckable(true);
    go->setToolTip(QStringLiteral("Click a surface to lay a decal on it. The texture is the one selected in the Textures dock (use one with an alpha channel)."));
    v->addWidget(go);
    const auto spin = [&](const char* name, const QString& label, double lo, double hi) {
        auto* row = new QWidget;
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        h->addWidget(new QLabel(label));
        auto* s = new QDoubleSpinBox;
        s->setObjectName(QString::fromLatin1(name));
        s->setRange(lo, hi);
        s->setDecimals(2);
        s->setSingleStep(0.05);
        h->addWidget(s, 1);
        v->addWidget(row);
        return s;
    };
    decalWidth_ = spin("decalWidth", QStringLiteral("Width (m)"), 0.05, 50);
    decalHeight_ = spin("decalHeight", QStringLiteral("Height (m)"), 0.05, 50);
    decalDepth_ = spin("decalDepth", QStringLiteral("Reach / depth (m)"), 0.05, 10);
    auto* hint = new QLabel(QStringLiteral("A decal is a projector entity: move, rotate or delete it like any entity. The surface it paints follows carving and prefabs."));
    hint->setWordWrap(true);
    hint->setEnabled(false);
    v->addWidget(hint);
    v->addStretch(1);
    QObject::connect(go, &QPushButton::clicked, this, [this] {
        win_.setTool(win_.tool() == MainWindow::Tool::Decal ? MainWindow::Tool::Select : MainWindow::Tool::Decal);
    });
    const auto apply = [this] {
        if (syncing_) return;
        win_.setDecalParams({decalWidth_->value(), decalHeight_->value(), decalDepth_->value()});
    };
    for (QDoubleSpinBox* s : {decalWidth_, decalHeight_, decalDepth_}) QObject::connect(s, &QDoubleSpinBox::valueChanged, this, apply);
    decalButton_ = go;
    syncDecals();
}

void PlacePanel::syncDecals() {
    if (!decalWidth_) return;
    syncing_ = true;
    const MainWindow::DecalParams& p = win_.decalParams();
    decalWidth_->setValue(p.width);
    decalHeight_->setValue(p.height);
    decalDepth_->setValue(p.depth);
    decalButton_->setChecked(win_.tool() == MainWindow::Tool::Decal);
    syncing_ = false;
}

void PlacePanel::syncShape() {
    syncDecals();
    syncing_ = true;
    const tools::ShapeParams& p = win_.shapeParams();
    const tools::ShapeId shape = win_.shape();
    for (size_t i = 0; i < shapeButtons_.size(); ++i) shapeButtons_[i]->setChecked(kShapes[i].id == shape && win_.tool() == MainWindow::Tool::Box);
    sides_->setValue(p.sides);
    steps_->setValue(p.steps);
    segments_->setValue(p.segments);
    rings_->setValue(p.rings);
    smooth_->setChecked(p.smooth);
    archSegments_->setValue(p.archSegments);
    archThickness_->setValue(p.archThickness);
    turn_->setCurrentIndex(std::clamp(p.turn, 0, 3));
    using S = tools::ShapeId;
    paramRows_[RowSides]->setVisible(shape == S::Cylinder);
    paramRows_[RowSteps]->setVisible(shape == S::Stairs);
    paramRows_[RowSegments]->setVisible(shape == S::Sphere);
    paramRows_[RowRings]->setVisible(shape == S::Sphere);
    paramRows_[RowSmooth]->setVisible(shape == S::Cylinder || shape == S::Sphere);
    paramRows_[RowArchSegments]->setVisible(shape == S::Arch);
    paramRows_[RowArchThickness]->setVisible(shape == S::Arch);
    paramRows_[RowTurn]->setVisible(shape != S::Box);
    shapeHint_->setText(shape == S::Box ? QString()
                        : QStringLiteral("%1%2").arg(shape == S::Stairs || shape == S::Arch ? QStringLiteral("Builds several convex brushes, so it can live in worldspawn. ") : QString(),
                                                     QStringLiteral("Its box is drawn like any brush: drag on a surface, release, move for the height, click.")));
    syncing_ = false;
}

void PlacePanel::applyParams() {
    if (syncing_) return;
    tools::ShapeParams p = win_.shapeParams();
    p.sides = sides_->value();
    p.steps = steps_->value();
    p.segments = segments_->value();
    p.rings = rings_->value();
    p.smooth = smooth_->isChecked();
    p.archSegments = archSegments_->value();
    p.archThickness = archThickness_->value();
    p.turn = turn_->currentData().toInt();
    win_.setShapeParams(p);
}

// ---- entities, lights, prefabs -------------------------------------------------------------------------------------------------------

void PlacePanel::rebuildClasses() {
    entityClasses_.clear();
    lightClasses_.clear();
    keyvalues_.clear();
    const core::EntityDefinitions* defs = win_.entityDefinitions();
    bool anyPoints = false;
    if (defs)
        for (const core::EntClass& c : defs->classes)
            if (c.kind == core::EntClass::Kind::Point) anyPoints = true;
    if (anyPoints) {
        for (const core::EntClass& c : defs->classes) {
            if (c.kind != core::EntClass::Kind::Point) continue;
            if (!isLightClass(c.name)) entityClasses_.push_back(c.name);
        }
    } else {
        for (const Starter& e : kEntities) entityClasses_.push_back(e.classname);
        keyvalues_["misc_model"] = {{"model", ""}};
    }
    for (const Starter& l : kLights) lightClasses_.push_back(l.classname);
    if (anyPoints)
        for (const core::EntClass& c : defs->classes)
            if (c.kind == core::EntClass::Kind::Point && isLightClass(c.name) && !isModernLight(c.name) && c.name != "light") lightClasses_.push_back(c.name);
    fillEntityList(entities_, entityClasses_, entityFilter_->text());
    fillEntityList(lights_, lightClasses_, QString());
}

void PlacePanel::fillEntityList(QListWidget* list, const std::vector<std::string>& classes, const QString& filter) {
    list->clear();
    const core::EntityDefinitions* defs = win_.entityDefinitions();
    const scene::BoxOf boxOf = scene::classBoxes(defs);
    const QString q = filter.trimmed().toLower();
    int shown = 0;
    for (const std::string& name : classes) {
        if (!q.isEmpty() && !qs(name).toLower().contains(q)) continue;
        if (++shown > 300) break;
        QString label = qs(name);
        QString tip = label;
        for (const Starter& s : kEntities)
            if (name == s.classname && !(defs && defs->find(name))) label = QString::fromLatin1(s.label);
        for (const Starter& s : kLights)
            if (name == s.classname) {
                label = QString::fromLatin1(s.label);
                tip = qs(name) + QStringLiteral(": ") + QString::fromLatin1(s.sub);
            }
        const core::EntClass* def = defs ? defs->find(name) : nullptr;
        if (def && !def->description.empty() && !tip.contains(QStringLiteral(": "))) tip += QStringLiteral("\n") + qs(def->description.substr(0, def->description.find('\n')));
        const scene::Box b = boxOf(name);
        const double w = b.max[0] - b.min[0], h = b.max[1] - b.min[1], d = b.max[2] - b.min[2];
        auto* it = new QListWidgetItem(label + QStringLiteral("   ") + QString::number(w, 'g', 3) + QStringLiteral(" x ") + QString::number(d, 'g', 3) + QStringLiteral(" x ") + QString::number(h, 'g', 3) + QStringLiteral(" m"));
        it->setData(Qt::UserRole, qs(name));
        it->setToolTip(tip + QStringLiteral("\nBox %1 x %2 x %3 m (width x depth x height)\nClick to add").arg(w, 0, 'g', 3).arg(d, 0, 'g', 3).arg(h, 0, 'g', 3));
        std::optional<std::array<double, 3>> color;   // the class box in the class colour (PG.15)
        if (def) color = std::array<double, 3>{def->color[0], def->color[1], def->color[2]};
        it->setIcon(boxPicture(b, color));
        list->addItem(it);
    }
}

void PlacePanel::rescanPrefabs() {
    prefabFiles_.clear();
    icons_.clear();   // the files may have changed: every picture is made again
    iconTips_.clear();
    iconQueue_.clear();
    previews_.reset();
    const std::string root = win_.assetsRoot();
    const std::string prefabRoot = win_.prefabRoot();
    if (!root.empty()) {
        const QString base = QString::fromStdString(root) + QStringLiteral("/") + qs(prefabRoot);
        QDirIterator it(base, {QStringLiteral("*.map.json")}, QDir::Files, QDirIterator::Subdirectories);
        const QString rootDir = QString::fromStdString(root);
        while (it.hasNext() && prefabFiles_.size() < 5000) {
            const QString abs = it.next();
            QString rel = abs.mid(rootDir.size());
            while (rel.startsWith(QLatin1Char('/'))) rel.remove(0, 1);
            prefabFiles_.push_back(rel.toStdString());
        }
        std::sort(prefabFiles_.begin(), prefabFiles_.end());
    }
    drawPrefabs();
}

void PlacePanel::drawPrefabs() {
    prefabs_->clear();
    const QString q = prefabFilter_->text().trimmed().toLower();
    std::string root = win_.prefabRoot();
    while (!root.empty() && root.back() == '/') root.pop_back();
    for (const std::string& f : prefabFiles_) {
        if (!q.isEmpty() && !qs(f).toLower().contains(q)) continue;
        std::string label = !root.empty() && f.rfind(root + "/", 0) == 0 ? f.substr(root.size() + 1) : f;
        if (label.size() > 9 && label.compare(label.size() - 9, 9, ".map.json") == 0) label.resize(label.size() - 9);
        auto* it = new QListWidgetItem(qs(label));
        it->setData(Qt::UserRole, qs(f));
        it->setToolTip(qs(f) + QStringLiteral("\nClick to add an instance"));
        prefabs_->addItem(it);
        if (icons_.count(f)) applyIcon(f);
        else if (std::find(iconQueue_.begin(), iconQueue_.end(), f) == iconQueue_.end()) iconQueue_.push_back(f);
    }
    if (!iconQueue_.empty()) iconTimer_.start();
    prefabInfo_->setText(prefabFiles_.empty() ? QStringLiteral("No *.map.json files under '%1'.").arg(qs(root)) : QString());
}

} // namespace native::ui
