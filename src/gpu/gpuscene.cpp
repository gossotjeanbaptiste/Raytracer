#include "gpu/gpuscene.hpp"
#include "materials/material.hpp"
#include "utility/scene.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <numeric>

using namespace RayTracer;
using namespace RayTracer::Gpu;

namespace {
    float intBits(int value)
    {
        float f;
        std::memcpy(&f, &value, sizeof f);
        return f;
    }

    void pushVec4(std::vector<float> &v, double a, double b, double c, double d)
    {
        v.push_back(static_cast<float>(a));
        v.push_back(static_cast<float>(b));
        v.push_back(static_cast<float>(c));
        v.push_back(static_cast<float>(d));
    }

    // The three rows of an affine matrix
    void pushRows(std::vector<float> &v, const Math::Matrix4 &m)
    {
        for (int r = 0; r < 3; ++r)
            pushVec4(v, m.m[r][0], m.m[r][1], m.m[r][2], m.m[r][3]);
    }

    // Normal matrix (inverse-transpose of the linear part) from the inverse: its rows are the columns
    void pushNormalRows(std::vector<float> &v, const Math::Matrix4 &inverse)
    {
        for (int r = 0; r < 3; ++r)
            pushVec4(v, inverse.m[0][r], inverse.m[1][r], inverse.m[2][r], 0.0);
    }

    Math::Vector3D normalTransform(const Math::Matrix4 &inverse, const Math::Vector3D &n)
    {
        return Math::Vector3D(inverse.m[0][0] * n.x + inverse.m[1][0] * n.y + inverse.m[2][0] * n.z,
            inverse.m[0][1] * n.x + inverse.m[1][1] * n.y + inverse.m[2][1] * n.z,
            inverse.m[0][2] * n.x + inverse.m[1][2] * n.y + inverse.m[2][2] * n.z);
    }

    bool isIdentity(const Math::Matrix4 &m)
    {
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c)
                if (std::abs(m.m[r][c] - (r == c ? 1.0 : 0.0)) > 1e-12)
                    return false;
        return true;
    }

    AABB transformBox(const AABB &local, const Math::Matrix4 &m)
    {
        AABB box;
        for (int i = 0; i < 8; ++i)
            box.expand(m.transformPoint(Math::Point3D((i & 1) ? local.max.x : local.min.x,
                (i & 2) ? local.max.y : local.min.y, (i & 4) ? local.max.z : local.min.z)));
        return box;
    }

    double axisOf(const Math::Point3D &p, int axis)
    {
        return axis == 0 ? p.x : (axis == 1 ? p.y : p.z);
    }

    double area(const AABB &b)
    {
        if (b.empty())
            return 0.0;
        Math::Vector3D e = b.max - b.min;
        return 2.0 * (e.x * e.y + e.y * e.z + e.z * e.x);
    }

    // Binned SAH BVH over boxes. Nodes: [min, first or left child] [max, count], count > 0 for a leaf.
    class BvhBuilder {
        public:
            explicit BvhBuilder(const std::vector<AABB> &boxes) : order(boxes.size()), boxes(boxes)
            {
                std::iota(order.begin(), order.end(), 0);
                for (const AABB &b : boxes)
                    centers.push_back(b.center());
            }

            void build()
            {
                if (boxes.empty())
                    return;
                nodes.emplace_back();
                buildNode(0, 0, static_cast<int>(order.size()), 0);
            }

            struct Node {
                AABB box;
                int first = 0;
                int count = 0;
            };
            std::vector<Node> nodes;
            std::vector<int> order;

        private:
            static constexpr int BINS = 16;
            static constexpr int MAX_DEPTH = 30; // the shader's traversal stack holds 32 entries

            const std::vector<AABB> &boxes;
            std::vector<Math::Point3D> centers;

            void makeLeaf(int index, int start, int end)
            {
                nodes[index].first = start;
                nodes[index].count = end - start;
            }

            void buildNode(int index, int start, int end, int depth)
            {
                AABB box, centroids;
                for (int i = start; i < end; ++i) {
                    box.expand(boxes[order[i]]);
                    centroids.expand(centers[order[i]]);
                }
                nodes[index].box = box;
                const int count = end - start;
                if (count <= 2 || depth >= MAX_DEPTH) {
                    makeLeaf(index, start, end);
                    return;
                }
                Math::Vector3D extent = centroids.max - centroids.min;
                int axis = (extent.x >= extent.y && extent.x >= extent.z) ? 0 : (extent.y >= extent.z ? 1 : 2);
                double lo = axisOf(centroids.min, axis), size = axisOf(centroids.max, axis) - lo;
                int mid = start + count / 2;
                if (size > 1e-12) {
                    // Cost of splitting after each bin: area * count on both sides
                    std::array<AABB, BINS> binBox;
                    std::array<int, BINS> binCount{};
                    auto binOf = [&](int prim) {
                        int b = static_cast<int>((axisOf(centers[prim], axis) - lo) / size * BINS);
                        return std::clamp(b, 0, BINS - 1);
                    };
                    for (int i = start; i < end; ++i) {
                        int b = binOf(order[i]);
                        binBox[b].expand(boxes[order[i]]);
                        ++binCount[b];
                    }
                    std::array<double, BINS> leftCost{};
                    AABB acc;
                    int n = 0;
                    for (int b = 0; b < BINS - 1; ++b) {
                        acc.expand(binBox[b]);
                        n += binCount[b];
                        leftCost[b] = area(acc) * n;
                    }
                    acc = AABB();
                    n = 0;
                    double best = 1e300;
                    int bestBin = -1;
                    for (int b = BINS - 1; b > 0; --b) {
                        acc.expand(binBox[b]);
                        n += binCount[b];
                        double cost = leftCost[b - 1] + area(acc) * n;
                        if (cost < best) {
                            best = cost;
                            bestBin = b;
                        }
                    }
                    double leafCost = area(box) * count;
                    if (count <= 4 && best >= leafCost) {
                        makeLeaf(index, start, end);
                        return;
                    }
                    auto split = std::partition(order.begin() + start, order.begin() + end,
                        [&](int prim) { return binOf(prim) < bestBin; });
                    mid = static_cast<int>(split - order.begin());
                }
                if (mid <= start || mid >= end) {
                    // Every centre in the same place, or one empty side: split the list in two
                    mid = start + count / 2;
                    std::nth_element(order.begin() + start, order.begin() + mid, order.begin() + end,
                        [&](int a, int b) { return axisOf(centers[a], axis) < axisOf(centers[b], axis); });
                }
                int left = static_cast<int>(nodes.size());
                nodes.emplace_back();
                nodes.emplace_back();
                nodes[index].first = left;
                nodes[index].count = 0;
                buildNode(left, start, mid, depth + 1);
                buildNode(left + 1, mid, end, depth + 1);
            }
    };
}

Encoder::Encoder()
{
    transforms.push_back(Math::Matrix4());
    materialStack.push_back(MaterialContext());
}

void Encoder::fail(const std::string &why)
{
    if (reason.empty())
        reason = why;
}

void Encoder::pushTransform(const Math::Matrix4 &toWorld)
{
    transforms.push_back(transforms.back() * toWorld);
    cachedTransform[0] = cachedTransform[1] = -1;
}

void Encoder::popTransform()
{
    transforms.pop_back();
    cachedTransform[0] = cachedTransform[1] = -1;
}

bool Encoder::pushMaterial(const Material &material, const Math::Point3D &pivot)
{
    MaterialContext context;
    context.index = materialFor(material, pivot);
    context.toWorld = transforms.back();
    materialStack.push_back(context);
    cachedTransform[0] = cachedTransform[1] = -1;
    return context.index >= 0;
}

void Encoder::popMaterial()
{
    materialStack.pop_back();
    cachedTransform[0] = cachedTransform[1] = -1;
}

void Encoder::pushInts(std::vector<float> &v, int a, int b, int c, int d)
{
    v.push_back(intBits(a));
    v.push_back(intBits(b));
    v.push_back(intBits(c));
    v.push_back(intBits(d));
}

// Transform record: world -> local (rays), local -> material space (A) and its normal matrix,
// material -> world (B) and its normal matrix, world -> material. Without a material, A = I.
int Encoder::transformFor(bool useMaterial)
{
    const MaterialContext &context = materialStack.back();
    useMaterial = useMaterial && context.index >= 0;
    int &cached = cachedTransform[useMaterial ? 1 : 0];
    if (cached >= 0)
        return cached;
    const Math::Matrix4 &current = transforms.back();
    if (std::abs(current.determinant3()) < 1e-300) {
        fail("transformation matrix is not invertible");
        return -1;
    }
    Math::Matrix4 B = useMaterial ? context.toWorld : current;
    Math::Matrix4 invB = B.inverseAffine();
    Math::Matrix4 A = invB * current;
    pushRows(data.transforms, current.inverseAffine());
    pushRows(data.transforms, A);
    pushNormalRows(data.transforms, A.inverseAffine());
    pushRows(data.transforms, B);
    pushNormalRows(data.transforms, invB);
    pushRows(data.transforms, invB);
    cached = static_cast<int>(data.transforms.size() / 4 / TRANSFORM_STRIDE) - 1;
    return cached;
}

int Encoder::materialFor(const Material &m, const Math::Point3D &pivot)
{
    auto key = std::make_pair(&m, std::vector<double>{pivot.x, pivot.y, pivot.z});
    auto found = materialIndex.find(key);
    if (found != materialIndex.end())
        return found->second;
    TextureDesc texture;
    if (m.texture && !m.texture->encodeGpu(texture, *this)) {
        fail("texture not supported by the GPU");
        return -1;
    }
    int normalMap = m.normalMap ? addImage(m.normalMap) : -1;
    if (failed())
        return -1;
    std::vector<float> &v = data.materials;
    pushVec4(v, m.reflection, m.refractionIndex, m.specular, m.shininess);
    v.push_back(m.emissive ? 1.0f : 0.0f);
    v.push_back(intBits(texture.type));
    v.push_back(intBits(static_cast<int>(m.mapping)));
    v.push_back(static_cast<float>(m.uvScale));
    pushVec4(v, texture.colorA.x, texture.colorA.y, texture.colorA.z, texture.size);
    pushVec4(v, texture.colorB.x, texture.colorB.y, texture.colorB.z, 0.0);
    v.back() = intBits(texture.image);
    pushVec4(v, pivot.x, pivot.y, pivot.z, 0.0);
    v.back() = intBits(normalMap);
    pushVec4(v, m.normalStrength, 0.0, 0.0, 0.0);
    int index = static_cast<int>(v.size() / 4 / MATERIAL_STRIDE) - 1;
    materialIndex[key] = index;
    return index;
}

bool Encoder::addObject(ObjectType type, const Math::Vector4D &color, const std::vector<double> &params,
    bool bounded, const AABB &localBox, bool ownMaterial)
{
    if (params.size() > 16) {
        fail("too many object parameters");
        return false;
    }
    int transform = transformFor(!ownMaterial);
    if (transform < 0)
        return false;
    int material = ownMaterial ? -1 : materialStack.back().index;
    Leaf leaf;
    int flags = isIdentity(transforms.back()) ? 0 : FLAG_LOCAL;
    pushInts(leaf.record, type, transform, material, flags);
    pushVec4(leaf.record, color.x, color.y, color.z, color.w);
    for (double p : params)
        leaf.record.push_back(static_cast<float>(p));
    leaf.record.resize(OBJECT_STRIDE * 4, 0.0f);
    leaf.bounded = bounded;
    if (bounded)
        leaf.box = transformBox(localBox, transforms.back());
    leaves.push_back(std::move(leaf));
    return true;
}

bool Encoder::addTriangle(const Math::Point3D &p0, const Math::Point3D &p1, const Math::Point3D &p2,
    const Math::Vector3D &normal, const Math::Vector4D &color)
{
    int transform = transformFor(true);
    if (transform < 0)
        return false;
    const Math::Matrix4 &current = transforms.back();
    const MaterialContext &context = materialStack.back();
    // Normal in the material space (or the triangle's own space without a material): the shader
    // takes it to world space with the normal matrix of B, like the chain of TransformedPrimitive.
    Math::Vector3D n = normal;
    if (context.index >= 0) {
        Math::Matrix4 A = context.toWorld.inverseAffine() * current;
        n = normalTransform(A.inverseAffine(), normal);
        double len = n.length();
        if (len > 0.0)
            n /= len;
    }
    Math::Point3D w0 = current.transformPoint(p0);
    Math::Point3D w1 = current.transformPoint(p1);
    Math::Point3D w2 = current.transformPoint(p2);
    Math::Vector3D e1 = w1 - w0, e2 = w2 - w0;
    Leaf leaf;
    pushInts(leaf.record, TRIANGLE, transform, context.index, 0);
    pushVec4(leaf.record, color.x, color.y, color.z, color.w);
    pushVec4(leaf.record, w0.x, w0.y, w0.z, n.x);
    pushVec4(leaf.record, e1.x, e1.y, e1.z, n.y);
    pushVec4(leaf.record, e2.x, e2.y, e2.z, n.z);
    pushVec4(leaf.record, 0, 0, 0, 0);
    leaf.bounded = true;
    leaf.box = AABB(w0, w1);
    leaf.box.expand(w2);
    leaves.push_back(std::move(leaf));
    return true;
}

bool Encoder::addLight(LightType type, const Math::Vector3D &color, const Math::Vector3D &vector, int samples,
    double maxDistance)
{
    pushInts(data.lights, type, samples, 0, 0);
    pushVec4(data.lights, color.x, color.y, color.z, maxDistance);
    pushVec4(data.lights, vector.x, vector.y, vector.z, 0.0);
    ++data.lightCount;
    return true;
}

int Encoder::addImage(const std::shared_ptr<Image> &image)
{
    if (!image) {
        fail("missing image");
        return -1;
    }
    auto found = imageIndex.find(image.get());
    if (found != imageIndex.end())
        return found->second;
    const std::vector<Math::Vector3D> &pixels = image->getPixels();
    std::size_t offset = data.texels.size();
    if (offset + pixels.size() > 0x7fffffffu) {
        fail("images too large for the GPU");
        return -1;
    }
    auto byte = [](double c) { return static_cast<std::uint32_t>(std::clamp(std::lround(c), 0L, 255L)); };
    for (const Math::Vector3D &p : pixels)
        data.texels.push_back(byte(p.x) | (byte(p.y) << 8) | (byte(p.z) << 16) | (255u << 24));
    int index = static_cast<int>(data.extra.size() / 4);
    pushInts(data.extra, static_cast<int>(offset), image->getWidth(), image->getHeight(), 0);
    imageIndex[image.get()] = index;
    return index;
}

int Encoder::addProfile(const std::vector<Math::Vector4D> &values)
{
    int index = static_cast<int>(data.extra.size() / 4);
    for (const Math::Vector4D &v : values)
        pushVec4(data.extra, v.x, v.y, v.z, v.w);
    return index;
}

bool Encoder::finish(const Math::Vector3D &background, SceneData &out, std::string &error)
{
    if (failed()) {
        error = reason;
        return false;
    }
    std::vector<int> bounded;
    std::vector<AABB> boxes;
    for (std::size_t i = 0; i < leaves.size(); ++i) {
        Leaf &leaf = leaves[i];
        if (!leaf.bounded) {
            data.objects.insert(data.objects.end(), leaf.record.begin(), leaf.record.end());
            continue;
        }
        // Padding against float rounding (flat boxes of disks and triangles above all)
        AABB box = leaf.box;
        double m = std::max({std::abs(box.min.x), std::abs(box.min.y), std::abs(box.min.z), std::abs(box.max.x),
            std::abs(box.max.y), std::abs(box.max.z), 1.0});
        double pad = 1e-5 * m;
        box.expand(Math::Point3D(box.min.x - pad, box.min.y - pad, box.min.z - pad));
        box.expand(Math::Point3D(box.max.x + pad, box.max.y + pad, box.max.z + pad));
        bounded.push_back(static_cast<int>(i));
        boxes.push_back(box);
    }
    data.unboundedCount = static_cast<int>(data.objects.size() / 4 / OBJECT_STRIDE);
    BvhBuilder bvh(boxes);
    bvh.build();
    for (int k : bvh.order) {
        const Leaf &leaf = leaves[static_cast<std::size_t>(bounded[static_cast<std::size_t>(k)])];
        data.objects.insert(data.objects.end(), leaf.record.begin(), leaf.record.end());
    }
    for (const BvhBuilder::Node &node : bvh.nodes) {
        int first = node.count > 0 ? node.first + data.unboundedCount : node.first;
        pushVec4(data.nodes, node.box.min.x, node.box.min.y, node.box.min.z, 0.0);
        data.nodes.back() = intBits(first);
        pushVec4(data.nodes, node.box.max.x, node.box.max.y, node.box.max.z, 0.0);
        data.nodes.back() = intBits(node.count);
    }
    data.objectCount = static_cast<int>(data.objects.size() / 4 / OBJECT_STRIDE);
    data.nodeCount = static_cast<int>(bvh.nodes.size());
    data.background = background;
    // The shader reads every buffer: none may be empty
    for (std::vector<float> *v : {&data.objects, &data.nodes, &data.transforms, &data.materials, &data.lights,
             &data.extra})
        if (v->empty())
            v->assign(4, 0.0f);
    if (data.texels.empty())
        data.texels.push_back(0);
    out = std::move(data);
    return true;
}

bool Gpu::encodeScene(const Scene &scene, SceneData &out, std::string &error)
{
    Encoder encoder;
    for (const auto &primitive : scene.getPrimitives())
        if (!primitive->encodeGpu(encoder)) {
            encoder.fail("primitive not supported by the GPU");
            break;
        }
    for (const auto &light : scene.getLights())
        if (!encoder.failed() && !light->encodeGpu(encoder))
            encoder.fail("light not supported by the GPU");
    return encoder.finish(scene.getBackgroundColor(), out, error);
}
