// graph/graph_info -- see graph_info.h.
#include "graph/graph_info.h"

#include <rgraph/rgraph.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace native::graph {

GraphInfo graphInfo(const std::filesystem::path& root, const std::string& rel) {
    GraphInfo info;
    if (root.empty() || rel.empty()) return info;   // Missing
    const std::filesystem::path file = root / std::filesystem::path(rel);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec)) return info;
    std::ifstream in(file, std::ios::binary);
    if (!in) return info;
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    rgraph::Document doc;
    std::string err;
    if (!rgraph::Document::Load(text, doc, &err)) {
        info.state = CompileState::Broken;
        info.error = err;
        return info;
    }
    info.variables = static_cast<int>(doc.variables.size());
    info.exposed = static_cast<int>(std::count_if(doc.variables.begin(), doc.variables.end(), [](const rgraph::Variable& v) { return v.expose; }));
    // The compiled script: <name>.rgraph.json -> <name>.g.rscript beside it (the graph panel writes it under that name).
    const std::string name = file.filename().string();
    const std::string stem = name.substr(0, name.find('.'));
    const std::filesystem::path script = file.parent_path() / (stem + ".g.rscript");
    if (!std::filesystem::is_regular_file(script, ec)) {
        info.state = CompileState::NotCompiled;
        return info;
    }
    const auto gt = std::filesystem::last_write_time(file, ec);
    const auto st = std::filesystem::last_write_time(script, ec);
    info.state = (!ec && st < gt) ? CompileState::OutOfDate : CompileState::Compiled;
    return info;
}

int graphUsers(const std::vector<std::string>& graphValues, const std::string& rel) {
    return static_cast<int>(std::count(graphValues.begin(), graphValues.end(), rel));
}

std::string graphStatusText(const GraphInfo& info, int users) {
    switch (info.state) {
        case CompileState::Missing: return "file not found";
        case CompileState::Broken: return "cannot be read: " + info.error;
        case CompileState::NotCompiled: return "not compiled";
        case CompileState::OutOfDate: return "out of date";
        case CompileState::Compiled: break;
    }
    std::string s = "compiled \xC2\xB7 ";
    s += std::to_string(info.variables);
    s += info.variables == 1 ? " variable" : " variables";
    s += " \xC2\xB7 ";
    if (users <= 0) s += "not used";
    else {
        s += "used by ";
        s += std::to_string(users);
        s += users == 1 ? " entity" : " entities";
    }
    return s;
}

} // namespace native::graph
