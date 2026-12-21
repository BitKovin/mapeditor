// tools/texture_usage -- which textures the map uses, how often, and replacing one by another across the map or in the selection.
// Faces of brushes and the "texture" key of decals count; what prefab instances bring is in their own files and is not listed.
// Pure. Thread: any.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "doc/document.h"
#include "doc/selection.h"
#include "tools/edit_ops.h"

namespace native::tools {

struct TextureUse {
    std::string texture;
    size_t faces = 0;    // brush faces
    size_t decals = 0;
};
std::vector<TextureUse> textureUsage(const doc::DocumentVersion& doc);   // sorted by name
// Of `all` (the game's textures): the ones the map does not use, in their order.
std::vector<std::string> unusedTextures(const std::vector<TextureUse>& used, const std::vector<std::string>& all);
// Every face (and decal) with `texture`, as a selection: face refs, decals as entities.
std::vector<doc::SelRef> textureUsers(const doc::DocumentVersion& doc, const std::string& texture);
// `from` becomes `to`. `only` null = the whole map; else the selected faces, all faces of selected brushes and entities, and selected decals.
// Refused when nothing has `from` there. The texture coordinates stay.
EditResult replaceTexture(const std::shared_ptr<const doc::DocumentVersion>& base, const std::string& from, const std::string& to,
                          const std::vector<doc::SelRef>* only);

} // namespace native::tools
