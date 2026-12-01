#pragma once

#include "../utility/scene.hpp"
#include "../utility/camera.hpp"
#include "../utility/rendersettings.hpp"
#include <string>
#include <vector>

namespace RayTracer {
    // Clustering: render one image on several machines.
    //
    //   worker machines :  ./raytracer --worker 4242          (from the repository root)
    //   master machine  :  ./raytracer scene.cfg              (scene contains "cluster: HOST 4242")
    //
    // The master sends the scene text to every worker, then hands out blocks of rows from a
    // shared queue; it also renders blocks itself. A worker that disconnects or times out
    // gives its block back to the queue, so the image is always complete.
    // Files used by the scene (include:, obj:, textures) must exist at the same relative
    // paths on the workers.
    namespace Cluster {
        static constexpr int ROWS_PER_BLOCK = 8;

        // Master side. `sceneText` / `sceneName` are sent as-is to the workers.
        std::vector<Math::Vector3D> render(const Scene &scene, const Camera &camera,
            const RenderSettings &settings, const std::string &sceneText, const std::string &sceneName);

        // Worker side: serves masters forever (one at a time). Returns 84 on fatal error.
        int runWorker(int port);
    }
}
