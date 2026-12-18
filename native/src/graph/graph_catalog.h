// graph/graph_catalog -- the graphs of the game folder as data for the Graph Picker window (DX.8b): every *.rgraph.json under the
// scripts folder with its compile state, variables and users, search filtering, file-name and path helpers for new graphs, and the
// file operations (duplicate with a new id, rename with its compiled script) the picker's context menu asks for. Qt core types only,
// no widgets.
// Thread: any (pure, except the file operations).
// Spec: 15_DEVELOPER_EXPERIENCE.md §4.3 (DX.8b).
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "graph/graph_info.h"

namespace native::graph {

// One graph file of the game folder as the picker lists it.
struct GraphEntry {
    std::string rel;       // "scripts/doors/vault.rgraph.json" ('/' separators, relative to the game folder)
    std::string name;      // "vault" (the file name up to its first '.')
    std::string folder;    // "scripts/doors"
    GraphInfo info;
    int users = 0;
    std::filesystem::file_time_type modified{};
};

// Every *.rgraph.json under <root>/scripts (under <root> itself when there is no scripts folder), folders starting with '.' skipped,
// sorted by rel case-insensitively; `users` counted with graphUsers(graphValues, rel) and `info` with graphInfo.
std::vector<GraphEntry> graphCatalog(const std::filesystem::path& root, const std::vector<std::string>& graphValues);

// The entries whose rel contains `search` case-insensitively (an empty search keeps all).
std::vector<GraphEntry> filterCatalog(const std::vector<GraphEntry>& all, const std::string& search);

// A file name made of [a-z0-9_] from `text`: lower case, every other character becomes '_', runs collapsed, '_' trimmed from the
// ends; "graph" when nothing is left.
std::string graphFileName(const std::string& text);

// "<folder>/<name>.rgraph.json" with "_2", "_3" ... appended to the name until neither that graph nor its .g.rscript exists under
// `root` (folder may be empty = the root itself).
std::string uniqueGraphPath(const std::filesystem::path& root, const std::string& folder, const std::string& name);

// The default name of a new graph: graphFileName(targetname) when it has something to work with, else "<map>_logic" (map = the map
// file name up to its first '.'), else "logic".
std::string defaultGraphName(const std::string& targetname, const std::string& mapPath);

// Copies <root>/from to <root>/to with a new document id (a fresh UUID) and the name of `to`; false + error when `from` cannot be
// read or `to` already exists.
bool duplicateGraphFile(const std::filesystem::path& root, const std::string& from, const std::string& to, std::string* error);

// Renames <root>/from to <root>/to and its .g.rscript (when present) to match; false + error when `to` exists or `from` is missing.
bool renameGraphFiles(const std::filesystem::path& root, const std::string& from, const std::string& to, std::string* error);

} // namespace native::graph
