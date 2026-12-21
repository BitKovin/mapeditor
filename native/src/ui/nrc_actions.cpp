// ui/nrc_actions -- see nrc_actions.h.
#include "ui/nrc_actions.h"

#include <string>

#include "render/viewport_window.h"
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

// Nothing modal is running: a mode key or a selection command may act.
bool calm(const MainWindow& w) { return !w.transforming() && !w.knifing(); }
bool hasDocument(const MainWindow& w) { return w.document() != nullptr; }
bool hasSelection(MainWindow& w) { return w.document() && !w.meshMode() && calm(w) && !w.selection().empty(); }

ActionDef make(const char* id, const char* label, const char* category, const char* description, const char* menu, std::function<bool(MainWindow&)> enabled,
               std::function<void(MainWindow&, const json&)> run) {
    ActionDef d;
    d.id = id;
    d.label = label;
    d.category = category;
    d.description = description;
    d.menu = menu;
    d.contexts = {"area:viewport"};
    d.enabled = [enabled](const ActionEnv& env, const json&) {
        MainWindow* w = windowOf(env);
        return w && enabled(*w);
    };
    d.run = [run](ActionEnv& env, const Invocation& inv) {
        if (auto* w = windowOf(env)) run(*w, inv.params);
    };
    return d;
}

tools::mesh::SelMode elementOf(const json& p) {
    const std::string e = p.is_object() ? p.value("element", std::string("vertex")) : "vertex";
    return e == "edge" ? tools::mesh::SelMode::Edge : e == "face" ? tools::mesh::SelMode::Face : tools::mesh::SelMode::Vertex;
}

} // namespace

void registerNrcActions(actions::Registry& r) {
    r.add(make("tool.toggle", "Brush tool on / off", "Tools", "Starts the brush (box) tool; pressing it again goes back to the select tool.", "&Tools",
               [](MainWindow& w) { return hasDocument(w) && calm(w); }, [](MainWindow& w, const json&) { w.toggleBrushTool(); }));
    {
        ActionDef d = make("tool.uv", "UV mode", "Tools",
                           "Edits the texture of the selected faces on the surface: drag to shift, the ring to rotate, a handle to scale; pressing it again leaves the mode.",
                           "&Tools", [](MainWindow& w) { return hasDocument(w) && calm(w); }, [](MainWindow& w, const json&) { w.toggleUvMode(); });
        d.kind = actions::ActionKind::Toggle;
        d.checked = [](const actions::ActionEnv& env, const json&) { auto* w = windowOf(env); return w && w->uvMode(); };
        r.add(std::move(d));
    }
    {
        ActionDef d = make("uv.cancel", "Leave the UV mode", "Tools", "Leaves the UV mode.", "", [](MainWindow& w) { return w.uvMode(); },
                           [](MainWindow& w, const json&) { w.stopUvMode(QStringLiteral("Select tool")); });
        d.contexts = {"tool:uv"};
        d.kind = actions::ActionKind::Modal;
        r.add(std::move(d));
    }
    {
        ActionDef d = make("tool.component", "Drag vertices / edges / faces", "Tools",
                           "Edits the vertices, edges or faces of the selected brush (mesh mode); pressing the same key again goes back to the select tool.", "&Tools",
                           [](MainWindow& w) { return hasDocument(w) && calm(w) && (w.meshMode() || !w.selection().empty()); },
                           [](MainWindow& w, const json& p) { w.componentMode(elementOf(p)); });
        d.params = json{{"element", "vertex"}};
        d.variants = {{"Drag &vertices", {{"element", "vertex"}}}, {"Drag &edges", {{"element", "edge"}}}, {"Drag &faces", {{"element", "face"}}}};
        r.add(std::move(d));
    }
    {
        ActionDef d = make("brush.clip_flip", "Clipper: flip side", "Brush", "Turns the clip plane round, so Enter cuts away the other side.", "",
                           [](MainWindow& w) { return w.clipperActive(); }, [](MainWindow& w, const json&) { w.flipClipper(); });
        d.contexts = {"brush:clipper"};
        d.kind = actions::ActionKind::Modal;
        r.add(std::move(d));
    }
    r.add(make("edit.select_expand", "Expand to entities", "Edit", "Selects the whole brush entity of every selected brush or face.", "&Edit", hasSelection,
               [](MainWindow& w, const json&) { w.selectRelated(false); }));
    r.add(make("edit.select_connected", "Select connected", "Edit", "Adds every entity linked to the selected ones through target and the other reference keys.",
               "&Edit", hasSelection, [](MainWindow& w, const json&) { w.selectRelated(true); }));
    r.add(make("edit.connect", "Connect entities", "Edit", "Points the first selected entity's target at the other selected entities.", "&Edit", hasSelection,
               [](MainWindow& w, const json&) { w.connectSelected(); }));
    r.add(make("edit.duplicate_unique", "Clone unique", "Edit", "Duplicates the selection; copied names and links are tied to the copies, not to the originals.",
               "&Edit", hasSelection, [](MainWindow& w, const json&) { w.duplicateUniqueSelected(); }));
    r.add(make("edit.move_to_entity", "Move to last entity", "Edit", "Moves the selected brushes into the brush entity that was selected last.", "&Edit",
               hasSelection, [](MainWindow& w, const json&) { w.moveSelectedToLastEntity(); }));
    r.add(make("edit.paste_camera", "Paste at camera", "Edit", "Pastes where the active view looks instead of where the items were copied from.", "&Edit",
               [](MainWindow& w) { return hasDocument(w) && !w.meshMode() && calm(w); }, [](MainWindow& w, const json&) { w.pasteAtCamera(); }));
    r.add(make("edit.move_to_camera", "Move to camera", "Edit", "Moves the selection to where the active view looks (snapped to the grid).", "&Edit",
               hasSelection, [](MainWindow& w, const json&) { w.moveSelectionToCamera(); }));
    r.add(make("view.frame_selection", "Frame selection", "View", "Points every view at the selection.", "&View",
               [](MainWindow& w) { return hasDocument(w) && !w.selection().empty(); }, [](MainWindow& w, const json&) { w.frameItems(true); }));
    r.add(make("view.frame_all", "Frame all", "View", "Points every view at the whole map.", "&View", hasDocument,
               [](MainWindow& w, const json&) { w.frameItems(false); }));
    r.add(make("view.next_viewport", "Next view", "View", "Makes the next viewport the active one.", "&View", [](MainWindow&) { return true; },
               [](MainWindow& w, const json&) { w.nextViewport(); }));
    {
        ActionDef d = make("camera.mode_cycle", "Camera mode: next / previous", "Camera", "Steps the active viewport through fly, orbit, top, front and side.", "",
                           [](MainWindow& w) { return w.activeViewport() != nullptr; },
                           [](MainWindow& w, const json& p) { w.cycleCameraMode(p.is_object() ? p.value("step", 1) : 1); });
        d.params = json{{"step", 1}};
        r.add(std::move(d));
    }
    r.add(make("view.maximize", "Maximize view", "View", "Shows the active viewport alone; pressing it again brings the others back.", "&View",
               [](MainWindow& w) { return w.activeViewport() != nullptr; }, [](MainWindow& w, const json&) { w.toggleMaximizeViewport(static_cast<size_t>(w.activeViewportIndex())); }));
    r.add(make("view.fullscreen", "Full screen", "View", "Makes the editor window fill the screen, and back.", "&View", [](MainWindow&) { return true; },
               [](MainWindow& w, const json&) { w.toggleFullScreen(); }));
    {
        ActionDef d = make("view.sizes", "Size labels", "View", "Shows or hides the size of the selection in the active viewport.", "&View",
                           [](MainWindow& w) { return w.activeViewport() != nullptr; },
                           [](MainWindow& w, const json&) {
                               render::ViewportWindow* vp = w.activeViewport();
                               render::ViewportSettings s = vp->rig().settings();
                               s.showSizes = !s.showSizes;
                               vp->rig().applySettings(s);
                               vp->viewChanged();
                           });
        d.kind = actions::ActionKind::Toggle;
        d.checked = [](const ActionEnv& env, const json&) {
            MainWindow* w = windowOf(env);
            render::ViewportWindow* vp = w ? w->activeViewport() : nullptr;
            return vp && vp->rig().settings().showSizes;
        };
        r.add(std::move(d));
    }
}

} // namespace native::ui
