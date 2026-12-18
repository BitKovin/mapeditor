// graph/graph_catalog -- see graph_catalog.h.
#include "graph/graph_catalog.h"

#include <QUuid>

#include <rgraph/rgraph.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace native::graph {

namespace {

// Lower case for case-insensitive compares and sorts.
std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// The file name up to its first '.' ("a.rgraph.json" -> "a").
std::string stemOf(const std::string& fileName) {
    return fileName.substr(0, fileName.find('.'));
}

// rel with '/' separators from a path under root.
std::string relOf(const std::filesystem::path& root, const std::filesystem::path& file) {
    std::string rel = std::filesystem::relative(file, root).generic_string();
    return rel;
}

} // namespace

std::vector<GraphEntry> graphCatalog(const std::filesystem::path& root, const std::vector<std::string>& graphValues) {
    std::vector<GraphEntry> out;
    if (root.empty()) return out;
    std::error_code ec;
    // The graphs live under <root>/scripts; a game folder without one is scanned at its root.
    std::filesystem::path base = root / "scripts";
    if (!std::filesystem::is_directory(base, ec)) base = root;
    if (!std::filesystem::is_directory(base, ec)) return out;
    for (auto it = std::filesystem::recursive_directory_iterator(base, std::filesystem::directory_options::skip_permission_denied, ec);
         !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        const std::filesystem::path& p = it->path();
        if (it->is_directory()) {
            if (p.filename().string().starts_with('.')) it.disable_recursion_pending();   // hidden folders hold no graphs
            continue;
        }
        if (p.extension() != ".json" || !p.filename().string().ends_with(".rgraph.json")) continue;
        GraphEntry e;
        e.rel = relOf(root, p);
        e.name = stemOf(p.filename().string());
        e.folder = std::filesystem::path(e.rel).parent_path().generic_string();
        e.info = graphInfo(root, e.rel);
        e.users = graphUsers(graphValues, e.rel);
        e.modified = std::filesystem::last_write_time(p, ec);
        out.push_back(std::move(e));
    }
    std::sort(out.begin(), out.end(), [](const GraphEntry& a, const GraphEntry& b) { return lower(a.rel) < lower(b.rel); });
    return out;
}

std::vector<GraphEntry> filterCatalog(const std::vector<GraphEntry>& all, const std::string& search) {
    if (search.empty()) return all;
    const std::string needle = lower(search);
    std::vector<GraphEntry> out;
    for (const GraphEntry& e : all)
        if (lower(e.rel).find(needle) != std::string::npos) out.push_back(e);
    return out;
}

std::string graphFileName(const std::string& text) {
    std::string s;
    for (unsigned char c : text) {
        c = static_cast<unsigned char>(std::tolower(c));   // lower case first, so "Vault" keeps its "v"
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_') s += static_cast<char>(c);
        else s += '_';
    }
    std::string collapsed;   // runs of '_' collapse to one
    for (char c : s)
        if (c == '_' && !collapsed.empty() && collapsed.back() == '_') continue;
        else collapsed += c;
    size_t b = collapsed.find_first_not_of('_');
    if (b == std::string::npos) return "graph";
    size_t e = collapsed.find_last_not_of('_');
    return collapsed.substr(b, e - b + 1);
}

std::string uniqueGraphPath(const std::filesystem::path& root, const std::string& folder, const std::string& name) {
    std::error_code ec;
    const std::filesystem::path dir = folder.empty() ? root : root / std::filesystem::path(folder);
    for (int i = 0;; ++i) {
        const std::string candidate = i == 0 ? name : name + "_" + std::to_string(i + 1);
        const std::string graph = (dir / (candidate + ".rgraph.json")).generic_string();
        const std::string script = (dir / (candidate + ".g.rscript")).generic_string();
        if (!std::filesystem::exists(dir / (candidate + ".rgraph.json"), ec) && !std::filesystem::exists(dir / (candidate + ".g.rscript"), ec)) {
            // rel with '/' separators under root
            return std::filesystem::relative(std::filesystem::path(graph), root).generic_string();
        }
    }
}

std::string defaultGraphName(const std::string& targetname, const std::string& mapPath) {
    const bool has = std::any_of(targetname.begin(), targetname.end(), [](unsigned char c) { return std::isalnum(c) || c == '_'; });
    if (has) return graphFileName(targetname);
    if (!mapPath.empty()) {
        const std::string map = stemOf(std::filesystem::path(mapPath).filename().string());
        if (!map.empty()) return graphFileName(map) + "_logic";
    }
    return "logic";
}

bool duplicateGraphFile(const std::filesystem::path& root, const std::string& from, const std::string& to, std::string* error) {
    auto fail = [error](const std::string& msg) { if (error) *error = msg; return false; };
    std::error_code ec;
    const std::filesystem::path src = root / std::filesystem::path(from);
    const std::filesystem::path dst = root / std::filesystem::path(to);
    if (!std::filesystem::is_regular_file(src, ec)) return fail("Graph not found: " + from);
    if (std::filesystem::exists(dst, ec)) return fail("A graph named " + to + " already exists");
    std::ifstream in(src, std::ios::binary);
    if (!in) return fail("Cannot read " + from);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    rgraph::Document doc;
    std::string err;
    if (!rgraph::Document::Load(text, doc, &err)) return fail("Cannot read " + from + ": " + err);
    doc.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
    doc.name = stemOf(dst.filename().string());
    std::filesystem::create_directories(dst.parent_path(), ec);
    std::ofstream out(dst, std::ios::binary | std::ios::trunc);
    if (!out) return fail("Cannot write " + to);
    out << doc.Save();
    return true;
}

bool renameGraphFiles(const std::filesystem::path& root, const std::string& from, const std::string& to, std::string* error) {
    auto fail = [error](const std::string& msg) { if (error) *error = msg; return false; };
    std::error_code ec;
    const std::filesystem::path src = root / std::filesystem::path(from);
    const std::filesystem::path dst = root / std::filesystem::path(to);
    if (!std::filesystem::is_regular_file(src, ec)) return fail("Graph not found: " + from);
    if (std::filesystem::exists(dst, ec)) return fail("A graph named " + to + " already exists");
    std::filesystem::create_directories(dst.parent_path(), ec);
    std::filesystem::rename(src, dst, ec);
    if (ec) return fail("Cannot rename " + from + ": " + ec.message());
    // The compiled script beside it follows the new name (when there is one).
    const std::filesystem::path script = src.parent_path() / (stemOf(src.filename().string()) + ".g.rscript");
    if (std::filesystem::is_regular_file(script, ec)) {
        const std::filesystem::path scriptTo = dst.parent_path() / (stemOf(dst.filename().string()) + ".g.rscript");
        std::filesystem::rename(script, scriptTo, ec);
        if (ec) return fail("Renamed the graph but not its script: " + ec.message());
    }
    return true;
}

} // namespace native::graph
