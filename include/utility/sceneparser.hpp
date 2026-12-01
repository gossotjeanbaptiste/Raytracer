#pragma once

#include "scene.hpp"
#include "camera.hpp"
#include "rendersettings.hpp"
#include "../primitives/transform.hpp"
#include <string>
#include <vector>

namespace RayTracer {
    // Reads a .cfg scene file: one command per line, '#' starts a comment.
    // Primitives and lights are built through the Factory (see factory.hpp).
    // Every error is reported on stderr with its line number; loadScene then returns false.
    class SceneParser {
        public:
            static bool loadScene(const std::string &filename, Scene &scene,
                Camera &camera, RenderSettings &settings);

        private:
            struct State {
                Scene &scene;
                Camera &camera;
                RenderSettings &settings;
                Transform pendingTransform;
                bool cameraFound = false;
                int lineNum = 0;
            };

            static bool parseLine(const std::string &line, State &state);
            static bool parseTransform(const std::vector<std::string> &tokens, State &state);
            static bool parseCamera(const std::vector<double> &values, State &state);
            static bool parseAntialiasing(const std::vector<double> &values, State &state);
            static bool parseBackground(const std::vector<double> &values, State &state);
    };
}
