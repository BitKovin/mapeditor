// The shipped entities.ent (core/assets): func_door carries the DX.16 offset keys, typed so the editor shows them as offsets.
#include <doctest.h>

#include <filesystem>

#include "core/entdef.h"
#include "tools/offsets.h"

using namespace native;

TEST_CASE("func_door: the shipped entities.ent gives func_door a positionOffset targetLocation and a rotationOffset key") {
    const core::EntityDefinitions defs = core::loadEntityDefinitions(std::filesystem::path(NATIVE_CORE_ASSETS_DIR) / "entities.ent");
    const core::EntClass* door = defs.find("func_door");
    REQUIRE(door);
    bool position = false, rotation = false, oldPivot = false;
    for (const core::EntKey& k : door->keys) {
        if (k.key == "targetLocation") position = tools::offsetKind(k.type) == tools::OffsetKind::Position;
        if (k.key == "rotationOffset") rotation = tools::offsetKind(k.type) == tools::OffsetKind::Rotation;
        if (k.key == "rotationPointName") oldPivot = true;
    }
    CHECK(position);
    CHECK(rotation);
    CHECK_FALSE(oldPivot);
}
