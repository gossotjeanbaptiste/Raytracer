#pragma once

#include <functional>
#include <string>
#include "multithreading.hpp"

namespace RayTracer {
    // Video export: every frame of the animation of a scene ("animation: DURATION FPS") is
    // rendered and sent to ffmpeg through a pipe (no image files on the disk). The format comes
    // from the extension of the output file:
    //   .mp4  H.264, high quality (crf 16), plays everywhere and imports in any video editor
    //   .gif  animated GIF looping forever, palette computed from the whole animation
    // ffmpeg is taken from the RAYTRACER_FFMPEG environment variable if set, otherwise from the PATH.
    namespace Video {
        // ".mp4" or ".gif" (any case); false + `error` for anything else.
        bool supportedFile(const std::string &file, std::string &error);

        // False + `error` (with how to install it) if ffmpeg cannot be run.
        bool ffmpegAvailable(std::string &error);

        // Called after each frame with (frames done, total frames); return false to cancel.
        using Progress = std::function<bool(int, int)>;

        // `text` is the scene and `path` its file name (relative paths of textures, .obj, include:).
        // `options` gives how each frame is rendered (RayTracer::render): useGpu, hybrid,
        // hybridThreads, and an antialiasing that replaces the scene's (fixedAntialiasing).
        // `report` tells which processor rendered the last frame.
        // Returns false + `error` on failure or when cancelled (the partial file is removed).
        bool exportAnimation(const std::string &text, const std::string &path, const std::string &file,
            const Progress &progress, std::string &error, const RenderSettings &options = RenderSettings(),
            RenderReport *report = nullptr);
    }
}
