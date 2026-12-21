// ui/surface_panel -- see surface_panel.h.
#include "ui/surface_panel.h"

#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>

#include <cmath>

#include "ui/main_window.h"

namespace native::ui {

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

const char* kModes[] = {"", "repeat", "mirror"};
const char* kModeLabels[] = {"Texture", "Repeat", "Mirror"};
const char* kEdges[] = {"", "wrap", "clamp"};
const char* kEdgeLabels[] = {"Auto", "Wrap", "Clamp"};

// The Shell's default spinner steps (state/store.ts DEFAULT_TEX_STEPS).
double defaultStep(const QString& field) {
    if (field.startsWith(QLatin1String("shift"))) return 1;
    if (field.startsWith(QLatin1String("stretch"))) return 0.1;
    return field == QLatin1String("rotate") ? 15 : 0.05;
}

} // namespace

SurfacePanel::SurfacePanel(MainWindow& window, QWidget* parent) : QWidget(parent), win_(window) {
    setObjectName(QStringLiteral("surfacePanel"));
    build();
    timer_ = new QTimer(this);
    timer_->setSingleShot(true);
    timer_->setInterval(0);
    QObject::connect(timer_, &QTimer::timeout, this, [this] { fill(); });
    const auto schedule = [this] { timer_->start(); };
    QObject::connect(&win_, &MainWindow::documentEdited, this, schedule);
    QObject::connect(&win_, &MainWindow::documentChanged, this, schedule);
    QObject::connect(&win_, &MainWindow::selectionChanged, this, schedule);
    QObject::connect(&win_, &MainWindow::entityDefinitionsChanged, this, schedule);
    timer_->start();
}

QDoubleSpinBox* SurfacePanel::spin(const QString& name, double lo, double hi, int decimals, double step) {
    auto* s = new QDoubleSpinBox(this);
    s->setObjectName(name);
    s->setRange(lo, hi);
    s->setDecimals(decimals);
    s->setSingleStep(step);
    s->setKeyboardTracking(false);   // an edit is committed when it is finished, not on every digit
    s->setMinimumWidth(54);          // the range's widest text would otherwise decide the width and push the panel wider than its dock
    QObject::connect(s, &QDoubleSpinBox::valueChanged, this, [this, name](double v) {
        if (!filling_) setField(name, v);
    });
    fields_spins_[name] = s;
    return s;
}

double SurfacePanel::step(const QString& field) const {
    const auto it = fields_spins_.find(field);
    return it == fields_spins_.end() ? defaultStep(field) : it->second->singleStep();
}

void SurfacePanel::setStep(const QString& field, double value) {
    const auto it = fields_spins_.find(field);
    if (it == fields_spins_.end() || !(value > 0)) return;
    it->second->setSingleStep(value);
    if (QSettings* st = win_.settings()) st->setValue(QStringLiteral("texture/step/") + field, value);
    if (auto* box = findChild<QDoubleSpinBox*>(QStringLiteral("step:") + field); box && box->value() != value) {
        const QSignalBlocker block(box);
        box->setValue(value);
    }
}

QDoubleSpinBox* SurfacePanel::stepSpin(const QString& field) {
    auto* s = new QDoubleSpinBox(this);
    s->setObjectName(QStringLiteral("step:") + field);
    s->setRange(0.001, 360);
    s->setDecimals(3);
    s->setKeyboardTracking(false);
    s->setMinimumWidth(54);
    s->setButtonSymbols(QAbstractSpinBox::NoButtons);
    s->setToolTip(QStringLiteral("The step of the spinner above"));
    const QSettings* st = win_.settings();
    const double saved = st ? st->value(QStringLiteral("texture/step/") + field, defaultStep(field)).toDouble() : defaultStep(field);
    s->setValue(saved > 0 ? saved : defaultStep(field));
    fields_spins_[field]->setSingleStep(s->value());
    QObject::connect(s, &QDoubleSpinBox::valueChanged, this, [this, field](double v) { setStep(field, v); });
    return s;
}

void SurfacePanel::fitRepeats(int axis) {
    if (axis < 0) win_.textureCommand("fit", {{"countU", fit_[0]->value()}, {"countV", fit_[1]->value()}});
    else win_.textureCommand("fitAxis", {{"axis", axis}, {"count", fit_[axis]->value()}});
}

QPushButton* SurfacePanel::button(const QString& text, const QString& name, const std::string& op, const nlohmann::json& params, const QString& tip) {
    auto* b = new QPushButton(text, this);
    b->setObjectName(QStringLiteral("btn:") + name);
    if (!tip.isEmpty()) b->setToolTip(tip);
    b->setFocusPolicy(Qt::NoFocus);   // a click must not take the keyboard from the viewport
    b->setProperty("compact", true);  // less padding (theme.cpp): a row of five buttons fits a narrow dock
    b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    QObject::connect(b, &QPushButton::clicked, this, [this, op, params] { win_.textureCommand(op, params); });
    return b;
}

void SurfacePanel::build() {
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    outer->addWidget(scroll);
    auto* body = new QWidget;
    scroll->setWidget(body);
    auto* v = new QVBoxLayout(body);

    auto* head = new QHBoxLayout;
    thumb_ = new QLabel(body);
    thumb_->setObjectName(QStringLiteral("thumb"));
    thumb_->setFixedSize(48, 48);
    thumb_->setStyleSheet(QStringLiteral("background: #2a2a2a"));
    thumb_->setAlignment(Qt::AlignCenter);
    head->addWidget(thumb_);
    auto* who = new QVBoxLayout;
    title_ = new QLabel(QStringLiteral("Nothing selected"), body);
    title_->setObjectName(QStringLiteral("title"));
    title_->setWordWrap(true);
    who->addWidget(title_);
    density_ = new QLabel(body);
    density_->setObjectName(QStringLiteral("density"));
    density_->setWordWrap(true);
    who->addWidget(density_);
    head->addLayout(who, 1);
    v->addLayout(head);

    auto* texRow = new QHBoxLayout;
    texture_ = new QLineEdit(body);
    texture_->setObjectName(QStringLiteral("texture"));
    texture_->setPlaceholderText(QStringLiteral("texture path"));
    texRow->addWidget(texture_, 1);
    auto* apply = new QPushButton(QStringLiteral("Apply"), body);
    apply->setObjectName(QStringLiteral("btn:apply"));
    apply->setFocusPolicy(Qt::NoFocus);
    texRow->addWidget(apply);
    v->addLayout(texRow);
    QObject::connect(texture_, &QLineEdit::returnPressed, this, [this] { setTexture(texture_->text()); });
    QObject::connect(apply, &QPushButton::clicked, this, [this] { setTexture(texture_->text()); });

    auto* grid = new QGridLayout;
    const auto axisRow = [&](int row, const QString& label, QDoubleSpinBox* u, QDoubleSpinBox* w) {
        grid->addWidget(new QLabel(label, body), row, 0);
        grid->addWidget(u, row, 1);
        if (w) grid->addWidget(w, row, 2);
    };
    for (int a = 0; a < 2; ++a) {
        const QString ax = a == 0 ? QStringLiteral("U") : QStringLiteral("V");
        shift_[a] = spin(QStringLiteral("shift") + ax, -1e6, 1e6, 2, 1);
        stretch_[a] = spin(QStringLiteral("stretch") + ax, -1000, 1000, 4, 0.1);
    }
    rotate_ = spin(QStringLiteral("rotate"), -360, 360, 2, 15);
    shear_ = spin(QStringLiteral("shear"), -10, 10, 3, 0.1);
    const auto stepRow = [&](int row, const QString& u, const QString& w) {
        auto* label = new QLabel(QStringLiteral("  step"), body);
        label->setEnabled(false);
        axisRow(row, QString(), stepSpin(u), stepSpin(w));
        grid->addWidget(label, row, 0);
    };
    axisRow(0, QStringLiteral("Shift (texels)"), shift_[0], shift_[1]);
    stepRow(1, QStringLiteral("shiftU"), QStringLiteral("shiftV"));
    axisRow(2, QStringLiteral("Stretch"), stretch_[0], stretch_[1]);
    stepRow(3, QStringLiteral("stretchU"), QStringLiteral("stretchV"));
    axisRow(4, QStringLiteral("Rotate / Shear"), rotate_, shear_);
    stepRow(5, QStringLiteral("rotate"), QStringLiteral("shear"));
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(2, 1);
    v->addLayout(grid);

    auto* row1 = new QHBoxLayout;
    row1->addWidget(button(QStringLiteral("Flip U"), QStringLiteral("mirror:0"), "mirror", {{"axis", 0}}, QStringLiteral("Mirror the texture left-right")));
    row1->addWidget(button(QStringLiteral("Flip V"), QStringLiteral("mirror:1"), "mirror", {{"axis", 1}}, QStringLiteral("Mirror the texture top-bottom")));
    row1->addWidget(button(QStringLiteral("Reset"), QStringLiteral("reset"), "reset", {}, QStringLiteral("Natural size, unrotated, from the bottom-left corner of the face")));
    v->addLayout(row1);
    auto* fitRow = new QHBoxLayout;
    const auto fitButton = [&](const QString& text, const QString& name, int axis, const QString& tip) {
        auto* b = new QPushButton(text, this);
        b->setObjectName(QStringLiteral("btn:") + name);
        b->setToolTip(tip);
        b->setFocusPolicy(Qt::NoFocus);
        b->setProperty("compact", true);
        QObject::connect(b, &QPushButton::clicked, this, [this, axis] { fitRepeats(axis); });
        fitRow->addWidget(b);
    };
    fitButton(QStringLiteral("Width"), QStringLiteral("fitWidth"), 0, QStringLiteral("The texture repeats this many times across the face (the first box)"));
    fitButton(QStringLiteral("Height"), QStringLiteral("fitHeight"), 1, QStringLiteral("The texture repeats this many times along the face (the second box)"));
    fitButton(QStringLiteral("Fit"), QStringLiteral("fit"), -1, QStringLiteral("The texture covers the face N x M times"));
    for (int a = 0; a < 2; ++a) {
        fit_[a] = new QDoubleSpinBox(this);
        fit_[a]->setObjectName(a == 0 ? QStringLiteral("fitU") : QStringLiteral("fitV"));
        fit_[a]->setRange(0.01, 1000);
        fit_[a]->setDecimals(2);
        fit_[a]->setSingleStep(0.25);
        fit_[a]->setValue(1);
        fit_[a]->setMinimumWidth(44);
        fit_[a]->setToolTip(a == 0 ? QStringLiteral("Repeats across the face") : QStringLiteral("Repeats along the face"));
        fitRow->addWidget(fit_[a]);
    }
    v->addLayout(fitRow);
    auto* row2 = new QHBoxLayout;
    row2->addWidget(button(QStringLiteral("Hotspot"), QStringLiteral("hotspot"), "hotspot", {}, QStringLiteral("The hotspot of the texture that fits the face best")));
    row2->addWidget(button(QStringLiteral("Match Grid"), QStringLiteral("matchGrid"), "matchGrid"));
    v->addLayout(row2);

    auto* just = new QGroupBox(QStringLiteral("Justify"), body);
    auto* jl = new QGridLayout(just);   // two rows of three: five buttons in one row do not fit a narrow dock
    int jn = 0;
    for (const char* e : {"top", "bottom", "center", "left", "right"}) {
        QString t = QString::fromLatin1(e);
        t[0] = t[0].toUpper();
        jl->addWidget(button(t, QStringLiteral("justify:") + QString::fromLatin1(e), "justify", {{"edge", e}}), jn / 3, jn % 3);
        ++jn;
    }
    v->addWidget(just);

    auto* proj = new QGroupBox(QStringLiteral("Project"), body);
    auto* pl = new QHBoxLayout(proj);
    pl->addWidget(button(QStringLiteral("Axial"), QStringLiteral("axial"), "axial"));
    pl->addWidget(button(QStringLiteral("Ortho"), QStringLiteral("ortho"), "ortho"));
    pl->addWidget(button(QStringLiteral("Cam"), QStringLiteral("cam"), "cam", {}, QStringLiteral("From the active viewport camera")));
    v->addWidget(proj);

    auto* rep = new QGroupBox(QStringLiteral("Repetition of the face"), body);
    auto* rl = new QGridLayout(rep);
    for (int a = 0; a < 2; ++a) {
        const QString ax = a == 0 ? QStringLiteral("U") : QStringLiteral("V");
        mode_[a] = new QComboBox(rep);
        mode_[a]->setObjectName(QStringLiteral("mode") + ax);
        mode_[a]->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        mode_[a]->setMinimumContentsLength(6);
        for (const char* l : kModeLabels) mode_[a]->addItem(QString::fromLatin1(l));
        edge_[a] = new QComboBox(rep);
        edge_[a]->setObjectName(QStringLiteral("edge") + ax);
        edge_[a]->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        edge_[a]->setMinimumContentsLength(6);
        for (const char* l : kEdgeLabels) edge_[a]->addItem(QString::fromLatin1(l));
        rl->addWidget(new QLabel(ax, rep), a, 0);
        rl->addWidget(mode_[a], a, 1);
        rl->addWidget(edge_[a], a, 2);
        QObject::connect(mode_[a], &QComboBox::activated, this, [this, a](int i) {
            if (!filling_) setRepeat(a, false, QString::fromLatin1(kModes[i]));
        });
        QObject::connect(edge_[a], &QComboBox::activated, this, [this, a](int i) {
            if (!filling_) setRepeat(a, true, QString::fromLatin1(kEdges[i]));
        });
    }
    v->addWidget(rep);

    auto* lm = new QGroupBox(QStringLiteral("Lightmap texel density"), body);
    auto* ll = new QHBoxLayout(lm);
    lightmap_ = spin(QStringLiteral("lightmap"), 0.0625, 16, 4, 0.25);
    ll->addWidget(lightmap_);
    ll->addWidget(button(QStringLiteral("x2"), QStringLiteral("lightmap:x2"), "lightmap", {{"factor", 2.0}}));
    ll->addWidget(button(QStringLiteral("/2"), QStringLiteral("lightmap:half"), "lightmap", {{"factor", 0.5}}));
    ll->addWidget(button(QStringLiteral("Reset"), QStringLiteral("lightmap:reset"), "lightmap", {{"value", 1.0}}));
    v->addWidget(lm);

    layoutBox_ = new QGroupBox(QStringLiteral("Texture group layout"), body);
    layoutBox_->setObjectName(QStringLiteral("layoutBox"));
    new QVBoxLayout(layoutBox_);
    layoutBox_->setVisible(false);
    v->addWidget(layoutBox_);

    auto* row3 = new QHBoxLayout;
    row3->addWidget(button(QStringLiteral("Copy UV"), QStringLiteral("copyUv"), "copyUv"));
    row3->addWidget(button(QStringLiteral("Paste UV"), QStringLiteral("pasteUv"), "pasteUv"));
    row3->addWidget(button(QStringLiteral("Flow"), QStringLiteral("flow"), "flow", {}, QStringLiteral("Continue the copied face texture onto the selected face")));
    row3->addWidget(button(QStringLiteral("Lift"), QStringLiteral("lift"), "lift", {}, QStringLiteral("Make the texture of the selected face the active one")));
    v->addLayout(row3);
    auto* keys = new QLabel(QStringLiteral("Keys: Shift+arrows shift, Ctrl+arrows scale, Shift+PageUp/PageDown rotate; add Alt for 8x finer. Shift+T locks textures."), body);
    keys->setObjectName(QStringLiteral("keys"));
    keys->setWordWrap(true);
    keys->setEnabled(false);
    v->addWidget(keys);
    v->addStretch(1);
}

QWidget* SurfacePanel::part(const QString& name) const { return findChild<QWidget*>(name); }

void SurfacePanel::refreshNow() {
    timer_->stop();
    fill();
}

void SurfacePanel::fill() {
    const auto d = win_.document();
    fields_ = d ? tools::tex::surfaceFields(*d, win_.selection().items(), win_.textureInfo()) : tools::tex::SurfaceFields{};
    const tools::tex::SurfaceFields& f = fields_;
    filling_ = true;
    const auto setSpin = [](QDoubleSpinBox* s, double value) {
        if (s->hasFocus()) return;   // being typed in
        s->setValue(value);
    };
    if (!f.valid) {
        title_->setText(QStringLiteral("Select a face or a brush to edit its surface. The active texture is ") + qs(win_.activeTexture()) + QStringLiteral("."));
        if (!texture_->hasFocus()) texture_->setText(qs(win_.activeTexture()));
    } else {
        QString t = f.faceCount == 1 ? QStringLiteral("1 face") : QString::number(f.faceCount) + QStringLiteral(" faces");
        if (f.mixedTexture) t += QStringLiteral(" (different textures)");
        title_->setText(t);
        if (!texture_->hasFocus()) texture_->setText(f.mixedTexture ? QString() : qs(f.texture));
        for (int a = 0; a < 2; ++a) {
            setSpin(shift_[a], f.shift[a]);
            setSpin(stretch_[a], f.stretch[a]);
            mode_[a]->setCurrentIndex(f.repeatMode[a] == "repeat" ? 1 : f.repeatMode[a] == "mirror" ? 2 : 0);
            edge_[a]->setCurrentIndex(f.edge[a] == "wrap" ? 1 : f.edge[a] == "clamp" ? 2 : 0);
        }
        setSpin(rotate_, f.rotate);
        setSpin(shear_, f.shear);
        setSpin(lightmap_, f.lightmap);
    }
    density_->setText(f.valid && !f.density.empty() ? QStringLiteral("Texel density: %1 - %2 x %3 px/m (authored %4)").arg(qs(f.density)).arg(f.pxPerMetre[0], 0, 'f', 1).arg(f.pxPerMetre[1], 0, 'f', 1).arg(f.authored, 0, 'f', 0) : QString());
    const std::string shown = !f.valid || f.mixedTexture ? win_.activeTexture() : f.texture;
    if (shown != thumbOf_) {   // decoded once per texture
        thumbOf_ = shown;
        const QImage image = shown.empty() ? QImage() : win_.loadTextureImage(shown);
        thumb_->setPixmap(image.isNull() ? QPixmap() : QPixmap::fromImage(image.scaled(48, 48, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
        thumb_->setToolTip(qs(shown));
    }
    fillLayout();
    filling_ = false;
}

bool SurfacePanel::setField(const QString& field, double value) {
    const int a = field.endsWith(QLatin1Char('V')) ? 1 : 0;
    if (field.startsWith(QLatin1String("shift"))) return win_.textureCommand("shift", {{"axis", a}, {"value", value}});
    if (field.startsWith(QLatin1String("stretch"))) {
        if (std::abs(value) < 1e-6) return false;
        return win_.textureCommand("stretch", {{"axis", a}, {"value", value}});
    }
    if (field == QLatin1String("rotate")) return win_.textureCommand("rotate", {{"value", value}});
    if (field == QLatin1String("shear")) return win_.textureCommand("shear", {{"value", value}});
    if (field == QLatin1String("lightmap")) return win_.textureCommand("lightmap", {{"value", value}});
    return false;
}

bool SurfacePanel::setTexture(const QString& texture) {
    const QString t = texture.trimmed();
    if (t.isEmpty()) return false;
    return win_.textureCommand("apply", {{"texture", t.toStdString()}});
}

void SurfacePanel::setRepeat(int axis, bool edge, const QString& value) {
    nlohmann::json p = {{"axis", axis}};
    p[edge ? "edge" : "mode"] = value.toStdString();
    win_.textureCommand("repeat", p);
}

} // namespace native::ui
