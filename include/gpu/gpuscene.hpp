#pragma once

#include "../primitives/iprimitive.hpp"
#include "../utility/math/matrix4.hpp"
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace RayTracer {
    class Scene;
    class Image;
    struct Material;

    // The scene flattened into plain arrays for the GPU raytracer (see gpu/gpurenderer.hpp).
    //
    // The CPU scene is a tree of decorators (transforms, materials) and composites (groups, meshes):
    // every primitive, light and texture knows how to describe itself to the Encoder
    // (IPrimitive::encodeGpu...), the decorators push their state on the way down, and each leaf
    // becomes one object of the flat list with the transform and the material in effect above it.
    // The groups disappear: one BVH is built over all the bounded objects of the scene.
    //
    // Anything the GPU does not know (a primitive without encodeGpu) makes the encoding fail,
    // and the frame is rendered by the CPU instead.
    namespace Gpu {
        // Object types, shared with the shader (gpu/shader.cpp)
        enum ObjectType : int {
            SPHERE = 0, PLANE = 1, CYLINDER = 2, CONE = 3, LIMITED_CYLINDER = 4, LIMITED_CONE = 5,
            DISK = 6, TRIANGLE = 7, TORUS = 8, TANGLECUBE = 9, MOBIUS = 10, MANDELBULB = 11, RINGS = 12
        };
        enum LightType : int { AMBIENT = 0, DIRECTIONAL = 1, POINT = 2, OCCLUSION = 3 };
        enum TextureType : int { NO_TEXTURE = 0, CHESSBOARD = 1, PERLIN = 2, IMAGE_TEXTURE = 3 };

        // Sizes of the records, in vec4 (4 floats)
        constexpr int OBJECT_STRIDE = 6;
        constexpr int NODE_STRIDE = 2;
        constexpr int TRANSFORM_STRIDE = 18;
        constexpr int MATERIAL_STRIDE = 6;
        constexpr int LIGHT_STRIDE = 3;
        // Object flag: the ray is moved into the object's own space before the intersection
        constexpr int FLAG_LOCAL = 1;

        // Description of a texture, filled by ITexture::encodeGpu
        struct TextureDesc {
            TextureType type = NO_TEXTURE;
            Math::Vector3D colorA;
            Math::Vector3D colorB;
            double size = 1.0;   // chessboard cell size / Perlin scale
            int image = -1;      // IMAGE_TEXTURE: index given by Encoder::addImage
        };

        // Every array is a list of vec4 (integers are stored as their bit pattern).
        struct SceneData {
            std::vector<float> objects;     // OBJECT_STRIDE per object: unbounded ones first, then BVH order
            std::vector<float> nodes;       // NODE_STRIDE per BVH node
            std::vector<float> transforms;  // TRANSFORM_STRIDE per transform
            std::vector<float> materials;   // MATERIAL_STRIDE per material
            std::vector<float> lights;      // LIGHT_STRIDE per light
            std::vector<float> extra;       // image headers and planet ring profiles
            std::vector<std::uint32_t> texels; // RGBA8 pixels of every image
            int objectCount = 0;
            int unboundedCount = 0;
            int nodeCount = 0;
            int lightCount = 0;
            Math::Vector3D background;
        };

        class Encoder {
            public:
                Encoder();

                // Decorators: TransformedPrimitive and MaterialPrimitive wrap the encoding of
                // their child in these calls. An inner material wins over an outer one, as on the CPU.
                void pushTransform(const Math::Matrix4 &toWorld);
                void popTransform();
                bool pushMaterial(const Material &material, const Math::Point3D &pivot);
                void popMaterial();

                // A leaf, in its own space. `params`: up to 16 numbers laid out as the shader
                // expects for `type`. `ownMaterial`: the object ignores the materials around it
                // (planet rings). Returns false if the object cannot be encoded.
                bool addObject(ObjectType type, const Math::Vector4D &color, const std::vector<double> &params,
                    bool bounded, const AABB &localBox, bool ownMaterial = false);
                // Triangles are moved to world space (as many as there are in a big .obj, without
                // a transform per intersection). `normal` is the triangle's own normal.
                bool addTriangle(const Math::Point3D &p0, const Math::Point3D &p1, const Math::Point3D &p2,
                    const Math::Vector3D &normal, const Math::Vector4D &color);
                bool addLight(LightType type, const Math::Vector3D &color, const Math::Vector3D &vector,
                    int samples = 0, double maxDistance = 0.0);
                // Index of an image for TextureDesc::image / normal maps (each image is sent once)
                int addImage(const std::shared_ptr<Image> &image);
                // Index (in vec4 of the extra array) of a list of RGBA values
                int addProfile(const std::vector<Math::Vector4D> &values);

                // Builds the BVH and moves the result out
                bool finish(const Math::Vector3D &background, SceneData &out, std::string &error);

                void fail(const std::string &reason);
                bool failed() const { return !reason.empty(); }
                const std::string &failure() const { return reason; }

            private:
                struct Leaf {
                    std::vector<float> record; // OBJECT_STRIDE * 4 floats
                    bool bounded = false;
                    AABB box;                  // world space
                };
                struct MaterialContext {
                    int index = -1;            // -1: no material
                    Math::Matrix4 toWorld;     // space of the material (where its UV are computed)
                };

                int transformFor(bool useMaterial);
                int materialFor(const Material &material, const Math::Point3D &pivot);
                void pushInts(std::vector<float> &v, int a, int b, int c, int d);

                std::vector<Math::Matrix4> transforms;    // stack: current local -> world
                std::vector<MaterialContext> materialStack;
                std::map<std::pair<const Material *, std::vector<double>>, int> materialIndex;
                std::map<const Image *, int> imageIndex;
                // Transform of the current context, without / with its material (-1: not made yet);
                // reset by every push and pop, shared by all the triangles of a mesh
                int cachedTransform[2] = {-1, -1};

                std::vector<Leaf> leaves;
                SceneData data;
                std::string reason;
        };

        // The whole scene; false + `error` if a part of it cannot be rendered by the GPU.
        bool encodeScene(const Scene &scene, SceneData &out, std::string &error);
    }
}
