#pragma once

#include "iprimitive.hpp"
#include <memory>
#include <vector>

namespace RayTracer {
    // Composite pattern: a group of primitives is itself a primitive.
    // Used for the scene graph ("group:" ... "end:"), for .obj meshes and as the root of the scene.
    //
    // Space partitioning: bounded children are stored in a BVH (bounding volume hierarchy),
    // so a ray only tests the objects whose boxes it crosses. Unbounded children
    // (planes, infinite cylinders / cones) are tested one by one.
    class Group : public IPrimitive {
        private:
            struct Node {
                AABB box;
                int left = -1;   // child node indices (-1 for a leaf)
                int right = -1;
                int start = 0;   // leaf: range in `bounded`
                int count = 0;
            };

            std::vector<std::shared_ptr<IPrimitive>> unbounded;
            std::vector<std::shared_ptr<IPrimitive>> bounded;
            std::vector<AABB> boxes;
            std::vector<Node> nodes;
            bool useBVH;

            int buildNode(int start, int end);

        public:
            static constexpr int LEAF_SIZE = 4;

            explicit Group(std::vector<std::shared_ptr<IPrimitive>> children, bool bvh = true);

            HitRecord hit(const Ray &ray) const override;
            bool encodeGpu(Gpu::Encoder &encoder) const override;
            bool boundingBox(AABB &box) const override;
            std::size_t size() const { return unbounded.size() + bounded.size(); }
    };
}
