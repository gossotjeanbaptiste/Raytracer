#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "utility/rendersettings.hpp"

// Raytracing from the editor, progressive and interruptible: on the graphics card when possible
// (RayTracer::Gpu), on `threads` CPU threads otherwise.
// The job works on its own copy of the scene (parsed from a snapshot of the text), never on
// the document being edited, and never touches OpenGL: the UI thread uploads the pixels.
namespace Editor {
    struct RenderRequest {
        std::string sceneText;
        std::string scenePath;          // for error messages and relative paths
        bool useViewCamera = false;     // false: camera of the file
        double eye[3] = {0, 0, 0};
        double right[3] = {1, 0, 0};
        double up[3] = {0, 1, 0};
        double forward[3] = {0, 0, 1};
        double fov = 60.0;
        double resolutionScale = 1.0;   // 0.25 .. 1 of the file resolution
        double time = 0.0;              // "animate:" lines are evaluated at this time (seconds)
        unsigned threads = 4;
        // Settings the render starts from: useGpu, hybrid, hybridThreads, and an antialiasing that
        // replaces the scene's (fixedAntialiasing); the scene file gives the rest
        RayTracer::RenderSettings options;
    };

    struct RenderStatus {
        bool running = false;
        bool finished = false;
        bool paused = false;
        int pass = 0;          // 1-based index of the current pass
        int passCount = 0;
        double progress = 0.0; // 0..1 over all passes
        double seconds = 0.0;
        int width = 0;
        int height = 0;
        std::string device;    // "GPU : name" or "CPU (N threads)", once the first pass started
        std::string gpuError;  // why the graphics card was not used (empty when it was, or not asked)
    };

    class ProgressiveRenderer {
        public:
            ProgressiveRenderer();
            ~ProgressiveRenderer();
            ProgressiveRenderer(const ProgressiveRenderer &) = delete;
            ProgressiveRenderer &operator=(const ProgressiveRenderer &) = delete;

            // Stops any running job, parses the scene and starts rendering in the background.
            bool start(const RenderRequest &request, std::string &error);
            // Stops and waits for the worker threads.
            void cancel();
            void setPaused(bool paused);
            // Called (from a worker thread) when new pixels are available, at most ~10 times / s.
            void setWakeCallback(std::function<void()> callback);

            RenderStatus status() const;
            // Copies the current image (RGB, top row first) if it changed since `version`.
            bool copyIfChanged(std::vector<unsigned char> &rgb, int &width, int &height, std::uint64_t &version) const;
            // Blocks until the job is finished or cancelled (tests).
            void wait();

        private:
            struct Job;
            std::shared_ptr<Job> job;
            std::thread controller;
            std::function<void()> wake;
            std::atomic<bool> paused{false};
    };
}
