// graph/graph_info -- the state of a graph file of the game folder as data, Qt-widget-free: whether it reads, whether the script generated
// beside it is up to date, how many variables it has and how many entities of the level use it, and the one-line status text the Details
// graph row shows under the field (DX.8a).
// Thread: any (pure).
// Spec: 15_DEVELOPER_EXPERIENCE.md §4.3 (DX.8a).
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace native::graph {

// Where a graph file stands: `Missing` is the file itself, `Broken` is a file that does not load.
enum class CompileState { Compiled, OutOfDate, NotCompiled, Broken, Missing };

struct GraphInfo {
    CompileState state = CompileState::Missing;
    int variables = 0;      // the graph's variables (0 unless the file loaded)
    int exposed = 0;        // how many of them are exposed
    std::string error;      // Broken: the message of the failed load
};

// Reads <root>/<rel> (rel with '/' separators): Missing when the file is absent; Broken when rgraph::Document::Load fails
// (error = its message); else Compiled when <name>.g.rscript exists beside it and is not older than the graph, OutOfDate when it is
// older, NotCompiled when it is absent.
GraphInfo graphInfo(const std::filesystem::path& root, const std::string& rel);

// How many of `graphValues` (the values of the "graph" keyvalues of the level's entities) equal `rel`. The graph module does not
// depend on doc, so the caller collects the values.
int graphUsers(const std::vector<std::string>& graphValues, const std::string& rel);

// The status line: "compiled · 3 variables · used by 2 entities" (middle dot U+00B7 with spaces; "1 variable",
// "used by 1 entity", "not used"); Missing is "file not found", Broken "cannot be read: <error>", OutOfDate "out of date",
// NotCompiled "not compiled".
std::string graphStatusText(const GraphInfo& info, int users);

} // namespace native::graph
