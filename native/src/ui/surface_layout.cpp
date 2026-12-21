// ui/surface_layout -- the "Texture group layout" section of the Surface panel (PG.6; shell/src/ui/layoutSection.ts): what a texture group laid out on the
// selected faces lets the author change: the group's parameters, the seed, rotation and flip; edit the group, clear the layout. Thread: UI thread.
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRandomGenerator>
#include <QVBoxLayout>

#include <cmath>

#include <core/texplan.h>

#include "tools/texturing/face_edit.h"
#include "tools/texturing/group_tools.h"
#include "ui/main_window.h"
#include "ui/surface_panel.h"

namespace native::ui {

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

struct SelectedLayout {
    nlohmann::json layout;   // of the first face that has one
    size_t count = 0, total = 0;
};

std::optional<SelectedLayout> selectedLayout(const doc::DocumentVersion& doc, const std::vector<doc::SelRef>& sels) {
    SelectedLayout out;
    for (const tools::tex::FaceRef& ref : tools::tex::faceTargets(doc, sels)) {
        ++out.total;
        const core::BrushFace* f = tools::tex::findFace(doc, ref);
        if (!f || tools::tex::layoutGroupOf(*f).empty()) continue;
        if (!out.count) out.layout = (*f->look)["layout"];
        ++out.count;
    }
    if (!out.count) return std::nullopt;
    return out;
}

} // namespace

void SurfacePanel::fillLayout() {
    const auto d = win_.document();
    const std::optional<SelectedLayout> selected = d ? selectedLayout(*d, win_.selection().items()) : std::nullopt;
    std::string state;
    std::optional<nlohmann::json> group;
    if (selected) {
        group = win_.texGroupRead(selected->layout.value("group", std::string()));
        if (group && !core::texplan::parseGroup(nlohmann::ordered_json::parse(group->dump())).group) group.reset();
        state = selected->layout.dump() + "|" + std::to_string(selected->count) + "/" + std::to_string(selected->total) + "|" + (group ? group->dump() : "");
    }
    if (state == layoutState_) return;   // nothing changed: the widgets (and what is being typed in them) stay
    layoutState_ = state;
    for (QWidget* w : layoutBox_->findChildren<QWidget*>()) w->setObjectName(QString());   // part() finds the new ones only
    if (layoutContent_) {
        layoutContent_->hide();
        layoutContent_->deleteLater();   // a change can come from one of these widgets
        layoutContent_ = nullptr;
    }
    layoutBox_->setVisible(selected.has_value());
    if (!selected) return;

    const nlohmann::json layout = selected->layout;
    const std::string name = layout.value("group", std::string());
    layoutContent_ = new QWidget(layoutBox_);
    layoutBox_->layout()->addWidget(layoutContent_);
    auto* v = new QVBoxLayout(layoutContent_);
    v->setContentsMargins(0, 0, 0, 0);

    auto* title = new QLabel(qs(name) + (selected->count < selected->total ? QStringLiteral(" (%1 of %2 faces)").arg(selected->count).arg(selected->total) : QString()), layoutContent_);
    title->setObjectName(QStringLiteral("layout:group"));
    title->setWordWrap(true);
    v->addWidget(title);
    if (!group) {
        auto* warn = new QLabel(QStringLiteral("The group is not loaded (missing file, or its rules have an error): the face is drawn plainly."), layoutContent_);
        warn->setObjectName(QStringLiteral("layout:warning"));
        warn->setWordWrap(true);
        v->addWidget(warn);
    }
    const auto row = [&](const QString& label, QWidget* field, QWidget* second = nullptr) {
        auto* line = new QHBoxLayout;
        line->addWidget(new QLabel(label, layoutContent_), 1);
        line->addWidget(field, 1);
        if (second) line->addWidget(second);
        v->addLayout(line);
    };
    const auto edit = [this](const std::function<void(nlohmann::json&)>& change) {
        win_.editFaceLayout("Face layout", [change](const nlohmann::json& was) {
            nlohmann::json next = was;
            change(next);
            return next;
        });
    };

    // the group's own parameters: a value equal to the default is not stored
    const std::vector<tools::tex::ParamDef> defs = group ? tools::tex::paramDefsOf(nlohmann::ordered_json::parse(group->dump())) : std::vector<tools::tex::ParamDef>{};
    for (const tools::tex::ParamDef& p : defs) {
        const std::string key = p.name;
        const nlohmann::json current = layout.contains("params") && layout["params"].contains(key) ? layout["params"][key] : nlohmann::json();
        const auto set = [edit, key](const nlohmann::json& value, bool isDefault) {
            edit([&](nlohmann::json& l) {
                if (!isDefault) {
                    l["params"][key] = value;
                    return;
                }
                if (!l.contains("params")) return;
                l["params"].erase(key);
                if (l["params"].empty()) l.erase("params");
            });
        };
        const QString id = QStringLiteral("layout:param:") + qs(key);
        const QString label = qs(p.label.empty() ? p.name : p.label);
        if (p.type == "bool") {
            auto* box = new QCheckBox(layoutContent_);
            box->setObjectName(id);
            box->setChecked(current.is_boolean() ? current.get<bool>() : p.defBool);
            QObject::connect(box, &QCheckBox::clicked, box, [set, p](bool on) { set(on, on == p.defBool); });
            row(label, box);
        } else if (p.type == "choice") {
            auto* box = new QComboBox(layoutContent_);
            box->setObjectName(id);
            for (const std::string& o : p.options) box->addItem(qs(o));
            box->setCurrentText(qs(current.is_string() ? current.get<std::string>() : p.defChoice));
            QObject::connect(box, &QComboBox::textActivated, box, [set, p](const QString& t) { set(t.toStdString(), t.toStdString() == p.defChoice); });
            row(label, box);
        } else {
            auto* box = new QDoubleSpinBox(layoutContent_);
            box->setObjectName(id);
            box->setDecimals(3);
            box->setRange(p.min, p.max);
            box->setSingleStep(p.step);
            box->setKeyboardTracking(false);
            box->setValue(current.is_number() ? current.get<double>() : p.defNumber);
            QObject::connect(box, &QDoubleSpinBox::valueChanged, box, [set, p](double x) { set(x, std::fabs(x - p.defNumber) < 1e-9); });
            row(label, box);
        }
    }

    auto* seed = new QLineEdit(layoutContent_);
    seed->setObjectName(QStringLiteral("layout:seed"));
    seed->setPlaceholderText(QStringLiteral("automatic"));
    seed->setToolTip(QStringLiteral("Empty = derived from the face (stable). A number fixes the random choices; the same number gives the same result on every face."));
    if (layout.contains("seed") && layout["seed"].is_number()) seed->setText(QString::number(static_cast<qulonglong>(layout["seed"].get<double>())));
    QObject::connect(seed, &QLineEdit::editingFinished, seed, [this, seed, edit] {
        if (!seed->isModified()) return;
        seed->setModified(false);
        const QString t = seed->text().trimmed();
        bool ok = false;
        const uint32_t value = static_cast<uint32_t>(t.toLongLong(&ok));
        if (!t.isEmpty() && !ok) return;
        edit([&](nlohmann::json& l) {
            if (t.isEmpty()) l.erase("seed");
            else l["seed"] = value;
        });
    });
    auto* reroll = new QPushButton(QStringLiteral("Re-roll"), layoutContent_);
    reroll->setObjectName(QStringLiteral("layout:reroll"));
    reroll->setToolTip(QStringLiteral("Pick a new random seed for every selected face"));
    QObject::connect(reroll, &QPushButton::clicked, reroll, [this] {
        win_.editFaceLayout("Re-roll layout", [](const nlohmann::json& was) {
            nlohmann::json next = was;
            next["seed"] = QRandomGenerator::global()->generate();   // each face its own, so neighbouring walls differ
            return next;
        });
    });
    row(QStringLiteral("Seed"), seed, reroll);

    auto* rotate = new QComboBox(layoutContent_);
    rotate->setObjectName(QStringLiteral("layout:rotate"));
    for (const int deg : {0, 90, 180, 270}) rotate->addItem(QStringLiteral("%1 deg").arg(deg), deg);
    rotate->setCurrentIndex(std::max(0, rotate->findData(layout.value("rotate", 0))));
    QObject::connect(rotate, &QComboBox::activated, rotate, [rotate, edit](int) {
        const int deg = rotate->currentData().toInt();
        edit([&](nlohmann::json& l) {
            if (deg) l["rotate"] = deg;
            else l.erase("rotate");
        });
    });
    auto* flip = new QCheckBox(QStringLiteral("flip"), layoutContent_);
    flip->setObjectName(QStringLiteral("layout:flip"));
    flip->setToolTip(QStringLiteral("Mirror the layout left to right"));
    flip->setChecked(layout.value("flipU", false));
    QObject::connect(flip, &QCheckBox::clicked, flip, [edit](bool on) {
        edit([&](nlohmann::json& l) {
            if (on) l["flipU"] = true;
            else l.erase("flipU");
        });
    });
    row(QStringLiteral("Rotate / flip"), rotate, flip);

    auto* buttons = new QHBoxLayout;
    auto* open = new QPushButton(QStringLiteral("Edit group..."), layoutContent_);
    open->setObjectName(QStringLiteral("layout:edit"));
    QObject::connect(open, &QPushButton::clicked, open, [this, name] { win_.openTexGroupEditor(name); });
    auto* clear = new QPushButton(QStringLiteral("Clear layout"), layoutContent_);
    clear->setObjectName(QStringLiteral("layout:clear"));
    clear->setToolTip(QStringLiteral("Back to one plain texture (the face keeps its texture)"));
    QObject::connect(clear, &QPushButton::clicked, clear, [this] { win_.clearFaceLayouts(); });
    buttons->addWidget(open);
    buttons->addWidget(clear);
    v->addLayout(buttons);
}

} // namespace native::ui
