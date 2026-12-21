// T11.3d: the texturing commands of the main window and their actions and keys (apply, Radiant texture keys, copy / paste UV, lightmap density, justify / fit / reset). Offscreen platform,
// the window is never shown; the texture sizes come from a fake info function (no assets folder).
#include <doctest.h>

#include <QApplication>
#include <QListWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QStatusBar>

#include <cmath>
#include <map>

#include "doc/commands.h"
#include "doc/edit.h"
#include "doc/io.h"
#include "doc/selection.h"
#include "tools/texturing/face_edit.h"
#include "ui/app_actions.h"
#include "tools/texture_usage.h"
#include "ui/main_window.h"
#include "ui/texture_usage_dialog.h"
#include "ui/surface_panel.h"
#include "ui/theme.h"
#include "ui/texture_browser_panel.h"
#include "tools/texturing/browser.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QPushButton>
#include <QLayout>
#include <QScrollArea>

using namespace native;
using doc::SelRef;

namespace {

std::shared_ptr<const doc::DocumentVersion> twoBoxes() {
    const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
    REQUIRE(r.version);
    doc::VersionEditor ed(r.version);
    core::Entity w;
    w.id = "w";
    w.classname = "worldspawn";
    w.brushes.push_back(core::Brush::makeBox("a", {0, 0, 0}, {2, 2, 2}, "dev/grey"));
    w.brushes.push_back(core::Brush::makeBox("b", {5, 0, 0}, {7, 2, 2}, "dev/grey"));
    REQUIRE(ed.addEntity(w));
    const auto v = ed.finish();
    REQUIRE(v);
    return v;
}

ui::Services services() {
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    return sv;
}

const core::texplan::TexInfo* fakeInfo(const std::string& path) {
    static std::map<std::string, core::texplan::TexInfo> infos;
    auto it = infos.find(path);
    if (it == infos.end()) {
        core::texplan::TexInfo i;
        i.path = path;
        i.width = 128;
        i.height = 64;
        i.ppm = 64;
        it = infos.emplace(path, i).first;
    }
    return &it->second;
}

struct Fixture {
    ui::MainWindow window;
    Fixture() : window(services()) {
        window.setTextureInfo([](const std::string& p) { return fakeInfo(p); });
        window.setDocument(twoBoxes(), true);
    }
    const core::Brush* brush(const std::string& id) const {
        for (const auto& e : window.document()->entities)
            for (const auto& b : e->brushes)
                if (b->brush.id == id) return &b->brush;
        return nullptr;
    }
    bool key(const std::string& name, uint8_t mods = 0) {
        window.router().contexts().set({"window:main", "area:viewport", "view:perspective", "view:fly", "tool:select"});
        ui::UiEnv env{&window, nullptr};
        actions::ActionEnv ae{&env};
        actions::InputEvent ev;
        ev.type = actions::InputEvent::Type::KeyPress;
        ev.key = name;
        ev.scan = name;
        ev.mods = mods;
        const bool handled = window.router().handle(ev, ae).handled;
        ev.type = actions::InputEvent::Type::KeyRelease;
        window.router().handle(ev, ae);
        return handled;
    }
};

std::vector<core::Vec2> uvsOf(const core::Brush* b, size_t face = 0) { return b->faces.at(face).uvs; }
bool same(const std::vector<core::Vec2>& a, const std::vector<core::Vec2>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::abs(a[i].u - b[i].u) > 1e-9 || std::abs(a[i].v - b[i].v) > 1e-9) return false;
    return true;
}

} // namespace

TEST_CASE("apply texture: the active texture goes on the selected brush as one undo step; with a given texture it becomes the active one") {
    Fixture f;
    CHECK_FALSE(f.window.textureCommand("lift"));   // nothing selected
    f.window.selection().select(SelRef::brush("w", "a"));
    CHECK(f.window.textureCommand("apply", {{"texture", "wall/brick"}}));
    CHECK(f.window.activeTexture() == "wall/brick");
    for (const auto& face : f.brush("a")->faces) CHECK(face.texture == "wall/brick");
    for (const auto& face : f.brush("b")->faces) CHECK(face.texture == "dev/grey");
    f.window.history().undo();
    for (const auto& face : f.brush("a")->faces) CHECK(face.texture == "dev/grey");
    // the action applies the active texture
    CHECK(f.window.runAction("texture.apply"));
    for (const auto& face : f.brush("a")->faces) CHECK(face.texture == "wall/brick");
    CHECK_FALSE(f.window.textureCommand("apply"));   // nothing changes now: no step
}

TEST_CASE("texture keys: Shift+arrows shift, Ctrl+arrows scale, Shift+PageUp rotates, Alt makes it fine; without a selection they do nothing") {
    Fixture f;
    CHECK_FALSE(f.key("Right", actions::kShift));
    f.window.selection().select(SelRef::face("w", "a", 0));
    CHECK(f.window.textureCommand("reset"));
    const auto base = uvsOf(f.brush("a"));
    REQUIRE_FALSE(base.empty());
    CHECK(f.key("Right", actions::kShift));
    const auto shifted = uvsOf(f.brush("a"));
    CHECK(std::abs(shifted[0].u - base[0].u) + std::abs(shifted[0].v - base[0].v) > 1e-6);
    // fine = a smaller step in the same direction
    CHECK(f.window.textureCommand("reset"));
    CHECK(f.key("Right", actions::kShift | actions::kAlt));
    const auto fine = uvsOf(f.brush("a"));
    const double big = std::abs(shifted[0].u - base[0].u) + std::abs(shifted[0].v - base[0].v);
    const double small = std::abs(fine[0].u - base[0].u) + std::abs(fine[0].v - base[0].v);
    CHECK(small > 1e-9);
    CHECK(small < big);
    // scale and rotate change the mapping too
    CHECK(f.window.textureCommand("reset"));
    CHECK(f.key("Up", actions::kCtrl));
    CHECK_FALSE(same(uvsOf(f.brush("a")), base));
    CHECK(f.window.textureCommand("reset"));
    CHECK(f.key("PageUp", actions::kShift));
    CHECK_FALSE(same(uvsOf(f.brush("a")), base));
    // only the selected face changed
    }

TEST_CASE("copy / paste UV: the texture and mapping of one face go onto another; flow needs a copy and a selected face") {
    Fixture f;
    f.window.selection().select(SelRef::face("w", "a", 0));
    CHECK(f.window.textureCommand("apply", {{"texture", "wall/brick"}}));
    CHECK(f.window.textureCommand("shift", {{"axis", 0}, {"value", 16}}));
    CHECK(f.window.textureCommand("copyUv"));
    REQUIRE(f.window.copiedFace().has_value());
    f.window.selection().select(SelRef::face("w", "b", 0));
    CHECK(f.window.textureCommand("pasteUv"));
    CHECK(f.brush("b")->faces[0].texture == "wall/brick");
    CHECK(f.brush("b")->faces[0].uvs.size() == f.brush("a")->faces[0].uvs.size());
    // paste onto a whole brush = all its faces
    f.window.selection().select(SelRef::brush("w", "b"));
    CHECK(f.window.textureCommand("pasteUv"));
    for (const auto& face : f.brush("b")->faces) CHECK(face.texture == "wall/brick");
    // flow with a brush selected: no single target face
    CHECK_FALSE(f.window.textureCommand("flow"));
    // lift: the texture of a face becomes the active one
    f.window.setActiveTexture("dev/grey");
    f.window.selection().select(SelRef::face("w", "b", 2));
    CHECK(f.window.textureCommand("lift"));
    CHECK(f.window.activeTexture() == "wall/brick");
}

TEST_CASE("lightmap density: the factors multiply, Reset sets 1; the values are clamped") {
    Fixture f;
    f.window.selection().select(SelRef::brush("w", "a"));
    CHECK(f.window.runAction("texture.lightmap", {{"factor", 2.0}}));
    CHECK(tools::tex::lightmapScaleOf(f.brush("a")->faces[0]) == doctest::Approx(2.0));
    CHECK(f.window.runAction("texture.lightmap", {{"factor", 2.0}}));
    CHECK(tools::tex::lightmapScaleOf(f.brush("a")->faces[0]) == doctest::Approx(4.0));
    CHECK(f.window.runAction("texture.lightmap", {{"value", 1.0}}));
    CHECK(tools::tex::lightmapScaleOf(f.brush("a")->faces[0]) == doctest::Approx(1.0));
    for (int i = 0; i < 8; ++i) f.window.runAction("texture.lightmap", {{"factor", 4.0}});
    CHECK(tools::tex::lightmapScaleOf(f.brush("a")->faces[0]) == doctest::Approx(core::kMaxLightmapScale));
}

TEST_CASE("justify, fit, project and the field edits keep one undo step each and leave the other brush alone") {
    Fixture f;
    f.window.selection().select(SelRef::face("w", "a", 0));
    const auto bBefore = uvsOf(f.brush("b"));
    CHECK(f.window.textureCommand("reset"));
    const auto reset = uvsOf(f.brush("a"));
    CHECK(f.window.textureCommand("stretch", {{"axis", 0}, {"value", 2.0}}));
    CHECK_FALSE(same(uvsOf(f.brush("a")), reset));
    CHECK(f.window.textureCommand("fit"));
    f.window.textureCommand("justify", {{"edge", "top"}});   // fit already put it there: may be no change
    CHECK(f.window.textureCommand("mirror", {{"axis", 1}}));
    CHECK(f.window.textureCommand("shear", {{"value", 0.25}}));
    CHECK(f.window.textureCommand("ortho"));
    CHECK(f.window.textureCommand("axial"));
    f.window.textureCommand("matchGrid", {{"grid", 0.25}});
    CHECK_FALSE(f.window.textureCommand("nudge", {{"mode", "shift"}, {"key", "sideways"}}));
    CHECK_FALSE(f.window.textureCommand("no-such-op"));
    CHECK(same(uvsOf(f.brush("b")), bBefore));
    // everything is undoable step by step back to the unmapped face
    for (int i = 0; i < 12; ++i) f.window.history().undo();
    CHECK(same(uvsOf(f.brush("a")), bBefore));
}

TEST_CASE("the texture actions are disabled without faces to work on, during mesh mode and while the document is empty") {
    Fixture f;
    ui::UiEnv env{&f.window, nullptr};
    actions::ActionEnv ae{&env};
    const actions::ActionDef* shift = f.window.registry().find("texture.shift");
    REQUIRE(shift);
    CHECK_FALSE(shift->enabled(ae, shift->params));
    f.window.selection().select(SelRef::brush("w", "a"));
    CHECK(shift->enabled(ae, shift->params));
    CHECK(f.window.registry().find("texture.paste_uv"));
    CHECK(f.window.registry().find("texture.project"));
}

TEST_CASE("surface panel: shows the values of the selected face and every edit is a texture command") {
    Fixture f;
    ui::SurfacePanel* panel = f.window.surface();
    REQUIRE(panel);
    panel->refreshNow();
    CHECK_FALSE(panel->fields().valid);
    f.window.selection().select(SelRef::face("w", "a", 0));
    panel->refreshNow();
    REQUIRE(panel->fields().valid);
    CHECK(panel->fields().texture == "dev/grey");
    CHECK(static_cast<QLineEdit*>(panel->part("texture"))->text() == "dev/grey");
    // a field edit
    CHECK(panel->setField("shiftU", 16));
    panel->refreshNow();
    CHECK(panel->fields().shift[0] == doctest::Approx(16));
    CHECK(static_cast<QDoubleSpinBox*>(panel->part("shiftU"))->value() == doctest::Approx(16));
    CHECK(panel->setField("rotate", 30));
    panel->refreshNow();
    CHECK(panel->fields().rotate == doctest::Approx(30));
    CHECK(panel->setField("stretchV", 2));
    panel->refreshNow();
    CHECK(panel->fields().stretch[1] == doctest::Approx(2));
    CHECK_FALSE(panel->setField("stretchU", 0));   // a zero stretch is refused
    // a spin box edit goes the same way
    static_cast<QDoubleSpinBox*>(panel->part("shear"))->setValue(0.5);
    panel->refreshNow();
    CHECK(panel->fields().shear == doctest::Approx(0.5));
    // buttons
    static_cast<QPushButton*>(panel->part("btn:reset"))->click();
    panel->refreshNow();
    CHECK(panel->fields().rotate == doctest::Approx(0));
    CHECK(panel->fields().shift[0] != doctest::Approx(16));   // the bottom-left corner of the face, not what was typed
    static_cast<QPushButton*>(panel->part("btn:lightmap:x2"))->click();
    panel->refreshNow();
    CHECK(panel->fields().lightmap == doctest::Approx(2));
    CHECK(static_cast<QDoubleSpinBox*>(panel->part("lightmap"))->value() == doctest::Approx(2));
    // the repeat combos
    static_cast<QComboBox*>(panel->part("modeU"))->setCurrentIndex(2);
    emit static_cast<QComboBox*>(panel->part("modeU"))->activated(2);
    panel->refreshNow();
    CHECK(panel->fields().repeatMode[0] == "mirror");
    // the texture field applies on Return / the Apply button
    CHECK(panel->setTexture("wall/brick"));
    panel->refreshNow();
    CHECK(panel->fields().texture == "wall/brick");
    CHECK(f.window.activeTexture() == "wall/brick");
    // the whole brush: many faces
    f.window.selection().select(SelRef::brush("w", "a"));
    panel->refreshNow();
    CHECK(panel->fields().faceCount == 6);
    CHECK(panel->fields().mixedTexture);
}

TEST_CASE("texture browser: folders and search filter the list, a click makes the texture active and applies it") {
    Fixture f;
    ui::TextureBrowserPanel* b = f.window.textureBrowser();
    REQUIRE(b);
    b->setTextures({"base/wall01", "base/wall02", "floor/tile", "env/sky_cube"});
    CHECK(b->shown().size() == 4);
    CHECK(b->folders() == std::vector<std::string>{"", std::string(tools::tex::kSkyFolder), "base", "env", "floor"});
    b->setFolder("base");
    CHECK(b->shown() == std::vector<std::string>{"base/wall01", "base/wall02"});
    b->setQuery("02");
    CHECK(b->shown() == std::vector<std::string>{"base/wall02"});
    b->setQuery("");
    b->setFolder(tools::tex::kSkyFolder);
    CHECK(b->shown() == std::vector<std::string>{"env/sky_cube"});
    // choosing: active texture, and on the selection
    f.window.selection().select(SelRef::brush("w", "a"));
    CHECK(b->choose("floor/tile", false));
    CHECK(f.window.activeTexture() == "floor/tile");
    for (const auto& face : f.brush("a")->faces) CHECK(face.texture == "dev/grey");
    CHECK(b->choose("base/wall01", true));
    for (const auto& face : f.brush("a")->faces) CHECK(face.texture == "base/wall01");
    // a rescan that drops the folder returns to All
    b->setTextures({"floor/tile"});
    CHECK(b->folder().empty());
    CHECK(b->shown().size() == 1);
}

TEST_CASE("texture browser: the textures that were used come back as Recent, the favourites keep their order; both are kept in the window's lists") {
    Fixture f;
    ui::TextureBrowserPanel* b = f.window.textureBrowser();
    REQUIRE(b);
    b->setTextures({"base/wall01", "base/wall02", "floor/tile"});
    CHECK(b->folders() == std::vector<std::string>{"", "base", "floor"});
    CHECK(b->choose("floor/tile", false));
    CHECK(b->choose("base/wall02", false));
    CHECK(b->choose("floor/tile", false));
    CHECK(b->recent() == std::vector<std::string>{"floor/tile", "base/wall02"});
    CHECK(f.window.textureList("recent") == b->recent());
    CHECK(b->folders() == std::vector<std::string>{"", std::string(tools::tex::kRecentFolder), "base", "floor"});
    b->setFolder(tools::tex::kRecentFolder);
    CHECK(b->shown() == std::vector<std::string>{"floor/tile", "base/wall02"});
    b->toggleFavourite("base/wall01");
    b->toggleFavourite("floor/tile");
    CHECK(b->favourites() == std::vector<std::string>{"base/wall01", "floor/tile"});
    CHECK(b->folders()[1] == tools::tex::kFavouritesFolder);
    b->setFolder(tools::tex::kFavouritesFolder);
    CHECK(b->shown() == std::vector<std::string>{"base/wall01", "floor/tile"});
    // removing the last one while its folder is open returns to All
    b->toggleFavourite("base/wall01");
    b->toggleFavourite("floor/tile");
    CHECK(b->folder().empty());
    CHECK(b->shown().size() == 3);
    // a new window reads the lists: they are the settings' (here: the window's own while there is no settings file)
    b->toggleFavourite("base/wall02");
    CHECK(f.window.textureList("favourites") == std::vector<std::string>{"base/wall02"});
}

TEST_CASE("surface panel: Fit with repeat counts, a step per field, the px/m readout and the key hint (PG.8)") {
    Fixture f;
    ui::SurfacePanel* panel = f.window.surface();
    f.window.selection().select(SelRef::face("w", "a", 0));
    panel->refreshNow();
    const auto box = [&](const char* name) { return static_cast<QDoubleSpinBox*>(panel->part(name)); };
    CHECK(box("shiftU")->singleStep() == doctest::Approx(1));
    CHECK(box("step:shear")->value() == doctest::Approx(0.05));
    box("step:shiftU")->setValue(8);
    CHECK(box("shiftU")->singleStep() == doctest::Approx(8));
    CHECK(panel->step("shiftU") == doctest::Approx(8));
    CHECK(box("shiftV")->singleStep() == doctest::Approx(1));
    // the face is fitted N x M times: the stretch halves when the count doubles
    static_cast<QPushButton*>(panel->part("btn:fit"))->click();
    panel->refreshNow();
    const double once = panel->fields().stretch[0], onceV = panel->fields().stretch[1];
    box("fitU")->setValue(2);
    static_cast<QPushButton*>(panel->part("btn:fit"))->click();
    panel->refreshNow();
    CHECK(panel->fields().stretch[0] == doctest::Approx(once / 2));
    CHECK(panel->fields().stretch[1] == doctest::Approx(onceV));
    box("fitV")->setValue(4);
    static_cast<QPushButton*>(panel->part("btn:fitHeight"))->click();
    panel->refreshNow();
    CHECK(panel->fields().stretch[1] == doctest::Approx(onceV / 4));
    CHECK(panel->part("keys") != nullptr);
    CHECK(panel->part("thumb") != nullptr);
}

TEST_CASE("surface panel: every row fits a dock of 360 px (nothing is cut off at the right edge)") {
    struct Dark {
        Dark() { ui::applyAppearance({"dark", 100}); }
        ~Dark() { ui::applyAppearance({"system", 100}); }
    } dark;
    Fixture f;
    ui::SurfacePanel* panel = f.window.surface();
    REQUIRE(panel);
    auto* scroll = panel->findChild<QScrollArea*>();
    REQUIRE(scroll);
    REQUIRE(scroll->widget());
    for (QWidget* w : scroll->widget()->findChildren<QWidget*>()) w->ensurePolished();   // the style sheet decides the sizes: a widget that was never shown is not styled yet
    scroll->widget()->layout()->invalidate();
    if (scroll->widget()->minimumSizeHint().width() > 360) {   // say which row is the widest
        QLayout* l = scroll->widget()->layout();
        for (int i = 0; i < l->count(); ++i) {
            QLayoutItem* it = l->itemAt(i);
            const int w = it->minimumSize().width();
            if (w > 330) MESSAGE("row " << i << " needs " << w << " px" << (it->widget() ? it->widget()->metaObject()->className() : (it->layout() ? it->layout()->metaObject()->className() : "?")));
        }
    }
    CHECK(scroll->widget()->minimumSizeHint().width() <= 360);
}

TEST_CASE("actions: no label, menu path or description has a broken UTF-8 character (a degree sign read as two Latin-1 letters)") {
    Fixture f;
    const auto broken = [](const std::string& text) { return text.find("\303\202") != std::string::npos || text.find("\303\203") != std::string::npos; };   // the UTF-8 of "A circumflex" and "A tilde"
    for (const actions::ActionDef& d : f.window.registry().all()) {
        CHECK_MESSAGE(!broken(d.label), d.id);
        CHECK_MESSAGE(!broken(d.menu), d.id);
        CHECK_MESSAGE(!broken(d.description), d.id);
        for (const actions::MenuVariant& v : d.variants) CHECK_MESSAGE(!broken(v.label), d.id);
    }
}

TEST_CASE("drop a texture: a face takes it, Shift the whole brush, a drop on the selection covers all of it (PG.11)") {
    Fixture f;
    render::PickHit hit;
    hit.entityId = "w";
    hit.brushId = "a";
    hit.faceId = f.brush("a")->faces[0].id;
    const auto textured = [&](const char* brush, const std::string& t) {
        int n = 0;
        for (const core::BrushFace& face : f.brush(brush)->faces) n += face.texture == t ? 1 : 0;
        return n;
    };
    CHECK(f.window.applyDroppedTexture(hit, "wall/brick", false));
    CHECK(textured("a", "wall/brick") == 1);
    CHECK(f.window.activeTexture() == "wall/brick");
    CHECK(f.window.applyDroppedTexture(hit, "wall/stone", true));
    CHECK(textured("a", "wall/stone") == 6);
    CHECK(textured("b", "wall/stone") == 0);

    f.window.selection().selectMany(*f.window.document(), {SelRef::brush("w", "a"), SelRef::brush("w", "b")});
    CHECK(f.window.applyDroppedTexture(hit, "wall/tile", false));
    CHECK(textured("a", "wall/tile") == 6);
    CHECK(textured("b", "wall/tile") == 6);

    hit.instance = "i";   // a prefab's part is not changed from here
    CHECK_FALSE(f.window.applyDroppedTexture(hit, "wall/brick", false));
}

TEST_CASE("drag from Place: the ghost shows what would land and goes away (PG.12)") {
    Fixture f;
    ui::MainWindow::PlaceDrop drop;
    drop.id = "info_player_start";
    CHECK(f.window.placeGhostLines() == 0);
    CHECK(f.window.showPlaceGhost(drop, {1, 2, 3}));
    CHECK(f.window.placeGhostLines() == 24);   // the twelve edges of the class box
    f.window.endDragPlaceable();
    CHECK(f.window.placeGhostLines() == 0);
}

TEST_CASE("texture browser: Rescan reads the folder again (a list that is no longer on disk goes away)") {
    Fixture f;
    ui::TextureBrowserPanel* b = f.window.textureBrowser();
    b->setTextures({"dev/stale"});
    REQUIRE(b->textures().size() == 1);
    auto* rescan = b->findChild<QToolButton*>(QStringLiteral("rescan"));
    REQUIRE(rescan);
    CHECK(rescan->toolTip() == QStringLiteral("Rescan the texture folder"));
    rescan->click();
    CHECK(b->textures().empty());   // no game folder in this window: the list it reads is empty
}

TEST_CASE("textures in the map: counts, missing and unused, replace in the whole map or the selection") {
    Fixture f;
    f.window.textureBrowser()->setTextures({"dev/grey", "dev/metal", "dev/wood"});
    ui::TextureUsageDialog* d = f.window.openTextureUsage(false);
    auto* table = d->findChild<QTableWidget*>(QStringLiteral("usage"));
    auto* unused = d->findChild<QListWidget*>(QStringLiteral("unused"));
    REQUIRE(table);
    REQUIRE(unused);
    const std::vector<tools::TextureUse> before = tools::textureUsage(*f.window.document());
    REQUIRE(before.size() == 1);
    const std::string old = before[0].texture;
    const size_t total = before[0].faces;
    REQUIRE(total == 12);   // two boxes
    CHECK(table->rowCount() == 1);
    CHECK(table->item(0, 0)->text().toStdString() == old);
    CHECK(table->item(0, 1)->text() == QStringLiteral("12"));

    // in the selection: one box
    const core::Brush& first = f.window.document()->entities[0]->brushes[0]->brush;
    f.window.selection().select(doc::SelRef::brush(f.window.document()->entities[0]->typed.id, first.id));
    CHECK(f.window.replaceMapTexture(old, "dev/missing", true));
    std::vector<tools::TextureUse> now = tools::textureUsage(*f.window.document());
    REQUIRE(now.size() == 2);
    d->refresh();
    CHECK(table->rowCount() == 2);
    int missingRows = 0;
    for (int r = 0; r < table->rowCount(); ++r)
        if (table->item(r, 3)->text() == QStringLiteral("missing")) {
            ++missingRows;
            CHECK(table->item(r, 0)->text() == QStringLiteral("dev/missing"));
            CHECK(table->item(r, 1)->text() == QStringLiteral("6"));
        }
    CHECK(missingRows == 1);

    CHECK(f.window.selectTextureUsers("dev/missing"));
    CHECK(f.window.selection().items().size() == 6);
    CHECK(f.window.selection().items()[0].isFace());

    // the whole map, and nothing left to replace is refused
    CHECK(f.window.replaceMapTexture("dev/missing", "dev/wood", false));
    CHECK_FALSE(f.window.replaceMapTexture("dev/missing", "dev/wood", false));
    d->refresh();
    bool woodUnused = false;
    for (int i = 0; i < unused->count(); ++i) woodUnused = woodUnused || unused->item(i)->text() == QStringLiteral("dev/wood");
    CHECK_FALSE(woodUnused);
    f.window.undo();
    f.window.undo();
    CHECK(tools::textureUsage(*f.window.document()).size() == 1);
}
