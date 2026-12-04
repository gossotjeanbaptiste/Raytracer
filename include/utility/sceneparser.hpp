#pragma once

#include "scene.hpp"
#include "camera.hpp"
#include "rendersettings.hpp"
#include "../primitives/transform.hpp"
#include "../primitives/animation.hpp"
#include "../materials/material.hpp"
#include <map>
#include <memory>
#include <string>
#include <iostream>
#include <vector>

namespace RayTracer {
    // Reads a .cfg scene file: one command per line, '#' starts a comment.
    // Primitives and lights are built through the Factory (see factory.hpp).
    // Every error is reported on `log` (stderr by default) as "file:line: message"; loadScene then returns false.
    class SceneParser {
        public:
            static bool loadScene(const std::string &filename, Scene &scene,
                Camera &camera, RenderSettings &settings);
            // Same, from text already in memory (used by cluster workers).
            // `filename` is only used for error messages and to resolve relative paths.
            // `log` receives the errors and warnings of this call only (safe with several threads).
            static bool loadSceneFromString(const std::string &text, const std::string &filename,
                Scene &scene, Camera &camera, RenderSettings &settings, std::ostream &log = std::cerr);

            // The arguments of an "antialiasing:" line ({"2"} or {"adaptive", "2", "16"}) into
            // `settings`; false + `error` if they are invalid. Shared with --antialiasing.
            static bool parseAntialiasingArgs(const std::vector<std::string> &args, RenderSettings &settings,
                std::string &error);
            // The antialiasing of `settings` as the arguments of an "antialiasing:" line
            static std::string antialiasingArgs(const RenderSettings &settings);

            // Shared with the editor, so that both read the same included files
            static constexpr std::size_t MAX_INCLUDE_DEPTH = 16;
            // Paths in a scene file are relative to that scene file.
            static std::string resolvePath(const std::string &currentFile, const std::string &path);

        private:
            // One level of the scene graph: the root, a "group:" or an "include:".
            struct Context {
                std::vector<std::shared_ptr<IPrimitive>> children;
                Transform transform;                     // pending transform when the group was opened
                std::shared_ptr<Material> material;      // pending material when the group was opened
                Math::Point3D pivot;
                std::string openedAt;                    // "file:line" for error messages
                bool isInclude = false;
            };

            struct State {
                Scene &scene;
                Camera &camera;
                RenderSettings &settings;
                Transform pendingTransform;
                std::shared_ptr<Material> pendingMaterial;
                std::vector<Morph> pendingMorphs;         // "animate: morph" lines for the next primitive
                std::vector<Context> contexts;
                std::vector<std::string> includeStack;  // canonical paths, for cycle detection
                std::map<std::string, std::shared_ptr<Image>> images;
                std::string file;
                int lineNum = 0;
                bool cameraFound = false;
                bool emissive = false;                   // a "material: emissive" shows without light

                State(Scene &s, Camera &c, RenderSettings &r) : scene(s), camera(c), settings(r) {}
            };

            static bool parseStream(std::istream &in, State &state);
            static bool parseLine(const std::string &line, State &state);
            static bool finish(State &state);

            static bool parseTransform(const std::vector<std::string> &tokens, State &state);
            static bool parseAnimate(const std::vector<std::string> &tokens, State &state);
            static bool parseAnimation(const std::vector<double> &values, State &state);
            static bool refuseMorphs(const std::string &what, State &state);
            static bool parseMaterial(const std::vector<std::string> &tokens, State &state);
            static bool parseCamera(const std::vector<double> &values, State &state);
            static bool parseAntialiasing(const std::vector<std::string> &tokens, State &state);
            static bool parseBackground(const std::vector<double> &values, State &state);
            static bool parseGroup(const std::vector<double> &values, State &state);
            static bool parseEnd(const std::vector<double> &values, State &state);
            static bool parseInclude(const std::vector<std::string> &tokens, State &state);
            static bool parseObj(const std::vector<std::string> &tokens, State &state);
            static bool parseCluster(const std::vector<std::string> &tokens, State &state);

            static bool addPrimitive(std::shared_ptr<IPrimitive> object, const Math::Point3D &pivot, State &state);
            static bool closeContext(State &state);
            static std::shared_ptr<Image> loadImage(const std::string &path, State &state);
    };
}
