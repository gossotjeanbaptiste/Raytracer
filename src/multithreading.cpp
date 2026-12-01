#include "utility/multithreading.hpp"
#include <algorithm>
#include <atomic>
#include <thread>

using namespace RayTracer;

static Math::Vector3D renderPixel(const Scene &scene, const Camera &camera,
    const RenderSettings &settings, int column, int row)
{
    const int n = settings.samplesPerAxis;
    Math::Vector3D sum(0, 0, 0);
    // Image rows go top to bottom, camera v goes bottom to top.
    const int fromBottom = settings.height - 1 - row;

    for (int sy = 0; sy < n; ++sy) {
        for (int sx = 0; sx < n; ++sx) {
            double u = (column + (sx + 0.5) / n) / settings.width;
            double v = (fromBottom + (sy + 0.5) / n) / settings.height;
            sum += scene.traceRay(camera.ray(u, v));
        }
    }
    return sum / static_cast<double>(n * n);
}

static void workerThread(const Scene &scene, const Camera &camera,
    const RenderSettings &settings, std::atomic<std::size_t> &nextTask,
    std::vector<Math::Vector3D> &pixels)
{
    const std::size_t total = pixels.size();
    const std::size_t width = static_cast<std::size_t>(settings.width);

    while (true) {
        std::size_t task = nextTask.fetch_add(1, std::memory_order_relaxed);
        if (task >= total)
            break;
        int column = static_cast<int>(task % width);
        int row = static_cast<int>(task / width);
        pixels[task] = renderPixel(scene, camera, settings, column, row);
    }
}

std::vector<Math::Vector3D> RayTracer::renderMultithreaded(const Scene &scene,
    const Camera &camera, const RenderSettings &settings)
{
    const std::size_t total = static_cast<std::size_t>(settings.width)
        * static_cast<std::size_t>(settings.height);
    std::vector<Math::Vector3D> pixels(total);
    std::atomic<std::size_t> nextTask(0);

    // Keep one core free so the machine stays responsive.
    // hardware_concurrency() may return 0 when the value is unknown.
    unsigned int hardware = std::thread::hardware_concurrency();
    std::size_t workerCount = hardware > 1 ? hardware - 1 : 1;
    workerCount = std::min(workerCount, std::max<std::size_t>(total, 1));

    std::vector<std::thread> workers;
    workers.reserve(workerCount);
    for (std::size_t i = 0; i < workerCount; ++i)
        workers.emplace_back(workerThread, std::cref(scene), std::cref(camera),
            std::cref(settings), std::ref(nextTask), std::ref(pixels));
    for (std::thread &worker : workers)
        worker.join();
    return pixels;
}
