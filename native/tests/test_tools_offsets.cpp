// DX.16a: the engine's door formula as pure functions (tools/offsets), the positionOffset / rotationOffset keys as typed rows, and the offsets that follow the
// editor transforms (transformSelections with the entity definitions). Headless.
#include <doctest.h>

#include <cmath>
#include <string>
#include <vector>

#include "core/entdef.h"
#include "doc/edit.h"
#include "doc/io.h"
#include "doc/selection.h"
#include "tools/details.h"
#include "tools/offsets.h"
#include "tools/properties.h"
#include "tools/transform.h"

using namespace native;
using namespace native::tools;
using Sel = doc::SelRef;

namespace {

constexpr double kPi = 3.14159265358979323846;

void near(const V3& a, const V3& b, double eps = 1e-6) {
    for (int i = 0; i < 3; ++i) CHECK(std::fabs(a[static_cast<size_t>(i)] - b[static_cast<size_t>(i)]) < eps);
}
void nearM(const Mat3& a, const Mat3& b, double eps = 1e-6) {
    for (int i = 0; i < 9; ++i) CHECK(std::fabs(a[static_cast<size_t>(i)] - b[static_cast<size_t>(i)]) < eps);
}
V3 v3(const core::Vec3& v) { return {v.x, v.y, v.z}; }
std::string text(const V3& v) { return formatNumber(v[0]) + " " + formatNumber(v[1]) + " " + formatNumber(v[2]); }

// A door class with the two offset keys, as the .ent file writes them.
const core::EntityDefinitions& doorDefs() {
    static const core::EntityDefinitions d = core::parseEntityDefinitions(R"(
<group name="func_door" color="0.8 0.4 0.1">
<positionOffset key="targetLocation" name="Move by">m</positionOffset>
<rotationOffset key="rotationOffset" name="Turn by">t</rotationOffset>
</group>)");
    return d;
}

core::Entity door(const std::string& id, const std::string& targetLocation, const std::string& rotationOffset) {
    core::Entity e;
    e.id = id;
    e.classname = "func_door";
    e.origin = {1, 0, 0};
    e.keyvalues["targetLocation"] = targetLocation;
    e.keyvalues["rotationOffset"] = rotationOffset;
    return e;
}

std::shared_ptr<const doc::DocumentVersion> docWith(const std::vector<core::Entity>& entities) {
    const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
    REQUIRE(r.version);
    doc::VersionEditor ed(r.version);
    for (const core::Entity& e : entities) REQUIRE(ed.addEntity(e));
    const auto v = ed.finish();
    REQUIRE(v);
    return v;
}

const core::Entity& entityOf(const std::shared_ptr<const doc::DocumentVersion>& d, const std::string& id) {
    const int i = d->findEntity(id);
    REQUIRE(i >= 0);
    return d->entities[static_cast<size_t>(i)]->typed;
}

} // namespace

TEST_CASE("offsets: offsetKind knows the four spellings") {
    CHECK(offsetKind("positionOffset") == OffsetKind::Position);
    CHECK(offsetKind("positionoffset") == OffsetKind::Position);
    CHECK(offsetKind("rotationOffset") == OffsetKind::Rotation);
    CHECK(offsetKind("rotationoffset") == OffsetKind::Rotation);
    CHECK(offsetKind("real3") == OffsetKind::None);
}

TEST_CASE("offsets: axisAngleOf and rotationOf round trip") {
    const double s = 1 / std::sqrt(3.0);
    const std::vector<AxisAngle> cases = {
        {{1, 0, 0}, 0.7},
        {{0, 1, 0}, 1.3},
        {{0, 0, 1}, 2.5},
        {{s, s, s}, 2.0},
        {{s, s, s}, 0.05},
    };
    for (const AxisAngle& aa : cases) {
        const AxisAngle back = axisAngleOf(rotationOf(aa));
        near(back.axis, aa.axis, 1e-9);
        CHECK(std::fabs(back.angle - aa.angle) < 1e-9);
    }
    const AxisAngle id = axisAngleOf(Mat3{1, 0, 0, 0, 1, 0, 0, 0, 1});
    CHECK(id.angle == 0);
}

TEST_CASE("offsets: posePoint follows the engine formula") {
    const V3 pivot{1, 0, 0}, v{2, 0, 0};
    // t = 0: nothing has happened yet
    near(posePoint(v, pivot, {0, 0, 0}, {0, 90, 0}, 0), v);
    // t = 1 with only a turn: the point turns about the pivot
    const Mat3 Q = scene::rotationFromAngles({0, 90, 0});
    const V3 r = scene::apply3(Q, {v[0] - pivot[0], v[1] - pivot[1], v[2] - pivot[2]});
    near(posePoint(v, pivot, {0, 0, 0}, {0, 90, 0}, 1), {pivot[0] + r[0], pivot[1] + r[1], pivot[2] + r[2]});
    // t = 0.5 with only a move: half of T
    near(posePoint(v, pivot, {0, 0, 2}, {0, 0, 0}, 0.5), {v[0], v[1], v[2] + 1});
    // t = 1 with both: pivot + Q (v + T - pivot)
    const V3 T{0.5, 1, -0.25}, Roff{20, 35, -10};
    const V3 w{v[0] + T[0] - pivot[0], v[1] + T[1] - pivot[1], v[2] + T[2] - pivot[2]};
    const V3 q = scene::apply3(scene::rotationFromAngles(Roff), w);
    near(posePoint(v, pivot, T, Roff, 1), {pivot[0] + q[0], pivot[1] + q[1], pivot[2] + q[2]});
    // t = 0.5: the rotation is half the angle
    const AxisAngle aa = axisAngleOf(scene::rotationFromAngles(Roff));
    nearM(poseRotation(Roff, 0.5), rotationOf({aa.axis, aa.angle / 2}));
    // 270 degrees is the shortest rotation: 90 about -y
    const AxisAngle a270 = axisAngleOf(scene::rotationFromAngles({0, 270, 0}));
    CHECK(std::fabs(a270.angle - kPi / 2) < 1e-9);
    near(a270.axis, {0, -1, 0}, 1e-9);
}

TEST_CASE("offsets: the end pose turns with the entity (covariance)") {
    const V3 v{2.5, -1, 0.75}, pivot{1, 0, -2}, T{0, 2, 0}, Roff{15, 40, -5};
    const std::vector<Affine> maps = {
        rotateAbout(pivot, {0, 1, 0}, kPi / 2),   // yaw 90 about the entity origin
        rotateAbout({0, 0, 0}, {1, 2, 3}, 1.1),   // an arbitrary axis
        scaleAbout({0, 0, 0}, {-1, 1, 1}),        // a mirror
        scaleAbout({0, 0, 0}, {2, 2, 2}),         // a uniform scale
    };
    for (const Affine& M : maps) {
        const V3 T2 = mapPositionOffset(T, M.m);
        const V3 Roff2 = mapRotationOffset(Roff, M.m);
        for (double t : {0.5, 1.0}) {
            const V3 got = posePoint(M(v), M(pivot), T2, Roff2, t);
            const V3 want = M(posePoint(v, pivot, T, Roff, t));
            near(got, want);
        }
    }
}

TEST_CASE("offsets: a non-uniform scale transforms the axis, keeps the angle") {
    const Mat3 m{2, 0, 0, 0, 1, 0, 0, 0, 1};
    near(mapPositionOffset({1, 2, 3}, m), {2, 2, 3});
    const V3 Roff{20, 35, 0};
    const AxisAngle aa = axisAngleOf(scene::rotationFromAngles(Roff));
    V3 a = scene::apply3(m, aa.axis);
    const double l = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    a = {a[0] / l, a[1] / l, a[2] / l};
    near(mapRotationOffset(Roff, m), anglesFromRotation(rotationOf({a, aa.angle})));
}

TEST_CASE("offsets: transformSelections maps the offset keys with the definitions") {
    const std::shared_ptr<const doc::DocumentVersion> d = docWith({door("door", "0 2 0", "0 90 0"), door("door2", "2 0 0", "0 0 90")});
    const V3 pivot = {1, 0, 0};
    // yaw 90 about the origin: the axis and angle MainWindow::rotateSelected90 uses (axis 1 = y, +90 degrees)
    const Affine rot = rotateAbout(pivot, {0, 1, 0}, kPi / 2);
    const std::vector<Sel> sels = {Sel::entity("door"), Sel::entity("door2")};

    const auto withDefs = transformSelections(d, sels, rot, false, 90, true, &doorDefs());
    REQUIRE(withDefs != d);
    const core::Entity& m1 = entityOf(withDefs, "door");
    const core::Entity& m2 = entityOf(withDefs, "door2");
    CHECK(m1.keyvalues.at("targetLocation") == text(mapPositionOffset({0, 2, 0}, rot.m)));
    CHECK(m1.keyvalues.at("rotationOffset") == text(mapRotationOffset({0, 90, 0}, rot.m)));
    CHECK(m2.keyvalues.at("targetLocation") == text(mapPositionOffset({2, 0, 0}, rot.m)));
    CHECK(m2.keyvalues.at("rotationOffset") == text(mapRotationOffset({0, 0, 90}, rot.m)));
    // the concrete values: Ry(90) keeps (0 2 0), turns (2 0 0) into (0 0 -2); the 90 degree yaw stays, the roll about z becomes a pitch
    CHECK(m1.keyvalues.at("targetLocation") == "0 2 0");
    CHECK(m1.keyvalues.at("rotationOffset") == "0 90 0");
    CHECK(m2.keyvalues.at("targetLocation") == "0 0 -2");
    CHECK(m2.keyvalues.at("rotationOffset") == "90 0 0");

    // without the definitions both keys are left as they are
    const auto withoutDefs = transformSelections(d, sels, rot, false, 90, true);
    REQUIRE(withoutDefs != d);
    CHECK(entityOf(withoutDefs, "door").keyvalues.at("targetLocation") == "0 2 0");
    CHECK(entityOf(withoutDefs, "door").keyvalues.at("rotationOffset") == "0 90 0");
    CHECK(entityOf(withoutDefs, "door2").keyvalues.at("targetLocation") == "2 0 0");
    CHECK(entityOf(withoutDefs, "door2").keyvalues.at("rotationOffset") == "0 0 90");

    // a translation leaves both unchanged (the offsets are in world axes, the move carries the object)
    const auto moved = transformSelections(d, sels, translateBy({5, 0, 0}), false, 0, true, &doorDefs());
    REQUIRE(moved != d);
    CHECK(entityOf(moved, "door").keyvalues.at("targetLocation") == "0 2 0");
    CHECK(entityOf(moved, "door").keyvalues.at("rotationOffset") == "0 90 0");
    CHECK(entityOf(moved, "door2").keyvalues.at("targetLocation") == "2 0 0");
    CHECK(entityOf(moved, "door2").keyvalues.at("rotationOffset") == "0 0 90");
}

TEST_CASE("offsets: Details shows the offset keys as Vec3 rows with the tip") {
    const std::shared_ptr<const doc::DocumentVersion> d = docWith({door("door", "0 2 0", "0 90 0")});
    const Sel sel = Sel::entity("door");
    tools::DetailsContext ctx;
    ctx.doc = d;
    ctx.selection = &sel;
    ctx.defs = &doorDefs();
    const tools::DetailsForm f = tools::buildDetails(ctx);
    REQUIRE(f.mode == tools::DetailsForm::Mode::Entity);

    const DetailsRow* pos = nullptr;
    const DetailsRow* rot = nullptr;
    for (const DetailsRow& r : f.rows) {
        if (r.label == "Move by") pos = &r;
        if (r.label == "Turn by") rot = &r;
    }
    REQUIRE(pos);
    CHECK(pos->kind == RowKind::Vec3);
    CHECK(pos->vec[1] == "2");
    CHECK(pos->tip.find("(metres, world axes; where the object moves when open)") != std::string::npos);
    REQUIRE(rot);
    CHECK(rot->kind == RowKind::Vec3);
    CHECK(rot->vec[1] == "90");
    CHECK(rot->tip.find("(pitch yaw roll in degrees, around the entity origin, after the move)") != std::string::npos);
}

TEST_CASE("offsets: a move or a uniform scale keeps the stored turn text (no 270 -> -90 rewrite); a mirror rewrites it") {
    const core::EntityDefinitions defs = core::parseEntityDefinitions(R"(
<point name="mover_text" color="1 1 1" box="-8 -8 -8 8 8 8">
<positionOffset key="targetLocation" name="Move by">m</positionOffset>
<rotationOffset key="rotationOffset" name="Turn by">r</rotationOffset>
</point>)");
    core::Entity e;
    e.id = "m";
    e.classname = "mover_text";
    e.keyvalues["targetLocation"] = "0 2 0";
    e.keyvalues["rotationOffset"] = "0 270 0";
    const tools::Mat3 id{1, 0, 0, 0, 1, 0, 0, 0, 1}, twice{2, 0, 0, 0, 2, 0, 0, 0, 2}, mirror{-1, 0, 0, 0, 1, 0, 0, 0, 1};
    const core::Entity moved = tools::mapEntityOffsets(e, id, &defs);
    CHECK(moved.keyvalues.at("rotationOffset") == "0 270 0");
    CHECK(moved.keyvalues.at("targetLocation") == "0 2 0");
    const core::Entity scaled = tools::mapEntityOffsets(e, twice, &defs);
    CHECK(scaled.keyvalues.at("rotationOffset") == "0 270 0");
    CHECK(scaled.keyvalues.at("targetLocation") == "0 4 0");
    const core::Entity mirrored = tools::mapEntityOffsets(e, mirror, &defs);
    CHECK(mirrored.keyvalues.at("rotationOffset") != "0 270 0");
}
