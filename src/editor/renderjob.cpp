#include "editor/renderjob.hpp"
#include "gpu/gpurenderer.hpp"
#include "utility/multithreading.hpp"
#include "utility/sceneparser.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <sstream>

using namespace Editor;

struct ProgressiveRenderer::Job {
    RayTracer::Scene scene;
    RayTracer::Camera camera;
    RayTracer::RenderSettings settings;
    unsigned threads = 4;

    std::atomic<bool> cancel{false};
    std::atomic<bool> running{false};
    std::atomic<bool> finished{false};
    std::atomic<int> pass{0};
    std::atomic<int> passCount{0};
    std::atomic<int> rowsDone{0};
    std::atomic<int> passRows{1};
    std::atomic<std::int64_t> lastWake{0};
    std::chrono::steady_clock::time_point start;
    std::atomic<double> seconds{0.0};

    mutable std::mutex mutex;           // protects `image`, `version`, `device` and `gpuError`
    std::vector<unsigned char> image;   // RGB, settings.width x settings.height, top row first
    std::uint64_t version = 0;
    std::string device;
    std::string gpuError;
};

static std::int64_t nowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

ProgressiveRenderer::ProgressiveRenderer() = default;

ProgressiveRenderer::~ProgressiveRenderer()
{
    cancel();
}

void ProgressiveRenderer::setWakeCallback(std::function<void()> callback)
{
    wake = std::move(callback);
}

void ProgressiveRenderer::setPaused(bool p)
{
    paused = p;
}

void ProgressiveRenderer::cancel()
{
    if (job)
        job->cancel = true;
    if (controller.joinable())
        controller.join();
}

void ProgressiveRenderer::wait()
{
    if (controller.joinable())
        controller.join();
}

bool ProgressiveRenderer::start(const RenderRequest &request, std::string &error)
{
    cancel();
    auto next = std::make_shared<Job>();
    next->settings = request.options;
    next->settings.ignoreCluster = true;
    next->settings.time = request.time;
    next->settings.requireCamera = !request.useViewCamera;

    std::stringstream captured;
    bool ok = false;
    try {
        ok = RayTracer::SceneParser::loadSceneFromString(request.sceneText, request.scenePath, next->scene,
            next->camera, next->settings, captured);
    } catch (const std::exception &e) {
        captured << "Error: " << e.what() << "\n";
    }
    if (!ok) {
        error = captured.str();
        return false;
    }

    double scale = std::clamp(request.resolutionScale, 0.05, 1.0);
    next->settings.width = std::max(1, static_cast<int>(std::lround(next->settings.width * scale)));
    next->settings.height = std::max(1, static_cast<int>(std::lround(next->settings.height * scale)));
    if (request.useViewCamera) {
        // Same screen construction as RayTracer::Camera, from the editor's view basis.
        double aspect = static_cast<double>(next->settings.width) / next->settings.height;
        double vh = 2.0 * std::tan(request.fov * M_PI / 360.0);
        double vw = vh * aspect;
        Math::Vector3D r(request.right[0], request.right[1], request.right[2]);
        Math::Vector3D u(request.up[0], request.up[1], request.up[2]);
        Math::Vector3D f(request.forward[0], request.forward[1], request.forward[2]);
        Math::Point3D eye(request.eye[0], request.eye[1], request.eye[2]);
        Math::Vector3D horizontal = r * vw, vertical = u * vh;
        next->camera.origin = eye;
        next->camera.screen = RayTracer::Rectangle3D(eye + f - horizontal / 2.0 - vertical / 2.0, horizontal, vertical);
    }
    next->threads = std::max(1u, request.threads);
    next->image.assign(static_cast<std::size_t>(next->settings.width) * next->settings.height * 3, 0);
    next->running = true;
    next->start = std::chrono::steady_clock::now();
    job = next;

    std::function<void()> wakeCopy = wake;
    std::atomic<bool> *pausedFlag = &paused;
    controller = std::thread([next, wakeCopy, pausedFlag]() {
        Job &j = *next;
        const int W = j.settings.width, H = j.settings.height;
        std::vector<int> factors;
        for (int f : {8, 4, 2})
            if (W / f >= 16 && H / f >= 16)
                factors.push_back(f);
        factors.push_back(1);
        j.passCount = static_cast<int>(factors.size());

        auto notify = [&](bool force) {
            std::int64_t t = nowMs();
            if (wakeCopy && (force || t - j.lastWake >= 100)) {
                j.lastWake = t;
                wakeCopy();
            }
        };

        // Pixels of a pass into the image: each preview pixel covers an f x f block of the final image
        auto store = [&](const std::vector<unsigned char> &rgb, int f, int width, int firstRow, int rows) {
            std::lock_guard<std::mutex> lock(j.mutex);
            for (int y = firstRow * f; y < std::min(H, (firstRow + rows) * f); ++y)
                for (int x = 0; x < W; ++x) {
                    const unsigned char *src = &rgb[(static_cast<std::size_t>(y / f - firstRow) * width
                        + std::min(width - 1, x / f)) * 3];
                    unsigned char *dst = &j.image[(static_cast<std::size_t>(y) * W + x) * 3];
                    dst[0] = src[0];
                    dst[1] = src[1];
                    dst[2] = src[2];
                }
            ++j.version;
        };
        auto setDevice = [&](const std::string &device, const std::string &gpuError) {
            std::lock_guard<std::mutex> lock(j.mutex);
            j.device = device;
            j.gpuError = gpuError;
        };
        bool gpu = j.settings.useGpu;
        if (!gpu)
            setDevice("CPU (" + std::to_string(j.threads) + " threads)", "");

        for (std::size_t p = 0; p < factors.size() && !j.cancel; ++p) {
            int f = factors[p];
            RayTracer::RenderSettings s = j.settings;
            if (f > 1) {
                // Preview passes: lower resolution, no antialiasing
                s.width = (W + f - 1) / f;
                s.height = (H + f - 1) / f;
                s.samplesPerAxis = 1;
                s.adaptive = false;
            }
            j.pass = static_cast<int>(p) + 1;
            j.rowsDone = 0;
            j.passRows = s.height;
            if (gpu) {
                // The whole pass on the graphics card (called back between its dispatches)
                std::vector<Math::Vector3D> pixels;
                std::string error;
                bool ok = RayTracer::Gpu::render(j.scene, j.camera, s, pixels, error, [&](double fraction) {
                    while (pausedFlag->load() && !j.cancel)
                        std::this_thread::sleep_for(std::chrono::milliseconds(50));
                    j.rowsDone = static_cast<int>(fraction * s.height);
                    notify(false);
                    return !j.cancel.load();
                });
                if (ok) {
                    setDevice("GPU : " + RayTracer::Gpu::deviceName() + (s.hybrid ? " + CPU" : ""), "");
                    store(RayTracer::toRGB(pixels), f, s.width, 0, s.height);
                    j.rowsDone = s.height;
                    j.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - j.start).count();
                    notify(true);
                    continue;
                }
                if (j.cancel)
                    break;
                // No graphics card, or a scene it cannot render: this pass and the next ones on the CPU
                gpu = false;
                setDevice("CPU (" + std::to_string(j.threads) + " threads)", error);
            }
            std::atomic<int> nextRow{0};
            auto worker = [&]() {
                std::vector<unsigned char> row(static_cast<std::size_t>(s.width) * 3);
                while (!j.cancel) {
                    while (pausedFlag->load() && !j.cancel)
                        std::this_thread::sleep_for(std::chrono::milliseconds(50));
                    int r = nextRow.fetch_add(1);
                    if (r >= s.height || j.cancel)
                        break;
                    for (int c = 0; c < s.width; ++c) {
                        Math::Vector3D color = RayTracer::renderPixel(j.scene, j.camera, s, c, r);
                        row[c * 3] = RayTracer::toByte(color.x);
                        row[c * 3 + 1] = RayTracer::toByte(color.y);
                        row[c * 3 + 2] = RayTracer::toByte(color.z);
                    }
                    store(row, f, s.width, r, 1);
                    ++j.rowsDone;
                    notify(false);
                }
            };
            std::vector<std::thread> pool;
            for (unsigned t = 0; t < j.threads; ++t)
                pool.emplace_back(worker);
            for (auto &th : pool)
                th.join();
            j.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - j.start).count();
            notify(true);
        }
        j.finished = !j.cancel;
        j.running = false;
        j.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - j.start).count();
        notify(true);
    });
    return true;
}

RenderStatus ProgressiveRenderer::status() const
{
    RenderStatus s;
    s.paused = paused;
    if (!job)
        return s;
    s.running = job->running;
    s.finished = job->finished;
    s.pass = job->pass;
    s.passCount = job->passCount;
    s.width = job->settings.width;
    s.height = job->settings.height;
    double fraction = job->passRows > 0 ? double(job->rowsDone) / job->passRows : 0.0;
    s.progress = s.passCount > 0 ? std::min(1.0, (std::max(0, s.pass - 1) + fraction) / s.passCount) : 0.0;
    if (s.finished)
        s.progress = 1.0;
    s.seconds = s.running ? std::chrono::duration<double>(std::chrono::steady_clock::now() - job->start).count()
                          : job->seconds.load();
    std::lock_guard<std::mutex> lock(job->mutex);
    s.device = job->device;
    s.gpuError = job->gpuError;
    return s;
}

bool ProgressiveRenderer::copyIfChanged(std::vector<unsigned char> &rgb, int &width, int &height,
    std::uint64_t &version) const
{
    if (!job)
        return false;
    std::lock_guard<std::mutex> lock(job->mutex);
    if (job->version == version && !rgb.empty())
        return false;
    rgb = job->image;
    width = job->settings.width;
    height = job->settings.height;
    version = job->version;
    return true;
}
