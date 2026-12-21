// tools/map_check -- the map problems checker (DX.10): what is wrong or suspicious in a map, one line per problem with the things to select.
// Errors are what will not work in the game (a missing file, a reference to nothing); warnings are what looks like a mistake.
// Thread: any (pure; it reads files of the game folder).
// Spec: native_rewrite/15_DEVELOPER_EXPERIENCE.md 6.2.
#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/entdef.h"
#include "core/profile.h"
#include "doc/document.h"
#include "doc/selection.h"

namespace native::tools {

struct MapProblem {
    bool error = false;
    std::string rule;                  // "texture", "asset", "graph", "reference", "key", "range", "class", "empty", "far"
    std::string message;
    std::vector<doc::SelRef> select;   // what a click on the line selects
};

struct MapCheckContext {
    const core::EntityDefinitions* definitions = nullptr;   // null: the class rules are skipped
    std::filesystem::path assetsRoot;                       // empty: the file rules are skipped
    core::GameProfile profile;
    // What is wrong with a graph file ("" = nothing): {error, text}. Null = graphs are not checked.
    struct GraphState {
        bool error = false;
        std::string problem;
    };
    std::function<GraphState(const std::string& rel)> graph;
};

// Errors first, then warnings; each rule reports one line per offending thing (a missing texture: one line, all its faces' brushes).
std::vector<MapProblem> checkMap(const doc::DocumentVersion& doc, const MapCheckContext& context);

// "2 errors, 1 warning", "1 warning", "" when there is nothing.
std::string problemSummary(const std::vector<MapProblem>& problems);

} // namespace native::tools
