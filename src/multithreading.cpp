#include "utility/multithreading.hpp"
#include "gpu/gpurenderer.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <thread>

using namespace RayTracer;

// Colour at a position given in pixel units (x from the left, y from the bottom).
static Math::Vector3D sampleAt(const Scene &scene, const Camera &camera,
    const RenderSettings &settings, double x, double y)
{
    return scene.traceRay(camera.ray(x / settings.width, y / settings.height));
}

static double maxChannelDifference(const Math::Vector3D &a, const Math::Vector3D &b)
{
    return std::max({std::abs(a.x - b.x), std::abs(a.y - b.y), std::abs(a.z - b.z)});
}

// Adaptive supersampling: the square is subdivided only where its corner and centre
// colours differ too much (edges, small details), uniform areas cost 1 extra sample.
static Math::Vector3D adaptiveSquare(const Scene &scene, const Camera &camera,
    const RenderSettings &settings, double x, double y, double size, int depth,
    const Math::Vector3D &c00, const Math::Vector3D &c10, const Math::Vector3D &c01, const Math::Vector3D &c11)
{
    double half = size / 2.0;
    Math::Vector3D center = sampleAt(scene, camera, settings, x + half, y + half);
    double diff = std::max({maxChannelDifference(c00, center), maxChannelDifference(c10, center),
        maxChannelDifference(c01, center), maxChannelDifference(c11, center)});
    if (depth <= 0 || diff < settings.adaptiveThreshold)
        return (c00 + c10 + c01 + c11) * 0.125 + center * 0.5;

    Math::Vector3D bottom = sampleAt(scene, camera, settings, x + half, y);
    Math::Vector3D top = sampleAt(scene, camera, settings, x + half, y + size);
    Math::Vector3D left = sampleAt(scene, camera, settings, x, y + half);
    Math::Vector3D right = sampleAt(scene, camera, settings, x + size, y + half);
    Math::Vector3D sum = adaptiveSquare(scene, camera, settings, x, y, half, depth - 1, c00, bottom, left, center)
        + adaptiveSquare(scene, camera, settings, x + half, y, half, depth - 1, bottom, c10, center, right)
        + adaptiveSquare(scene, camera, settings, x, y + half, half, depth - 1, left, center, c01, top)
        + adaptiveSquare(scene, camera, settings, x + half, y + half, half, depth - 1, center, right, top, c11);
    return sum * 0.25;
}

Math::Vector3D RayTracer::renderPixel(const Scene &scene, const Camera &camera,
    const RenderSettings &settings, int column, int row)
{
    if (settings.adaptive) {
        double x = column;
        double y = settings.height - 1 - row;
        return adaptiveSquare(scene, camera, settings, x, y, 1.0, settings.adaptiveDepth,
            sampleAt(scene, camera, settings, x, y), sampleAt(scene, camera, settings, x + 1, y),
            sampleAt(scene, camera, settings, x, y + 1), sampleAt(scene, camera, settings, x + 1, y + 1));
    }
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
    const RenderSettings &settings, int firstRow, std::atomic<std::size_t> &nextTask,
    std::vector<Math::Vector3D> &pixels)
{
    const std::size_t total = pixels.size();
    const std::size_t width = static_cast<std::size_t>(settings.width);

    while (true) {
        std::size_t task = nextTask.fetch_add(1, std::memory_order_relaxed);
        if (task >= total)
            break;
        int column = static_cast<int>(task % width);
        int row = firstRow + static_cast<int>(task / width);
        pixels[task] = renderPixel(scene, camera, settings, column, row);
    }
}

unsigned int RayTracer::localThreadCount()
{
    // Keep one core free so the machine stays responsive.
    // hardware_concurrency() may return 0 when the value is unknown.
    unsigned int hardware = std::thread::hardware_concurrency();
    return hardware > 1 ? hardware - 1 : 1;
}

std::vector<Math::Vector3D> RayTracer::renderRows(const Scene &scene, const Camera &camera,
    const RenderSettings &settings, int firstRow, int rowCount, unsigned int threadCount)
{
    const std::size_t total = static_cast<std::size_t>(settings.width)
        * static_cast<std::size_t>(std::max(rowCount, 0));
    std::vector<Math::Vector3D> pixels(total);
    std::atomic<std::size_t> nextTask(0);
    std::size_t workerCount = std::min<std::size_t>(std::max(threadCount, 1u), std::max<std::size_t>(total, 1));

    std::vector<std::thread> workers;
    workers.reserve(workerCount);
    for (std::size_t i = 0; i < workerCount; ++i)
        workers.emplace_back(workerThread, std::cref(scene), std::cref(camera),
            std::cref(settings), firstRow, std::ref(nextTask), std::ref(pixels));
    for (std::thread &worker : workers)
        worker.join();
    return pixels;
}

std::vector<unsigned char> RayTracer::toRGB(const std::vector<Math::Vector3D> &pixels)
{
    std::vector<unsigned char> bytes(pixels.size() * 3);
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        bytes[i * 3] = toByte(pixels[i].x);
        bytes[i * 3 + 1] = toByte(pixels[i].y);
        bytes[i * 3 + 2] = toByte(pixels[i].z);
    }
    return bytes;
}

std::vector<Math::Vector3D> RayTracer::renderMultithreaded(const Scene &scene,
    const Camera &camera, const RenderSettings &settings)
{
    return renderRows(scene, camera, settings, 0, settings.height, localThreadCount());
}

std::vector<Math::Vector3D> RayTracer::render(const Scene &scene, const Camera &camera,
    const RenderSettings &settings, RenderReport *report)
{
    RenderReport local;
    RenderReport &r = report ? *report : local;
    r = RenderReport();
    std::vector<Math::Vector3D> pixels;
    // Without the BVH the point is to measure the CPU speed-up of the space partitioning
    if (!settings.useGpu || !settings.useBVH)
        r.gpuError = "disabled";
    else if (Gpu::render(scene, camera, settings, pixels, r.gpuError)) {
        r.gpu = true;
        r.device = Gpu::deviceName() + (settings.hybrid ? " + CPU" : "");
        return pixels;
    }
    r.device = "CPU (" + std::to_string(localThreadCount()) + " threads)";
    return renderMultithreaded(scene, camera, settings);
}
