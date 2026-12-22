// ui/arrange_actions -- see arrange_actions.h.
#include "ui/arrange_actions.h"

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

int axisOf(const json& p) {
    const std::string a = p.is_object() ? p.value("axis", std::string("x")) : std::string("x");
    return a == "y" ? 1 : a == "z" ? 2 : 0;
}

ActionDef arrange(const char* id, const char* label, const char* description, std::function<void(MainWindow&, const json&)> run, bool separator = false) {
    ActionDef d;
    d.id = id;
    d.label = label;
    d.category = "Edit";
    d.description = description;
    d.menu = "&Edit/&Arrange";
    d.menuSeparatorBefore = separator;
    d.contexts = {"area:viewport"};
    d.enabled = [](const ActionEnv& env, const json&) {
        MainWindow* w = windowOf(env);
        return w && w->canSelectItems() && !w->selection().empty();
    };
    d.run = [run](ActionEnv& env, const Invocation& inv) {
        if (MainWindow* w = windowOf(env)) run(*w, inv.params);
    };
    return d;
}

} // namespace

void registerArrangeActions(actions::Registry& r) {
    r.add(arrange("edit.array", "Array...", "Makes copies of the selection, each moved one step further than the one before.",
                  [](MainWindow& w, const json&) { w.openArrayDialog(false); }));
    r.add(arrange("edit.radial_array", "Radial array...", "Makes copies of the selection turned around a centre.",
                  [](MainWindow& w, const json&) { w.openArrayDialog(true); }));
    {
        ActionDef d = arrange("edit.mirror_copy", "Mirrored copy", "Copies the selection and mirrors the copy so that it stands next to the original.",
                              [](MainWindow& w, const json& p) { w.mirrorCopySelected(axisOf(p)); });
        d.params = json{{"axis", "x"}};
        d.variants = {{"Across &X", {{"axis", "x"}}}, {"Across &Y (up)", {{"axis", "y"}}}, {"Across &Z", {{"axis", "z"}}}};
        d.menu = "&Edit/&Arrange/&Mirrored copy";
        r.add(std::move(d));
    }
    {
        ActionDef d = arrange("edit.align", "Align", "Lines the selected objects up with each other on one axis.",
                              [](MainWindow& w, const json& p) {
                                  const std::string to = p.is_object() ? p.value("to", std::string("min")) : std::string("min");
                                  w.alignSelected(axisOf(p), to == "max" ? tools::AlignTo::Max : to == "center" ? tools::AlignTo::Center : tools::AlignTo::Min);
                              },
                              true);
        d.params = json{{"axis", "x"}, {"to", "min"}};
        d.variants.clear();
        for (const char* axis : {"x", "y", "z"})
            for (const char* to : {"min", "center", "max"})
                d.variants.push_back({std::string(axis[0] == 'x' ? "X" : axis[0] == 'y' ? "Y (up)" : "Z") + " " + (std::string(to) == "min" ? "low side" : std::string(to) == "max" ? "high side" : "middle"),
                                      {{"axis", axis}, {"to", to}}});
        d.menu = "&Edit/&Arrange/A&lign";
        r.add(std::move(d));
    }
    {
        ActionDef d = arrange("edit.distribute", "Distribute", "Spaces the selected objects evenly between the first and the last one on an axis.",
                              [](MainWindow& w, const json& p) { w.distributeSelected(axisOf(p)); });
        d.params = json{{"axis", "x"}};
        d.variants = {{"Along &X", {{"axis", "x"}}}, {"Along &Y (up)", {{"axis", "y"}}}, {"Along &Z", {{"axis", "z"}}}};
        d.menu = "&Edit/&Arrange/&Distribute";
        r.add(std::move(d));
    }
    r.add(arrange("brush.origin_to_centre", "Origin to centre", "Puts the origin of the selected brush entities in the middle of their brushes.",
                  [](MainWindow& w, const json&) { w.originToCentreSelected(); }, true));
    {
        ActionDef d = arrange("edit.set_pivot", "Set pivot at pointer", "Puts a temporary pivot on the corner or point under the pointer; rotate, scale and flip turn around it.",
                              [](MainWindow& w, const json&) { w.setPivotAtPointer(); }, true);
        d.enabled = [](const ActionEnv& env, const json&) { MainWindow* w = windowOf(env); return w && w->canSelectItems(); };
        r.add(std::move(d));
    }
    {
        ActionDef d = arrange("edit.clear_pivot", "Clear pivot", "Removes the temporary pivot: things turn around their middle again.",
                              [](MainWindow& w, const json&) { w.clearPivot(); }, false);
        d.enabled = [](const ActionEnv& env, const json&) { MainWindow* w = windowOf(env); return w && w->pivotPoint().has_value(); };
        r.add(std::move(d));
    }
    {
        ActionDef d = arrange("brush.origin_to_pivot", "Origin to pivot", "Puts the origin of the selected brush entities on the temporary pivot.",
                              [](MainWindow& w, const json&) { w.originToPivotSelected(); }, true);
        d.enabled = [](const ActionEnv& env, const json&) { MainWindow* w = windowOf(env); return w && w->pivotPoint().has_value() && w->canSelectItems(); };
        r.add(std::move(d));
    }
    {
        ActionDef d = arrange("edit.orientation", "Transform orientation", "The axes of the gizmo and of the X / Y / Z locks: the world's, the object's own, the selected face's normal or the view's.",
                              [](MainWindow& w, const json& p) {
                                  const std::string to = p.is_object() ? p.value("to", std::string("world")) : std::string("world");
                                  w.setOrientation(to == "local" ? tools::Orientation::Local : to == "face" ? tools::Orientation::Face : to == "view" ? tools::Orientation::View : tools::Orientation::World);
                              },
                              true);
        d.params = json{{"to", "world"}};
        d.variants = {{"&World", {{"to", "world"}}}, {"&Local", {{"to", "local"}}}, {"&Face normal", {{"to", "face"}}}, {"&View", {{"to", "view"}}}};
        d.menu = "&Edit/&Arrange/Transform &orientation";
        d.enabled = [](const ActionEnv& env, const json&) { return windowOf(env) != nullptr; };
        r.add(std::move(d));
    }
    {
        ActionDef d = arrange("edit.copy_keys", "Copy entity keys", "Remembers the key values of the selected entity (not its targetname).",
                              [](MainWindow& w, const json&) { w.copyEntityKeys(); }, true);
        d.menu = "&Edit";
        r.add(std::move(d));
    }
    {
        ActionDef d = arrange("edit.paste_keys", "Paste entity keys", "Writes the remembered key values on every selected entity.",
                              [](MainWindow& w, const json&) { w.pasteEntityKeys(); });
        d.menu = "&Edit";
        r.add(std::move(d));
    }
    {
        ActionDef d = arrange("view.links", "Entity links...", "What the selected entity targets and what targets it; a double click goes there.",
                              [](MainWindow& w, const json&) { w.openEntityLinks(true); });
        d.category = "View";
        d.menu = "&View";
        d.enabled = [](const ActionEnv& env, const json&) { return windowOf(env) != nullptr; };
        r.add(std::move(d));
    }
    {
        ActionDef d = arrange("edit.paste_in_place", "Paste in place", "Pastes the copied items exactly where they were copied from.",
                              [](MainWindow& w, const json&) { w.pasteClipboard(); });
        d.enabled = [](const ActionEnv& env, const json&) {
            MainWindow* w = windowOf(env);
            return w && w->canSelectItems();
        };
        r.add(std::move(d));
    }
}

} // namespace native::ui
