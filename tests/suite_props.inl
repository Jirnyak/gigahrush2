// suite_props.inl — Unit tests for Procedural Prop Placement System & GPU Instancing.

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "world/macro_grid.h"
#include "world/materials.h"
#include "render/prop_pass.h"


using namespace giga;
using namespace giga::gpu;

namespace {

// Layout-compatible inspector to access private PropPass data for assertions.
// Mirrors the member PREFIX of PropPass ([prop_pass.h] keeps the order).
struct PropPassInspector {
    VulkanDevice* dev_;
    VkPipelineLayout layout_;
    VkPipeline pipeline_;
    std::array<PropMesh, kPropShapeCount> meshes_;
    std::array<std::vector<PropInstance>, kPropShapeCount> cpuInst_;
    uint32_t totalInst_;
    uint32_t overflowDropped_;
};

inline const PropPassInspector& inspect(const PropPass& pass) {
    return reinterpret_cast<const PropPassInspector&>(pass);
}

} // namespace

// 1. Explicit coverage for all 5 PropShape enum values
static void test_prop_shape_enum_coverage() {
    static_assert(kPropShapeCount == 5,
                  "the rebuilt catalog: Box + 3 axis cylinders + Sphere (bodies)");
    static_assert(static_cast<uint8_t>(PropShape::kCount) == 5, "PropShape::kCount must be 5");

    // Runtime loop check using non-constant local variables
    for (int s = 0; s < kPropShapeCount; ++s) {
        PropShape shape = static_cast<PropShape>(s);
        CHECK(static_cast<int>(shape) == s);
    }

    // Verify all 5 shapes can be stored and cleared in PropPass
    PropPass pass;
    pass.clear_instances();
    const auto& insp = inspect(pass);

    for (int s = 0; s < kPropShapeCount; ++s) {
        PropShape shape = static_cast<PropShape>(s);
        PropInstance dummy{};
        dummy.origin = {1.0f * static_cast<float>(s), 2.0f, 3.0f};
        dummy.rot = quat_about_z(0.5f);
        dummy.color = {0.5f, 0.5f, 0.5f};
        dummy.matId = static_cast<uint8_t>(s % 16);
        dummy.emissive = static_cast<uint8_t>(s * 10);
        dummy.flags = 0x01;
        dummy.animPhase = static_cast<uint8_t>(s * 5);

        pass.add_instance(shape, dummy);
        CHECK(insp.cpuInst_[s].size() == 1);
        CHECK(insp.cpuInst_[s][0].matId == static_cast<uint8_t>(s % 16));
        CHECK(insp.cpuInst_[s][0].emissive == static_cast<uint8_t>(s * 10));
    }

    pass.clear_instances();
    for (int s = 0; s < kPropShapeCount; ++s) {
        CHECK(insp.cpuInst_[s].empty());
    }
}

// 2. Struct layout and size assertions
static void test_prop_instance_layout() {
    // Four std430 vec4s, mirrored member for member by cull.comp.
    static_assert(sizeof(PropInstance) == 64, "PropInstance size mismatch");
    static_assert(sizeof(PropVertex) == 24, "PropVertex size mismatch");

    static_assert(offsetof(PropInstance, origin) == 0, "origin offset error");
    static_assert(offsetof(PropInstance, rot) == 16, "rot offset error");
    static_assert(offsetof(PropInstance, color) == 32, "color offset error");
    static_assert(offsetof(PropInstance, matId) == 44, "matId offset error");
    static_assert(offsetof(PropInstance, emissive) == 45, "emissive offset error");
    static_assert(offsetof(PropInstance, flags) == 46, "flags offset error");
    static_assert(offsetof(PropInstance, animPhase) == 47, "animPhase offset error");
    static_assert(offsetof(PropInstance, scale) == 48, "scale offset error");

    // Runtime checks with non-constant local variables to avoid MSVC C4127 warnings
    size_t szInst = sizeof(PropInstance);
    size_t szVert = sizeof(PropVertex);
    CHECK(szInst == 64);
    CHECK(szVert == 24);

    size_t offOrigin = offsetof(PropInstance, origin);
    size_t offRot = offsetof(PropInstance, rot);
    size_t offColor = offsetof(PropInstance, color);
    size_t offMatId = offsetof(PropInstance, matId);
    size_t offEmissive = offsetof(PropInstance, emissive);
    size_t offFlags = offsetof(PropInstance, flags);
    size_t offAnimPhase = offsetof(PropInstance, animPhase);

    CHECK(offOrigin == 0);
    CHECK(offRot == 16);
    CHECK(offColor == 32);
    CHECK(offMatId == 44);
    CHECK(offEmissive == 45);
    CHECK(offFlags == 46);
    CHECK(offAnimPhase == 47);

    // quat_about_z is the old Z-yaw matrix: (1,0,0) turns to (cos, sin, 0).
    const float a = 0.5f;
    const vec3 r = quat_rotate(quat_about_z(a), vec3{1.0f, 0.0f, 0.0f});
    CHECK(std::fabs(r.x - std::cos(a)) < 1e-6f);
    CHECK(std::fabs(r.y - std::sin(a)) < 1e-6f);
    CHECK(std::fabs(r.z) < 1e-6f);
}

// 3. The cap is the ROOT cap — TOTAL across shapes, not per shape, and the
// overflow is counted (printed at clear_instances, [light-perf.md] owner
// decision: PropPass stores everything, GpuCullPass decides visibility).
static void test_prop_root_cap_total_not_per_shape() {
    static_assert(kRootPropInstances == (1u << 17),
                  "root cap is the owner's 2^17 ([light-perf.md])");

    PropPass pass;
    const auto& insp = inspect(pass);
    PropInstance dummy{};

    // Fill shape 0 to two short of the ROOT cap, then push 5 into shape 1:
    // the old per-shape 4096 would have taken all 5; the root cap takes 2.
    for (uint32_t i = 0; i < kRootPropInstances - 2u; ++i)
        pass.add_instance(static_cast<PropShape>(0), dummy);
    CHECK(pass.total_instance_count() == kRootPropInstances - 2u);

    for (int i = 0; i < 5; ++i)
        pass.add_instance(static_cast<PropShape>(1), dummy);
    CHECK(insp.cpuInst_[0].size() == kRootPropInstances - 2u);
    CHECK(insp.cpuInst_[1].size() == 2u);
    CHECK(pass.total_instance_count() == kRootPropInstances);
    CHECK(insp.overflowDropped_ == 3u);

    pass.clear_instances(); // prints the dropped total out loud
    CHECK(pass.total_instance_count() == 0u);
    CHECK(insp.cpuInst_[0].empty());
    CHECK(insp.cpuInst_[1].empty());
}

// 4. Two NAMED articles of one buffer, not one merged cap ([prop_pass.h]
// MeshSet, «Одна система мешей» step 2): the dynamic set (bodies) carries its
// own kMaxBodies and its own refusal, and a full static set cannot starve it.
static void test_prop_two_articles_not_merged() {
    static_assert(mesh_set_cap(MeshSet::Static) == kRootPropInstances &&
                      mesh_set_cap(MeshSet::Dynamic) == kMaxBodies,
                  "each set is its own named article");
    static_assert(kMeshRangeCount == 2 * kPropShapeCount &&
                      mesh_range(MeshSet::Dynamic, 0) == kPropShapeCount &&
                      range_shape(mesh_range(MeshSet::Dynamic, 4)) == 4,
                  "range = set * kPropShapeCount + shape");

    PropPass pass;
    PropInstance dummy{};
    for (uint32_t i = 0; i < kRootPropInstances; ++i)
        pass.add_instance(PropShape::Box, dummy);
    CHECK(pass.total_instance_count() == kRootPropInstances);

    bool allTaken = true;
    for (uint32_t i = 0; i < kMaxBodies; ++i)
        allTaken = pass.add_dynamic((i & 1u) != 0u ? PropShape::Sphere
                                                   : PropShape::Box,
                                    dummy) && allTaken;
    CHECK(allTaken);
    CHECK(pass.dynamic_count() == kMaxBodies);
    CHECK(!pass.add_dynamic(PropShape::Box, dummy)); // refused, shouts once
    CHECK(pass.dynamic_count() == kMaxBodies);
    CHECK(pass.total_instance_count() == kRootPropInstances); // statics untouched

    pass.clear_dynamic();
    CHECK(pass.dynamic_count() == 0u);
    CHECK(pass.total_instance_count() == kRootPropInstances);
    pass.clear_instances();
}

void test_props_all() {
    test_prop_shape_enum_coverage();
    test_prop_instance_layout();
    test_prop_root_cap_total_not_per_shape();
    test_prop_two_articles_not_merged();
}
