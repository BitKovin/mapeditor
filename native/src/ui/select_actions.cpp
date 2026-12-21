// ui/select_actions -- see select_actions.h.
#include "ui/select_actions.h"

#include <string>

#include "ui/app_actions.h"
#include "ui/main_window.h"

namespace native::ui {

namespace {

using actions::ActionDef;
using actions::ActionEnv;
using actions::Invocation;
using json = nlohmann::json;

MainWindow* windowOf(const ActionEnv& env) {
    const UiEnv* u = env.as<UiEnv>();
    return u ? u->window : nullptr;
}

void add(actions::Registry& r, const char* id, const char* label, const char* description, bool separator, std::function<bool(MainWindow&)> enabled,
         std::function<void(MainWindow&, const json&)> run) {
    ActionDef d;
    d.id = id;
    d.label = label;
    d.category = "Edit";
    d.description = description;
    if (label && *label && separator) d.menuSeparatorBefore = true;
    if (std::string(id) != "edit.nudge") d.menu = "&Edit";
    d.contexts = {"area:viewport", "tool:select"};
    d.enabled = [enabled](const ActionEnv& env, const json&) {
        MainWindow* w = windowOf(env);
        return w && enabled(*w);
    };
    d.run = [run](ActionEnv& env, const Invocation& inv) {
        if (auto* w = windowOf(env)) run(*w, inv.params);
    };
    r.add(std::move(d));
}

} // namespace

void registerSelectActions(actions::Registry& r) {
    add(r, "edit.select_all", "Select all", "Selects every brush, point entity and prefab instance that is not hidden.", true,
        [](MainWindow& w) { return w.canSelectItems(); }, [](MainWindow& w, const json&) { w.selectAllItems(); });
    add(r, "edit.select_invert", "Invert selection", "Selects everything that is not selected now.", false,
        [](MainWindow& w) { return w.canSelectItems(); }, [](MainWindow& w, const json&) { w.invertSelectionItems(); });
    add(r, "edit.select_none", "Select none", "Clears the selection (Esc first leaves the origin of an entity when that is being edited).", false,
        [](MainWindow& w) { return w.canSelectItems() && !w.selection().empty() && w.originSelected().empty(); }, [](MainWindow& w, const json&) { w.deselectAll(); });
    add(r, "edit.selection_undo", "Undo selection", "Goes back to what was selected before; the map is not changed.", true,
        [](MainWindow& w) { return w.canSelectItems(); }, [](MainWindow& w, const json&) { w.selectionBack(); });
    add(r, "edit.selection_redo", "Redo selection", "Goes forward again after Undo selection.", false,
        [](MainWindow& w) { return w.canSelectItems(); }, [](MainWindow& w, const json&) { w.selectionForward(); });

    {
        ActionDef d;
        d.id = "edit.select_similar";
        d.label = "Select similar";
        d.category = "Edit";
        d.description = "Selects everything that has the same class, texture or prefab file as the selection.";
        d.menu = "&Edit/Select &similar";
        d.contexts = {"area:viewport"};
        d.params = json{{"kind", "class"}};
        d.variants = {{"Same &class", {{"kind", "class"}}}, {"Same &texture", {{"kind", "texture"}}}, {"Same &prefab", {{"kind", "prefab"}}}};
        d.enabled = [](const ActionEnv& env, const json&) {
            MainWindow* w = windowOf(env);
            return w && w->canSelectItems() && !w->selection().empty();
        };
        d.run = [](ActionEnv& env, const Invocation& inv) {
            if (auto* w = windowOf(env)) w->selectSimilar(inv.params.is_object() ? inv.params.value("kind", std::string("class")) : "class");
        };
        r.add(std::move(d));
    }

    {
        ActionDef d;
        d.id = "edit.select_filter";
        d.label = "Selection filter";
        d.category = "Edit";
        d.description = "Limits what clicks, box selections and Select all pick: everything, only brushes, only entities, or only faces.";
        d.kind = actions::ActionKind::Toggle;
        d.menu = "&Edit/Selection &filter";
        d.params = json{{"filter", "all"}};
        d.variants = {{"&Everything", {{"filter", "all"}}}, {"&Brushes only", {{"filter", "brushes"}}}, {"E&ntities only", {{"filter", "entities"}}}, {"&Faces only", {{"filter", "faces"}}}};
        d.enabled = [](const ActionEnv& env, const json&) { return windowOf(env) != nullptr; };
        const auto filterOf = [](const json& p) {
            const std::string f = p.is_object() ? p.value("filter", std::string("all")) : std::string("all");
            return f == "brushes" ? tools::SelectFilter::Brushes : f == "entities" ? tools::SelectFilter::Entities : f == "faces" ? tools::SelectFilter::Faces : tools::SelectFilter::All;
        };
        d.checked = [filterOf](const ActionEnv& env, const json& p) {
            const MainWindow* w = windowOf(env);
            return w && w->selectFilter() == filterOf(p);
        };
        d.run = [filterOf](ActionEnv& env, const Invocation& inv) {
            if (auto* w = windowOf(env)) w->setSelectFilter(filterOf(inv.params));
        };
        r.add(std::move(d));
    }

    {
        ActionDef d;
        d.id = "edit.select_coplanar";
        d.label = "Select coplanar faces";
        d.category = "Edit";
        d.description = "Adds every face that lies in the plane of the selected face (or the one under the pointer), in its entity or the whole map; the faces then drag together.";
        d.menu = "&Edit/Select &similar";
        d.contexts = {"area:viewport"};
        d.params = json{{"scope", "entity"}};
        d.variants = {{"Coplanar faces in the &entity", {{"scope", "entity"}}}, {"Coplanar faces in the &map", {{"scope", "map"}}}};
        d.enabled = [](const ActionEnv& env, const json&) {
            MainWindow* w = windowOf(env);
            return w && w->canSelectItems();
        };
        d.run = [](ActionEnv& env, const Invocation& inv) {
            const UiEnv* u = env.as<UiEnv>();
            if (!u || !u->window) return;
            const json p = inv.params.is_object() ? inv.params : json::object();
            std::optional<doc::SelRef> clicked;
            if (p.contains("faceId")) clicked = doc::SelRef::face(p.value("entityId", std::string()), p.value("brushId", std::string()), p.value("faceId", 0u));
            u->window->selectCoplanar(p.value("scope", std::string("entity")) == "map", clicked, u->viewport);
        };
        r.add(std::move(d));
    }

    {
        ActionDef d;
        d.id = "view.measure";
        d.label = "Measure distance";
        d.category = "View";
        d.kind = actions::ActionKind::Toggle;
        d.description = "Click two points in a viewport: the distance, the per-axis deltas and the length along the ground are shown in the status bar. Esc ends it.";
        d.menu = "&View";
        d.menuSeparatorBefore = true;
        d.contexts = {"area:viewport", "tool:select", "tool:measure"};
        d.enabled = [](const ActionEnv& env, const json&) {
            MainWindow* w = windowOf(env);
            return w && (w->measureActive() || w->canSelectItems());
        };
        d.checked = [](const ActionEnv& env, const json&) {
            MainWindow* w = windowOf(env);
            return w && w->measureActive();
        };
        d.run = [](ActionEnv& env, const Invocation&) {
            MainWindow* w = windowOf(env);
            if (!w) return;
            if (w->measureActive()) w->stopMeasure();
            else w->startMeasure();
        };
        r.add(std::move(d));
    }

    ActionDef d;
    d.id = "edit.nudge";
    d.label = "Nudge selection";
    d.category = "Edit";
    d.description = "Moves the selection one grid step (the arrows along the screen's ground axes, PageUp / PageDown up and down; fine = an eighth of the step).";
    d.contexts = {"area:viewport"};
    d.params = json{{"key", "left"}, {"fine", false}};
    d.variants = {{"&Left", {{"key", "left"}}}, {"&Right", {{"key", "right"}}}, {"&Forward", {{"key", "up"}}}, {"&Back", {{"key", "down"}}}, {"&Up", {{"key", "pageup"}}}, {"&Down", {{"key", "pagedown"}}}};
    d.enabled = [](const ActionEnv& env, const json&) {
        const MainWindow* w = windowOf(env);
        return w && w->canNudge();
    };
    d.run = [](ActionEnv& env, const Invocation& inv) {
        if (auto* w = windowOf(env)) w->nudgeSelected(inv.params.is_object() ? inv.params.value("key", std::string("left")) : "left", inv.params.is_object() && inv.params.value("fine", false));
    };
    r.add(std::move(d));
}

} // namespace native::ui
