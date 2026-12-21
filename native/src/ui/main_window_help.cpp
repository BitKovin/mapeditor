// ui/main_window_help -- MainWindow: running actions by id, the command palette, the status bar hint source and the key help sheet (T4.7).
#include <QGuiApplication>
#include <QSettings>

#include <cmath>

#include "tools/tool_line.h"
#include "ui/box_drawing.h"
#include "ui/command_palette.h"
#include "ui/key_help_overlay.h"
#include "ui/main_window.h"
#include "ui/transform_session.h"

#include "render/viewport_window.h"

namespace native::ui {

bool MainWindow::runAction(const std::string& id, const nlohmann::json& params) {
    UiEnv ui = currentUiEnv();
    actions::ActionEnv env{&ui};
    return registry_.run(id, env, params);
}

void MainWindow::openPalette() {
    if (findChild<CommandPalette*>(QStringLiteral("palette"))) return;   // already open
    CommandPalette palette(*this);
    if (palette.exec() == QDialog::Accepted) palette.runChosen();
}

std::vector<actions::Recent> MainWindow::paletteRecent() const {
    if (!services_.settings) return {};
    return actions::recentFromJson(services_.settings->value("palette/recent").toString().toStdString());
}

void MainWindow::setPaletteRecent(const std::vector<actions::Recent>& list) {
    if (!services_.settings) return;
    services_.settings->setValue("palette/recent", QString::fromStdString(actions::recentToJson(list)));
}

std::string MainWindow::modeContext() const {
    if (transform_ && transform_->source == TransformSession::Source::Modal) return "modal:transform";
    if (meshMode()) return "mode:mesh";
    return tool_ == Tool::Box ? "tool:box" : tool_ == Tool::Decal ? "tool:decal" : "tool:select";
}

// The step of the permanent tool line, from the state, in this priority: transform, knife, clipper, measure, mesh mode, the box tool (its phase), decal, select.
tools::ToolStep MainWindow::toolStep() const {
    if (transform_) return tools::ToolStep::Transform;
    if (knife_) return tools::ToolStep::Knife;
    if (clip_) return tools::ToolStep::Clipper;
    if (measure_) return tools::ToolStep::Measure;
    if (meshMode()) return tools::ToolStep::Mesh;
    if (uv_) return tools::ToolStep::Uv;
    if (tool_ == Tool::Box) {
        if (!box_) return tools::ToolStep::BoxStart;
        return box_->phase == BoxDrawing::Phase::Outline ? tools::ToolStep::Outline : box_->phase == BoxDrawing::Phase::Hull ? tools::ToolStep::Hull : !box_->faces.empty() ? tools::ToolStep::Extrude : box_->phase == BoxDrawing::Phase::Rect ? tools::ToolStep::BoxRect : tools::ToolStep::BoxHeight;
    }
    if (tool_ == Tool::Decal) return tools::ToolStep::Decal;
    return tools::ToolStep::Select;
}

// The numbers of the step text: the points placed, the box's rectangle and height, the decal's size, the mesh element, the transform's label.
tools::ToolLineInfo MainWindow::toolLineInfo() const {
    tools::ToolLineInfo info;
    if (transform_) {
        info.label = transform_->label;
    } else if (knife_) {
        info.points = static_cast<int>(knife_->points.size());
    } else if (clip_) {
        info.points = static_cast<int>(clip_->pts.size());
    } else if (measure_) {
        info.points = static_cast<int>(measure_->pts.size());
    } else if (meshMode()) {
        info.element = meshElement();
    } else if (tool_ == Tool::Box && box_ && (box_->phase == BoxDrawing::Phase::Outline || box_->phase == BoxDrawing::Phase::Hull)) {
        info.points = static_cast<int>(box_->points.size());
    } else if (tool_ == Tool::Box && box_ && !box_->faces.empty()) {
        info.points = static_cast<int>(box_->faces.size());
        info.h = box_->height;
    } else if (tool_ == Tool::Box && box_) {
        if (box_->phase == BoxDrawing::Phase::Rect) {   // the drag in progress: the rectangle from the press to the pointer (Shift keeps it square)
            const bool square = QGuiApplication::queryKeyboardModifiers().testFlag(Qt::ShiftModifier);
            const tools::Rect r = tools::rectFromDrag(box_->plane, box_->start, box_->current, square);
            info.w = std::fabs(r.du);
            info.d = std::fabs(r.dv);
        } else {
            info.w = std::fabs(box_->rect.du);
            info.d = std::fabs(box_->rect.dv);
            info.h = std::fabs(box_->height);
        }
    } else if (tool_ == Tool::Decal) {
        info.decalW = decalParams_.width;
        info.decalH = decalParams_.height;
    }
    info.sharedPivot = !meshMode() && selection_ && transformSelection().size() > 1;
    info.filter = selectFilter_ == tools::SelectFilter::Brushes ? "brushes" : selectFilter_ == tools::SelectFilter::Entities ? "entities" : selectFilter_ == tools::SelectFilter::Faces ? "faces" : "";
    return info;
}

// The permanent tool line: what the next click does, then the keys of the step's context (DX.2).
std::string MainWindow::hintText() const {
    const tools::ToolStep step = toolStep();
    return tools::toolLine(tools::toolStepText(step, toolLineInfo()), actions::hintFor(registry_, keymap_, tools::toolStepContext(step)));
}

bool MainWindow::keyHelpShown() const { return keyHelp_ && keyHelp_->isVisible(); }

void MainWindow::showKeyHelp(bool show) {
    if (!show) {
        if (keyHelp_) keyHelp_->hide();
        return;
    }
    if (!keyHelp_) {
        keyHelp_ = new KeyHelpOverlay(this);
        QObject::connect(this, &MainWindow::keymapChanged, keyHelp_, [this] {
            if (keyHelp_->isVisible()) keyHelp_->setSections(actions::keyHelpSections(registry_, keymap_, router_.activeContexts()));
        });
    }
    keyHelp_->setSections(actions::keyHelpSections(registry_, keymap_, router_.activeContexts()));
    QRect area = frameGeometry();
    if (render::ViewportWindow* vp = activeViewport()) {
        for (const ViewportPanel& p : panels_)
            if (p.window == vp) area = QRect(p.container->mapToGlobal(QPoint(0, 0)), p.container->size());
    }
    keyHelp_->showOver(area);
}

} // namespace native::ui
