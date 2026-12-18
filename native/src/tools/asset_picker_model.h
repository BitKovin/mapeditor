// tools/asset_picker_model -- the game folder's asset files as data, Qt-free: which extensions an asset key accepts, whether a path is
// inside the game folder, whether an asset value names an existing file, and the list of files the picker shows.
// Thread: any (pure).
// Spec: 15_DEVELOPER_EXPERIENCE.md §4.1 (DX.6).
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace native::tools {

// The file extensions an asset key accepts (lower case, with the dot); empty = every file. Model keys (type "model", or the key
// "model", or a key ending in "model_path") -> {".obj", ".gltf", ".glb"}.
std::vector<std::string> assetExtensions(const std::string& type, const std::string& key);

// `file` relative to `root` with '/' separators ("models/props/crate.obj"); nullopt when it is not inside root (compare
// weakly_canonical paths; case-insensitive on Windows is not needed).
std::optional<std::string> gameRelative(const std::filesystem::path& root, const std::filesystem::path& file);

// True when `value` is empty or names a regular file under root (root / value). False when root is empty and value is not.
bool assetExists(const std::filesystem::path& root, const std::string& value);

// Every file under root (recursive, folders whose name starts with '.' skipped) whose file name ends with one of `exts` (case-insensitive suffix, so
// ".rgraph.json" works;
// empty = all) and whose relative path contains `search` (case-insensitive, the extension not part of the match; empty = all);
// relative '/' paths sorted case-insensitively; at most `limit` entries.
std::vector<std::string> listAssets(const std::filesystem::path& root, const std::vector<std::string>& exts,
                                    const std::string& search, size_t limit = 5000);

} // namespace native::tools
