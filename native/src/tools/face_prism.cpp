// tools/face_prism -- see face_prism.h.
#include "tools/face_prism.h"

#include <algorithm>
#include <cmath>

#include "tools/mesh/ops.h"
#include "tools/texturing/surface.h"

namespace native::tools {

namespace {
constexpr double kFlat = 1e-4;
double tidy(double v) {
    const double r = std::round(v * 1e6) / 1e6;
    return r == 0 ? 0 : r;
}
} // namespace

FacePrism facePrism(const core::Brush& source, uint32_t faceId, double height, const std::string& newId, const std::string& capTexture,
                    const core::texplan::InfoFn& info) {
    const core::BrushFace* face = nullptr;
    for (const core::BrushFace& f : source.faces)
        if (f.id == faceId) face = &f;
    if (!face || face->loop.size() < 3) return {std::nullopt, "That face is gone"};
    if (!(std::fabs(height) >= kFlat)) return {std::nullopt, "Give the new brush a height"};
    const core::Vec3 n = source.faceNormal(*face);
    const size_t k = face->loop.size();

    core::Brush out;
    out.id = newId;
    for (uint32_t i : face->loop) {
        if (i >= source.vertices.size()) return {std::nullopt, "That face is broken"};
        out.vertices.push_back(source.vertices[i]);
    }
    for (size_t i = 0; i < k; ++i) {
        const core::Vec3 p = out.vertices[i] + n * height;
        out.vertices.push_back({tidy(p.x), tidy(p.y), tidy(p.z)});
    }
    const auto make = [&](uint32_t id, std::vector<uint32_t> loop, const std::string& texture) {
        core::BrushFace f;
        f.id = id;
        f.loop = std::move(loop);
        f.texture = texture;
        f.lightmapScale = face->lightmapScale;
        return f;
    };
    std::vector<uint32_t> cap, base;
    for (size_t i = 0; i < k; ++i) {
        cap.push_back(static_cast<uint32_t>(k + i));
        base.push_back(static_cast<uint32_t>(k - 1 - i));
    }
    out.faces.push_back(make(0, std::move(cap), capTexture.empty() ? face->texture : capTexture));
    out.faces.push_back(make(1, std::move(base), face->texture));
    for (size_t i = 0; i < k; ++i) {
        const size_t j = (i + 1) % k;
        out.faces.push_back(make(static_cast<uint32_t>(2 + i), {static_cast<uint32_t>(i), static_cast<uint32_t>(j), static_cast<uint32_t>(k + j), static_cast<uint32_t>(k + i)}, face->texture));
    }
    if (height < 0)   // built inside out
        for (core::BrushFace& f : out.faces) std::reverse(f.loop.begin(), f.loop.end());
    if (!mesh::isProperSolid(out)) return {std::nullopt, "This face cannot be extruded (the result would not be a valid solid)"};

    if (tex::hasProjection(*face)) {   // the sides and the base continue the face's texture; the cap keeps the plain new one
        core::texplan::Projection p = tex::projectionOfFace(*face, info);
        p.kind = core::texplan::ProjKind::Axial;
        p.basis.reset();
        for (size_t i = 1; i < out.faces.size(); ++i) out.faces[i] = tex::withProjection(out, out.faces[i], p);
    }
    return {std::move(out), {}};
}

std::vector<float> prismLines(const std::vector<core::Vec3>& outline, const core::Vec3& normal, double height) {
    std::vector<float> out;
    const auto line = [&](const core::Vec3& a, const core::Vec3& b) {
        for (const core::Vec3* p : {&a, &b}) {
            out.push_back(static_cast<float>(p->x));
            out.push_back(static_cast<float>(p->y));
            out.push_back(static_cast<float>(p->z));
        }
    };
    const size_t k = outline.size();
    const bool raised = std::fabs(height) >= kFlat;
    for (size_t i = 0; i < k; ++i) {
        const core::Vec3 &a = outline[i], &b = outline[(i + 1) % k];
        line(a, b);
        if (!raised) continue;
        const core::Vec3 up = normal * height;
        line(a + up, b + up);
        line(a, a + up);
    }
    return out;
}

} // namespace native::tools
