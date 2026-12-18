// tools/asset_picker_model -- see asset_picker_model.h.
#include "tools/asset_picker_model.h"

#include <algorithm>
#include <cctype>

namespace native::tools {

namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// The path of `file` under `root` with '/' separators, or nullopt when `file` is not inside `root` (weakly_canonical comparison;
// root itself does not count).
std::optional<std::string> relativeUnder(const std::filesystem::path& root, const std::filesystem::path& file) {
    std::error_code ec;
    const std::filesystem::path wr = std::filesystem::weakly_canonical(root, ec);
    const std::filesystem::path wf = std::filesystem::weakly_canonical(file, ec);
    if (ec) return std::nullopt;
    auto r = wr.begin(), f = wf.begin();
    while (r != wr.end() && f != wf.end() && *r == *f) {
        ++r;
        ++f;
    }
    if (r != wr.end() || f == wf.end()) return std::nullopt;
    std::string out;
    for (; f != wf.end(); ++f) {
        if (!out.empty()) out += '/';
        out += f->string();
    }
    return out;
}

} // namespace

std::vector<std::string> assetExtensions(const std::string& type, const std::string& key) {
    const bool isModel = type == "model" || key == "model" || (key.size() >= 10 && key.compare(key.size() - 10, 10, "model_path") == 0);
    return isModel ? std::vector<std::string>{".obj", ".gltf", ".glb"} : std::vector<std::string>{};
}

std::optional<std::string> gameRelative(const std::filesystem::path& root, const std::filesystem::path& file) {
    if (root.empty() || file.empty()) return std::nullopt;
    return relativeUnder(root, file);
}

bool assetExists(const std::filesystem::path& root, const std::string& value) {
    if (value.empty()) return true;
    if (root.empty()) return false;
    std::error_code ec;
    return std::filesystem::is_regular_file(root / value, ec);
}

std::vector<std::string> listAssets(const std::filesystem::path& root, const std::vector<std::string>& exts,
                                    const std::string& search, size_t limit) {
    std::vector<std::string> out;
    if (root.empty()) return out;
    std::vector<std::string> wanted;
    for (const std::string& e : exts) wanted.push_back(lower(e));
    const std::string needle = lower(search);
    std::error_code ec;
    std::filesystem::recursive_directory_iterator it(root, std::filesystem::directory_options::skip_permission_denied, ec);
    const std::filesystem::recursive_directory_iterator end;
    for (; !ec && it != end; it.increment(ec)) {
        if (ec) break;
        const std::filesystem::directory_entry& d = *it;
        if (d.is_directory()) {
            if (d.path().filename().string().starts_with('.')) it.disable_recursion_pending();
            continue;
        }
        if (!d.is_regular_file()) continue;
        const std::optional<std::string> rel = relativeUnder(root, d.path());
        if (!rel || rel->empty()) continue;
        // The extensions match as case-insensitive suffixes of the file name, so ".rgraph.json" works (its extension() is ".json").
        if (!wanted.empty()) {
            const std::string name = lower(d.path().filename().string());
            const bool matched = std::any_of(wanted.begin(), wanted.end(), [&name](const std::string& w) {
                return name.size() >= w.size() && name.compare(name.size() - w.size(), w.size(), w) == 0;
            });
            if (!matched) continue;
        }
        // The search matches the relative path without its extension ("models/a.obj" does not contain "b" through ".obj").
        std::string stem = *rel;
        const size_t dot = stem.find_last_of('.');
        if (dot != std::string::npos) stem = stem.substr(0, dot);
        if (!needle.empty() && lower(stem).find(needle) == std::string::npos) continue;
        out.push_back(*rel);
    }
    std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) { return lower(a) < lower(b); });
    if (out.size() > limit) out.resize(limit);
    return out;
}

} // namespace native::tools
