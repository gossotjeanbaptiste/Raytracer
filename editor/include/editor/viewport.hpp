#pragma once

#include "editor/gl.hpp"
#include "editor/orbitcamera.hpp"
#include "editor/sceneview.hpp"
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace Editor {
    // OpenGL rasterisation of a SceneView: same lighting model as the raytracer
    // (diffuse + Phong, no shadows), procedural / image textures and normal maps.
    class Viewport {
        public:
            ~Viewport();
            bool init(std::string &error);
            // Must be called after every rebuild of the SceneView (it keeps pointers into it).
            void upload(const SceneView &view);
            // Draws inside the given rectangle (OpenGL pixels, origin bottom-left).
            void render(int x, int y, int width, int height, const OrbitCamera &camera,
                const std::optional<NodePath> &selection) const;
            void releaseTextures();

        private:
            struct GpuItem {
                GLuint vao = 0, vbo = 0;
                GLsizei vertexCount = 0;
                const DrawItem *item = nullptr;
                GLuint image = 0, normalMap = 0;
            };

            GLuint program = 0;
            GLuint boxVao = 0, boxVbo = 0;
            std::vector<GpuItem> gpuItems;
            const SceneView *view = nullptr;
            std::map<std::string, GLuint> textures; // image path -> texture (kept between uploads)

            void release();
            GLuint texture(const std::string &path);
            void drawItem(const GpuItem &g) const;
    };
}
