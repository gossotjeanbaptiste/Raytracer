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
    // (diffuse + Phong), procedural / image textures and normal maps.
    //
    // Économe mode: no shadows, no reflections, no MSAA (cheap for integrated GPUs).
    // Qualité mode:
    //  - MSAA 4x;
    //  - shadows of every light drawn by the viewport (up to MAX_LIGHTS per type), attenuated by
    //    the alpha of transparent objects like the raytracer (light * (1 - alpha) per object);
    //  - mirror reflections on reflective planes (re-rendered when the camera moves) and an
    //    environment map captured from the centre of each other reflective object.
    // Shadows and environment maps are only recomputed when the scene changes.
    // In both modes, objects outside the camera's view are not drawn (frustum culling).
    class Viewport {
        public:
            static constexpr int MAX_LIGHTS = 8;        // per type: lighting AND shadows
            static constexpr int MAX_ENV_OBJECTS = 8;   // objects with their own environment map
            static constexpr int MAX_PLANAR = 4;        // mirror planes
            static constexpr int MAX_ANALYTIC_PLANES = 8; // planes whose shadows are computed exactly

            struct Stats {
                int drawn = 0;          // objects drawn in the last main pass
                int total = 0;
                double lightingMs = 0;  // last shadow + environment update (with GPU sync)
                bool lightingPending = false;
                int shadowedLights = 0;
                bool lightsOverCap = false;
                int envObjects = 0;
                int planarReflectors = 0;
                int samples = 0;        // MSAA samples actually used
                double textureMB = 0;   // shadow + reflection textures
            };

            ~Viewport();
            bool init(std::string &error);
            // Must be called after every rebuild of the SceneView (it keeps pointers into it).
            void upload(const SceneView &view);
            void setQuality(bool quality);
            // The items of the uploaded view moved (animateSceneView): shadows follow.
            void moved();
            // The triangles of item `index` of the uploaded view changed (re-meshed morph).
            void reupload(std::size_t index);
            bool quality() const { return qualityMode; }
            // Draws inside the given rectangle (OpenGL pixels, origin bottom-left) of the
            // framebuffer currently bound. While `interacting` (drag in progress) shadows and
            // environment maps keep their previous state and are refreshed afterwards.
            // While `animating` (playback), only the shadows follow the objects at every frame;
            // the environment maps are refreshed when the playback stops.
            void render(int x, int y, int width, int height, const OrbitCamera &camera,
                const std::optional<NodePath> &selection, bool interacting = false, bool animating = false);
            void releaseTextures();
            // Largest size the view can take (the screen showing the window). The anti-aliasing and
            // mirror buffers are created at this size, so maximizing the window does not re-create them.
            void reserveSize(int width, int height);
            const Stats &stats() const { return lastStats; }

        private:
            struct GpuItem {
                GLuint vao = 0, vbo = 0;
                GLsizei vertexCount = 0;
                const DrawItem *item = nullptr;
                GLuint image = 0, normalMap = 0;
                int envLayer = -1;      // layer of its environment map, or -1
                int planar = -1;        // index of its mirror texture this frame, or -1
                bool analyticShadow = false; // infinite plane: shadow computed in the shader, not in the maps
            };

            struct Pass {
                bool shadows = false;
                bool environment = false;
                bool planar = false;
                int exclude = -1;               // item not drawn (a reflector capturing its surroundings)
                const float *pre = nullptr;     // extra matrix applied to positions (mirror)
                bool clip = false;
                float clipPlane[4] = {0, 0, 0, 0};
                float viewOrigin[2] = {0, 0};
                const Frustum *frustum = nullptr;
            };

            struct Mirror {
                GLuint fbo = 0, color = 0, depth = 0;
                int width = 0, height = 0;
            };

            GLuint program = 0, depthProgram = 0, transmitProgram = 0;
            GLuint boxVao = 0, boxVbo = 0;
            GLuint permTexture = 0;
            std::vector<GpuItem> gpuItems;
            const SceneView *view = nullptr;
            std::map<std::string, GLuint> textures; // image path -> texture (kept between uploads)
            Stats lastStats;
            bool qualityMode = false;
            bool lightingDirty = true;

            // Quality resources (created lazily, released in économe mode)
            GLuint msaaFbo = 0, msaaColor = 0, msaaDepth = 0;
            int msaaWidth = 0, msaaHeight = 0, maxSamples = 0;
            bool msaaOk = false;
            int reservedWidth = 0, reservedHeight = 0; // see reserveSize
            GLuint shadowFbo = 0;
            GLuint dirDepth = 0, dirTransDepth = 0, dirTrans = 0;
            GLuint pointDepth = 0, pointTransDepth = 0, pointTrans = 0;
            int dirLayers = 0, dirSize = 0, pointLayers = 0, pointTile = 0;
            bool translucentAllocated = false;
            float dirMatrices[MAX_LIGHTS][16] = {};
            float dirTexel[MAX_LIGHTS] = {};
            float pointFar[MAX_LIGHTS] = {};
            int dirShadowCount = 0, pointShadowCount = 0;
            bool hasTranslucent = false;
            int planeCount = 0;
            float planePoints[MAX_ANALYTIC_PLANES][3] = {};
            float planeNormals[MAX_ANALYTIC_PLANES][3] = {};
            float planeTransmit[MAX_ANALYTIC_PLANES] = {};
            float faceRight[6][3] = {}, faceUp[6][3] = {}, faceForward[6][3] = {};
            GLuint envFbo = 0, envArray = 0, envDepth = 0;
            int envLayers = 0;
            Mirror mirrors[MAX_PLANAR];
            double shadowBytes = 0, envBytes = 0;

            void release();
            void releaseQuality();
            GLuint texture(const std::string &path);
            void drawItem(const GpuItem &g, const Pass &pass) const;
            // Main shading pass; returns the number of objects drawn.
            int drawScene(const float viewProj[16], const double eye[3], const double forward[3], const Pass &pass) const;
            void setLightUniforms(const double forward[3]) const;
            void updateLighting();
            void renderShadows();
            void renderEnvironments();
            void renderMirrors(int width, int height, const float viewProj[16], const double eye[3],
                const double forward[3]);
            void shadowPasses(const float viewProj[16], int layer, GLuint depthArray, GLuint transDepthArray,
                GLuint transArray, int vx, int vy, int size) const;
            bool ensureMsaa(int width, int height);
    };
}
