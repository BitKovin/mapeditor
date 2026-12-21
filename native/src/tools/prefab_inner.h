// tools/prefab_inner -- one entity inside a prefab instance (DX.18b): which file entity a selection names, what it looks like with the
// overrides, where it stands, and how moving or turning it becomes an override of the instance. Pure.
// Spec: 15_DEVELOPER_EXPERIENCE.md §5.3.
#pragma once

#include <memory>
#include <optional>
#include <string>

#include "core/document.h"
#include "doc/document.h"
#include "doc/prefabs.h"
#include "doc/selection.h"
#include "tools/edit_ops.h"
#include "tools/transform.h"

namespace native::tools {

// Is the reference an entity inside an instance (not the instance itself, not a face or brush of it)?
bool isInner(const doc::SelRef& sel);
// The override key of that entity, relative to the top instance: "childInstanceId/entityId" or "entityId". Empty when it is not inner.
std::string innerPath(const doc::SelRef& sel);
// The reference of the entity `path` (an override key) inside the instance `instanceId`.
doc::SelRef innerRef(const std::string& instanceId, const std::string& path);

struct InnerEntity {
    std::string instanceId, path;
    core::Entity file;            // as the prefab has it (nested instances' overrides applied), without this instance's override
    core::Entity local;           // with this instance's override: what the editor shows, in the space of its own prefab
    core::EntityOverride own;     // this instance's override of it (empty when there is none)
    scene::Mat3 lin{1, 0, 0, 0, 1, 0, 0, 0, 1}, rot{1, 0, 0, 0, 1, 0, 0, 0, 1};   // world = lin * local + t
    scene::V3 t{0, 0, 0};

    scene::V3 worldOrigin() const;
    scene::Mat3 worldRotation() const;
};

std::optional<InnerEntity> innerEntity(const doc::DocumentVersion& doc, doc::PrefabLibrary& library, const doc::SelRef& sel);

// Writes an origin override that puts the entity at `world`; one equal to the prefab's value is removed instead.
EditResult moveInner(const std::shared_ptr<const doc::DocumentVersion>& base, const InnerEntity& inner, const scene::V3& world);
// Writes an angles override: the world rotation becomes `turn` * the current one.
EditResult rotateInner(const std::shared_ptr<const doc::DocumentVersion>& base, const InnerEntity& inner, const scene::Mat3& turn);
// Removes the entity from this instance only (a delete override).
EditResult deleteInner(const std::shared_ptr<const doc::DocumentVersion>& base, const std::string& instanceId, const std::string& path);

} // namespace native::tools
