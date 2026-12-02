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

static void test_prop_root_cap_total_not_per_shape() {
    static_assert(kRootPropInstances == (1u << 17),
                  "root cap is the owner's 2^17 ([light-perf.md])");

    PropPass pass;
    PropInstance dummy{};

    // Fill shape 0 to two short of the ROOT cap, then push 5 into shape 1:
    // the old per-shape 4096 would have taken all 5; the root cap takes 2.
    for (uint32_t i = 0; i < kRootPropInstances - 2u; ++i)
        pass.add_instance(static_cast<PropShape>(0), dummy);
    CHECK(pass.total_instance_count() == kRootPropInstances - 2u);

    for (int i = 0; i < 5; ++i)
        pass.add_instance(static_cast<PropShape>(1), dummy);
    CHECK(pass.instance_count(0) == kRootPropInstances - 2u);
    CHECK(pass.instance_count(1) == 2u);
    CHECK(pass.total_instance_count() == kRootPropInstances);

    pass.clear_instances(); // prints the dropped total out loud
    CHECK(pass.total_instance_count() == 0u);
    CHECK(pass.instance_count(0) == 0u);
    CHECK(pass.instance_count(1) == 0u);
}

static void test_prop_two_articles_not_merged() {
    static_assert(mesh_set_cap(MeshSet::Static) == kRootPropInstances &&
                      mesh_set_cap(MeshSet::Dynamic) == kMaxBodies,
                  "each set is its own named article");
    static_assert(kMeshRangeCount == 2 * kMeshCount &&
                      mesh_range(MeshSet::Dynamic, 0) == kMeshCount &&
                      range_mesh(mesh_range(MeshSet::Dynamic, 4)) == 4 &&
                      range_set(mesh_range(MeshSet::Dynamic, 4)) == 1,
                  "range = set * kMeshCount + mesh");

    PropPass pass;
    PropInstance dummy{};
    for (uint32_t i = 0; i < kRootPropInstances; ++i)
        pass.add_instance(PropShape::Box, dummy);
    CHECK(pass.total_instance_count() == kRootPropInstances);

    bool allTaken = true;
    for (uint32_t i = 0; i < kMaxBodies; ++i)
        allTaken = pass.add_dynamic((i & 1u) != 0u ? kMeshSphere : kMeshBox,
                                    dummy) && allTaken;
    CHECK(allTaken);
    CHECK(pass.dynamic_count() == kMaxBodies);
    CHECK(!pass.add_dynamic(kMeshBox, dummy)); // refused, shouts once
    CHECK(pass.dynamic_count() == kMaxBodies);
    CHECK(pass.total_instance_count() == kRootPropInstances); // statics untouched

    pass.clear_dynamic();
    CHECK(pass.dynamic_count() == 0u);
    CHECK(pass.total_instance_count() == kRootPropInstances);
    pass.clear_instances();
}

void test_props_all() {
    test_prop_root_cap_total_not_per_shape();
    test_prop_two_articles_not_merged();
}
