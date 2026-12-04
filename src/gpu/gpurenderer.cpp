#include "gpu/gpurenderer.hpp"
#include "gpu/glcompute.hpp"
#include "gpu/gpuscene.hpp"
#include "utility/multithreading.hpp"
#include "materials/texture.hpp"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <numeric>
#include <atomic>
#include <thread>
#include <utility>
#include <vector>

using namespace RayTracer;
using namespace RayTracer::Gpu;

namespace {
    // Time aimed at for one dispatch: short enough for the watchdog of the drivers (2 s on Windows)
    // and for the editor drawn on the same GPU, long enough to keep the GPU busy
    const double TARGET_MS = 100.0;
    // Pixels per dispatch at least: far fewer leave most of the GPU idle (the time of a dispatch is
    // then the time of its slowest pixel, not the work it holds). Also the first dispatch of a frame.
    const int MIN_ITEMS = 16384;
    // Work groups of a dispatch: persistent threads that share its pixels (see main() in shader.cpp)
    const int GROUPS = 1024;
    const int BLOCK = 8; // work group: 8x8 pixels
    const char *const UNIFORMS[] = {"uImageSize", "uBlocks", "uItemStart", "uItemCount", "uBlockStride", "uCameraOrigin",
        "uScreenOffset", "uScreenH", "uScreenV", "uSamplesPerAxis", "uAdaptiveDepth", "uAdaptiveThreshold",
        "uBackground", "uUnboundedCount", "uNodeCount", "uLightCount", "uSeed"};
    enum Uniform {
        U_IMAGE_SIZE, U_BLOCKS, U_ITEM_START, U_ITEM_COUNT, U_BLOCK_STRIDE, U_CAMERA_ORIGIN, U_SCREEN_OFFSET, U_SCREEN_H,
        U_SCREEN_V, U_SAMPLES, U_ADAPTIVE_DEPTH, U_ADAPTIVE_THRESHOLD, U_BACKGROUND, U_UNBOUNDED, U_NODES,
        U_LIGHTS, U_SEED, U_COUNT
    };
    // objects, nodes, transforms, materials, lights, extra, texels, pixels, counter of the pixels
    // taken, Perlin permutation table
    const int BUFFER_COUNT = 10;

    bool disabledByEnvironment()
    {
        const char *value = std::getenv("RAYTRACER_GPU");
        return value && (std::strcmp(value, "0") == 0 || std::strcmp(value, "off") == 0);
    }

    // Multiplier that visits every block once in a scattered order: coprime with `total`, and
    // small enough for index * stride to fit in 32 bits in the shader
    int blockStride(int total)
    {
        long long limit = std::min<long long>(total, 4294967295LL / std::max(total, 1));
        long long stride = std::max<long long>(1, static_cast<long long>(limit * 0.618));
        while (stride > 1 && std::gcd(stride, static_cast<long long>(total)) != 1)
            --stride;
        return static_cast<int>(stride);
    }

    // The 8x8 blocks of an image, in a scattered order (block = index * stride % total), handed out
    // by an atomic counter: to the GPU alone, or to the GPU and the CPU threads (hybrid mode)
    struct BlockQueue {
        int width = 0, height = 0;
        int blocksX = 0, total = 0, stride = 1;
        std::atomic<int> next{0};
        std::atomic<bool> stop{false};    // cancelled, or the GPU failed

        BlockQueue(int w, int h)
            : width(w), height(h), blocksX((w + 7) / 8), total(((w + 7) / 8) * ((h + 7) / 8)), stride(blockStride(total))
        {
        }
        // Corner (x, y) of the block at `index` in the scattered order
        void corner(int index, int &x, int &y) const
        {
            int block = static_cast<int>((static_cast<long long>(index) * stride) % total);
            x = (block % blocksX) * 8;
            y = (block / blocksX) * 8;
        }
    };

    // The GPU thread and its OpenGL objects. Never destroyed: the thread waits for work until the
    // program ends (destroying a context during the static destruction is not safe everywhere).
    class Device {
        public:
            static Device &instance()
            {
                static Device *device = new Device();
                return *device;
            }

            // Runs `task` on the GPU thread and waits for it
            void run(const std::function<void()> &task)
            {
                std::lock_guard<std::mutex> caller(callMutex);
                std::unique_lock<std::mutex> lock(mutex);
                if (!worker.joinable())
                    worker = std::thread([this]() { loop(); });
                pending = &task;
                done = false;
                wake.notify_all();
                wake.wait(lock, [this]() { return done; });
            }

            // Both on the GPU thread
            bool initialize(std::string &error);
            // `queue`: the blocks of the image, shared with the CPU threads in hybrid mode; the blocks
            // taken by the GPU are written into `pixels` (sized by the caller)
            bool render(const SceneData &data, const Camera &camera, const RenderSettings &settings,
                BlockQueue &queue, std::vector<Math::Vector3D> &pixels, std::string &error, const Progress &progress);

            std::string renderer;

        private:
            Device() = default;

            void loop()
            {
                std::unique_lock<std::mutex> lock(mutex);
                while (true) {
                    wake.wait(lock, [this]() { return pending != nullptr; });
                    const std::function<void()> *task = pending;
                    lock.unlock();
                    (*task)();
                    lock.lock();
                    pending = nullptr;
                    done = true;
                    wake.notify_all();
                }
            }

            // The compiled shader. A single program for every scene: variants without the code of the
            // primitives a scene does not use were tried, and the driver compiled them into slower code.
            struct Program {
                bool built = false;
                GL::Uint id = 0;
                GL::Int uniforms[U_COUNT] = {};
                std::string error; // why it could not be built (then id = 0)
            };
            const Program &buildProgram();
            void upload(int binding, const void *data, std::size_t bytes);
            void lose(const std::string &why);

            std::mutex callMutex;
            std::mutex mutex;
            std::condition_variable wake;
            std::thread worker;
            const std::function<void()> *pending = nullptr;
            bool done = false;

            bool initialized = false;
            bool usable = false;
            std::string initError;
            ComputeContext context;
            Program program;
            GL::Uint buffers[BUFFER_COUNT] = {};
            long long maxBlockSize = 0;
            unsigned frame = 0;
    };

    bool Device::initialize(std::string &error)
    {
        if (initialized) {
            error = initError;
            return usable;
        }
        initialized = true;
        if (disabledByEnvironment()) {
            initError = error = "disabled by RAYTRACER_GPU=0";
            return false;
        }
        if (!context.create(initError)) {
            context.destroy();
            error = initError;
            return false;
        }
        const GLApi &gl = context.gl;
        gl.GenBuffers(BUFFER_COUNT, buffers);
        upload(9, PerlinTexture::permutationTable(), 256 * sizeof(int));
        gl.GetInteger64v(GL::MAX_SHADER_STORAGE_BLOCK_SIZE, &maxBlockSize);
        while (gl.GetError() != GL::NO_ERROR_) {
        }
        renderer = context.renderer;
        usable = true;
        return true;
    }

    // Compiled for the first frame (NVIDIA and others keep compiled shaders on the disk: the next
    // runs of the program get it at once)
    const Device::Program &Device::buildProgram()
    {
        if (program.built)
            return program;
        Program &p = program;
        p.built = true;
        const GLApi &gl = context.gl;
        std::string source = shaderSource();
        const char *text = source.c_str();
        GL::Uint shader = gl.CreateShader(GL::COMPUTE_SHADER);
        gl.ShaderSource(shader, 1, &text, nullptr);
        gl.CompileShader(shader);
        GL::Int status = 0;
        gl.GetShaderiv(shader, GL::COMPILE_STATUS, &status);
        if (!status) {
            GL::Int length = 0;
            gl.GetShaderiv(shader, GL::INFO_LOG_LENGTH, &length);
            std::string log(static_cast<std::size_t>(std::max(length, 1)), '\0');
            gl.GetShaderInfoLog(shader, length, nullptr, log.data());
            gl.DeleteShader(shader);
            p.error = "the raytracing shader does not compile on " + context.renderer + ":\n" + log;
            return p;
        }
        GL::Uint program = gl.CreateProgram();
        gl.AttachShader(program, shader);
        gl.LinkProgram(program);
        gl.DeleteShader(shader);
        gl.GetProgramiv(program, GL::LINK_STATUS, &status);
        if (!status) {
            GL::Int length = 0;
            gl.GetProgramiv(program, GL::INFO_LOG_LENGTH, &length);
            std::string log(static_cast<std::size_t>(std::max(length, 1)), '\0');
            gl.GetProgramInfoLog(program, length, nullptr, log.data());
            gl.DeleteProgram(program);
            p.error = "the raytracing shader does not link on " + context.renderer + ":\n" + log;
            return p;
        }
        p.id = program;
        for (int i = 0; i < U_COUNT; ++i)
            p.uniforms[i] = gl.GetUniformLocation(program, UNIFORMS[i]);
        return p;
    }

    void Device::lose(const std::string &why)
    {
        // The context cannot be trusted any more: every next frame goes to the CPU
        usable = false;
        initError = why;
        program = Program();
        context.destroy();
    }

    void Device::upload(int binding, const void *data, std::size_t bytes)
    {
        const GLApi &gl = context.gl;
        gl.BindBuffer(GL::SHADER_STORAGE_BUFFER, buffers[binding]);
        gl.BufferData(GL::SHADER_STORAGE_BUFFER, static_cast<GL::Sizeiptr>(bytes), data,
            data ? GL::STATIC_DRAW : GL::DYNAMIC_READ);
        gl.BindBufferBase(GL::SHADER_STORAGE_BUFFER, static_cast<GL::Uint>(binding), buffers[binding]);
    }

    bool Device::render(const SceneData &data, const Camera &camera, const RenderSettings &settings,
        BlockQueue &queue, std::vector<Math::Vector3D> &pixels, std::string &error, const Progress &progress)
    {
        if (!initialize(error))
            return false;
        const GLApi &gl = context.gl;
        const Program &compiled = buildProgram();
        if (!compiled.id) {
            error = compiled.error;
            return false;
        }
        const GL::Int *uniforms = compiled.uniforms;
        const int width = settings.width, height = settings.height;
        const std::size_t pixelBytes = static_cast<std::size_t>(width) * height * 3 * sizeof(float);
        std::size_t sizes[BUFFER_COUNT] = {data.objects.size() * 4, data.nodes.size() * 4, data.transforms.size() * 4,
            data.materials.size() * 4, data.lights.size() * 4, data.extra.size() * 4, data.texels.size() * 4,
            pixelBytes, sizeof(GL::Uint)};
        for (std::size_t bytes : sizes)
            if (maxBlockSize > 0 && static_cast<long long>(bytes) > maxBlockSize) {
                error = "scene or image too large for the GPU buffers";
                return false;
            }
        upload(0, data.objects.data(), sizes[0]);
        upload(1, data.nodes.data(), sizes[1]);
        upload(2, data.transforms.data(), sizes[2]);
        upload(3, data.materials.data(), sizes[3]);
        upload(4, data.lights.data(), sizes[4]);
        upload(5, data.extra.data(), sizes[5]);
        upload(6, data.texels.data(), sizes[6]);
        upload(7, nullptr, sizes[7]);
        if (GL::Enum e = gl.GetError(); e != GL::NO_ERROR_) {
            while (gl.GetError() != GL::NO_ERROR_) {
            }
            error = e == GL::OUT_OF_MEMORY ? "not enough GPU memory" : "OpenGL error " + std::to_string(e);
            return false;
        }

        const int blocksX = queue.blocksX, total = queue.total;
        // The camera, relative to its origin (single precision far from the world origin)
        const Math::Point3D &eye = camera.origin;
        Math::Vector3D offset = camera.screen.origin - eye;
        gl.UseProgram(compiled.id);
        gl.Uniform2i(uniforms[U_IMAGE_SIZE], width, height);
        gl.Uniform2i(uniforms[U_BLOCKS], blocksX, total);
        gl.Uniform1i(uniforms[U_BLOCK_STRIDE], queue.stride);
        gl.Uniform3f(uniforms[U_CAMERA_ORIGIN], float(eye.x), float(eye.y), float(eye.z));
        gl.Uniform3f(uniforms[U_SCREEN_OFFSET], float(offset.x), float(offset.y), float(offset.z));
        const Math::Vector3D &h = camera.screen.bottom_side, &v = camera.screen.left_side;
        gl.Uniform3f(uniforms[U_SCREEN_H], float(h.x), float(h.y), float(h.z));
        gl.Uniform3f(uniforms[U_SCREEN_V], float(v.x), float(v.y), float(v.z));
        gl.Uniform1i(uniforms[U_SAMPLES], std::max(1, settings.samplesPerAxis));
        gl.Uniform1i(uniforms[U_ADAPTIVE_DEPTH], settings.adaptive ? settings.adaptiveDepth : -1);
        gl.Uniform1f(uniforms[U_ADAPTIVE_THRESHOLD], float(settings.adaptiveThreshold));
        const Math::Vector3D &bg = data.background;
        gl.Uniform3f(uniforms[U_BACKGROUND], float(bg.x), float(bg.y), float(bg.z));
        gl.Uniform1i(uniforms[U_UNBOUNDED], data.unboundedCount);
        gl.Uniform1i(uniforms[U_NODES], data.nodeCount);
        gl.Uniform1i(uniforms[U_LIGHTS], data.lightCount);
        gl.Uniform1ui(uniforms[U_SEED], ++frame);

        // First dispatch of MIN_ITEMS pixels, the next ones sized from the measured time per pixel
        // (the pixels of a dispatch are spread over the image, so this cost hardly changes). Each
        // dispatch takes the next blocks of the queue: the CPU threads may take some in between.
        const int perBlock = BLOCK * BLOCK; // pixels outside the image are skipped by the shader
        std::vector<std::pair<int, int>> taken; // [first block, end) of each dispatch
        int count = MIN_ITEMS;
        while (!queue.stop) {
            int blocks = std::max(1, count / perBlock);
            int first = queue.next.fetch_add(blocks);
            if (first >= total)
                break;
            blocks = std::min(blocks, total - first);
            taken.emplace_back(first, first + blocks);
            int start = first * perBlock, n = blocks * perBlock;
            const GL::Uint zero = 0;
            upload(8, &zero, sizeof zero);
            auto begin = std::chrono::steady_clock::now();
            gl.Uniform1i(uniforms[U_ITEM_START], start);
            gl.Uniform1i(uniforms[U_ITEM_COUNT], n);
            gl.DispatchCompute(static_cast<GL::Uint>(GROUPS), 1, 1);
            gl.Finish();
            double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
            if (gl.GetGraphicsResetStatus && gl.GetGraphicsResetStatus() != GL::NO_RESET) {
                lose("the graphics driver reset the GPU");
                error = initError;
                return false;
            }
            if (std::getenv("RAYTRACER_GPU_DEBUG"))
                std::fprintf(stderr, "dispatch %d pixels: %.1f ms\n", n, ms);
            if (progress && !progress(std::min(1.0, static_cast<double>(queue.next) / total))) {
                error = "cancelled";
                return false;
            }
            double perItem = std::max(ms, 0.05) / n;
            count = static_cast<int>(std::clamp(TARGET_MS / perItem, double(MIN_ITEMS), n * 4.0));
        }
        gl.Barrier(GL::SHADER_STORAGE_BARRIER_BIT | GL::BUFFER_UPDATE_BARRIER_BIT);
        std::vector<float> result(static_cast<std::size_t>(width) * height * 3);
        gl.BindBuffer(GL::SHADER_STORAGE_BUFFER, buffers[7]);
        gl.GetBufferSubData(GL::SHADER_STORAGE_BUFFER, 0, static_cast<GL::Sizeiptr>(pixelBytes), result.data());
        if (GL::Enum e = gl.GetError(); e != GL::NO_ERROR_) {
            if (e == GL::CONTEXT_LOST) {
                lose("the GPU context was lost");
                error = initError;
            } else {
                error = "OpenGL error " + std::to_string(e);
            }
            return false;
        }
        for (const auto &[first, end] : taken)
            for (int index = first; index < end; ++index) {
                int bx, by;
                queue.corner(index, bx, by);
                for (int y = by; y < std::min(height, by + BLOCK); ++y)
                    for (int x = bx; x < std::min(width, bx + BLOCK); ++x) {
                        std::size_t i = static_cast<std::size_t>(y) * width + x;
                        pixels[i] = Math::Vector3D(result[i * 3], result[i * 3 + 1], result[i * 3 + 2]);
                    }
            }
        return true;
    }
}

bool Gpu::available(std::string *reason)
{
    bool ok = false;
    std::string error;
    Device &device = Device::instance();
    device.run([&]() { ok = device.initialize(error); });
    if (reason)
        *reason = error;
    return ok;
}

std::string Gpu::deviceName()
{
    return available() ? Device::instance().renderer : std::string();
}

bool Gpu::render(const Scene &scene, const Camera &camera, const RenderSettings &settings,
    std::vector<Math::Vector3D> &pixels, std::string &error, const Progress &progress)
{
    if (settings.width <= 0 || settings.height <= 0) {
        error = "empty image";
        return false;
    }
    if (!available(&error))
        return false;
    auto begin = std::chrono::steady_clock::now();
    SceneData data;
    if (!encodeScene(scene, data, error))
        return false;
    auto encoded = std::chrono::steady_clock::now();
    BlockQueue queue(settings.width, settings.height);
    pixels.assign(static_cast<std::size_t>(settings.width) * settings.height, Math::Vector3D(0, 0, 0));
    // Hybrid mode: CPU threads take blocks from the same queue as the GPU, a few at a time
    std::vector<std::thread> helpers;
    if (settings.hybrid) {
        unsigned hardware = std::thread::hardware_concurrency();
        // One core stays free for the system, one for the GPU thread (the driver waits actively)
        unsigned count = settings.hybridThreads > 0 ? static_cast<unsigned>(settings.hybridThreads)
                                                    : (hardware > 2 ? hardware - 2 : 1);
        for (unsigned t = 0; t < count; ++t)
            helpers.emplace_back([&]() {
                while (!queue.stop) {
                    int index = queue.next.fetch_add(1);
                    if (index >= queue.total)
                        break;
                    int bx, by;
                    queue.corner(index, bx, by);
                    for (int y = by; y < std::min(queue.height, by + 8) && !queue.stop; ++y)
                        for (int x = bx; x < std::min(queue.width, bx + 8); ++x)
                            pixels[static_cast<std::size_t>(y) * queue.width + x] =
                                renderPixel(scene, camera, settings, x, y);
                }
            });
    }
    bool ok = false;
    Device &device = Device::instance();
    device.run([&]() { ok = device.render(data, camera, settings, queue, pixels, error, progress); });
    if (!ok)
        queue.stop = true; // the caller renders the whole image on the CPU (or was cancelled)
    for (std::thread &helper : helpers)
        helper.join();
    if (std::getenv("RAYTRACER_GPU_DEBUG")) {
        auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
        std::fprintf(stderr, "GPU frame: %d objects, %d nodes; encoding %.1f ms, rendering %.1f ms\n",
            data.objectCount, data.nodeCount, ms(begin, encoded), ms(encoded, std::chrono::steady_clock::now()));
    }
    return ok;
}
