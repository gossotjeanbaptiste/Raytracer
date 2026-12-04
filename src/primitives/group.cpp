#include "primitives/group.hpp"
#include "gpu/gpuscene.hpp"
#include <algorithm>
#include <numeric>

using namespace RayTracer;

static double axisValue(const Math::Point3D &p, int axis)
{
    return axis == 0 ? p.x : (axis == 1 ? p.y : p.z);
}

Group::Group(std::vector<std::shared_ptr<IPrimitive>> children, bool bvh)
    : useBVH(bvh)
{
    for (auto &child : children) {
        AABB box;
        if (child->boundingBox(box)) {
            // Small padding: flat boxes (disks, triangles) must not be missed by rounding errors.
            const double pad = 1e-6;
            box.expand(Math::Point3D(box.min.x - pad, box.min.y - pad, box.min.z - pad));
            box.expand(Math::Point3D(box.max.x + pad, box.max.y + pad, box.max.z + pad));
            bounded.push_back(child);
            boxes.push_back(box);
        } else {
            unbounded.push_back(child);
        }
    }
    if (!useBVH) {
        // Plain list: everything is tested linearly (kept to measure the BVH speed-up).
        unbounded.insert(unbounded.end(), bounded.begin(), bounded.end());
        bounded.clear();
        boxes.clear();
        return;
    }
    if (!bounded.empty()) {
        nodes.reserve(bounded.size() * 2);
        buildNode(0, static_cast<int>(bounded.size()));
    }
}

int Group::buildNode(int start, int end)
{
    int index = static_cast<int>(nodes.size());
    nodes.push_back(Node());
    AABB box;
    AABB centroids;
    for (int i = start; i < end; ++i) {
        box.expand(boxes[i]);
        centroids.expand(boxes[i].center());
    }
    nodes[index].box = box;

    int count = end - start;
    if (count <= LEAF_SIZE) {
        nodes[index].start = start;
        nodes[index].count = count;
        return index;
    }

    // Split on the longest axis of the centroids, at the median.
    Math::Vector3D extent = centroids.max - centroids.min;
    int axis = (extent.x >= extent.y && extent.x >= extent.z) ? 0 : (extent.y >= extent.z ? 1 : 2);
    int mid = start + count / 2;

    std::vector<int> order(count);
    std::iota(order.begin(), order.end(), start);
    std::nth_element(order.begin(), order.begin() + (mid - start), order.end(), [&](int a, int b) {
        return axisValue(boxes[a].center(), axis) < axisValue(boxes[b].center(), axis);
    });
    std::vector<std::shared_ptr<IPrimitive>> prims(count);
    std::vector<AABB> bxs(count);
    for (int i = 0; i < count; ++i) {
        prims[i] = bounded[order[i]];
        bxs[i] = boxes[order[i]];
    }
    std::copy(prims.begin(), prims.end(), bounded.begin() + start);
    std::copy(bxs.begin(), bxs.end(), boxes.begin() + start);

    int left = buildNode(start, mid);
    int right = buildNode(mid, end);
    nodes[index].left = left;
    nodes[index].right = right;
    return index;
}

HitRecord Group::hit(const Ray &ray) const
{
    HitRecord closest;
    closest.hit = false;
    closest.t = 1e30;

    for (const auto &prim : unbounded) {
        HitRecord record = prim->hit(ray);
        if (record.hit && record.t < closest.t)
            closest = record;
    }
    if (nodes.empty())
        return closest;

    int stack[64];
    int top = 0;
    stack[top++] = 0;
    while (top > 0) {
        const Node &node = nodes[stack[--top]];
        if (node.box.intersect(ray, closest.t) < 0.0)
            continue;
        if (node.left < 0) {
            for (int i = node.start; i < node.start + node.count; ++i) {
                HitRecord record = bounded[i]->hit(ray);
                if (record.hit && record.t < closest.t)
                    closest = record;
            }
        } else if (top + 2 <= 64) {
            stack[top++] = node.right;
            stack[top++] = node.left;
        }
    }
    return closest;
}

bool Group::boundingBox(AABB &box) const
{
    if (!unbounded.empty() || bounded.empty())
        return false;
    box = nodes.empty() ? AABB() : nodes[0].box;
    return true;
}

bool Group::encodeGpu(Gpu::Encoder &encoder) const
{
    for (const auto &prim : unbounded)
        if (!prim->encodeGpu(encoder))
            return false;
    for (const auto &prim : bounded)
        if (!prim->encodeGpu(encoder))
            return false;
    return true;
}
