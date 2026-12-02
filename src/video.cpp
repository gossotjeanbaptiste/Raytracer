#include "utility/video.hpp"
#include "raytracer.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <vector>
#ifdef _WIN32
    #define popen _popen
    #define pclose _pclose
#else
    #include <csignal>
    #include <sys/wait.h>
#endif

using namespace RayTracer;

namespace {
    std::string lowerExtension(const std::string &file)
    {
        std::string ext = std::filesystem::u8path(file).extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        return ext;
    }

    std::string ffmpegProgram()
    {
        const char *custom = std::getenv("RAYTRACER_FFMPEG");
        return custom && *custom ? custom : "ffmpeg";
    }

    std::string quoted(const std::string &s)
    {
        return "\"" + s + "\"";
    }

    // cmd.exe drops the first and last quote of a command that starts with one: wrap it again
    std::string shellCommand(const std::string &command)
    {
#ifdef _WIN32
        return "\"" + command + "\"";
#else
        return command;
#endif
    }

    int exitCode(int status)
    {
#ifdef _WIN32
        return status;
#else
        return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
    }

    // Encoder settings after the raw input
    std::string encoderArguments(const std::string &ext)
    {
        if (ext == ".gif") // one palette for the whole animation, then dithering with it
            return "-vf \"split[a][b];[a]palettegen=stats_mode=diff[p];[b][p]paletteuse=dither=sierra2_4a\" -loop 0";
        // H.264 needs even sizes: one black line / column is added when needed
        return "-vf \"pad=ceil(iw/2)*2:ceil(ih/2)*2\" -c:v libx264 -preset slow -crf 16 -pix_fmt yuv420p "
               "-movflags +faststart";
    }

    bool renderFrame(const std::string &text, const std::string &path, double time, std::vector<unsigned char> &rgb,
        RenderSettings &settings)
    {
        Scene scene;
        Camera camera;
        settings.time = time;
        settings.ignoreCluster = true; // workers would read the scene at time 0
        if (!SceneParser::loadSceneFromString(text, path, scene, camera, settings))
            return false;
        std::vector<Math::Vector3D> pixels = renderMultithreaded(scene, camera, settings);
        rgb.resize(pixels.size() * 3);
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            const double c[3] = {pixels[i].x, pixels[i].y, pixels[i].z};
            for (int k = 0; k < 3; ++k)
                rgb[i * 3 + std::size_t(k)] = static_cast<unsigned char>(std::clamp(std::lround(c[k]), 0L, 255L));
        }
        return true;
    }
}

bool Video::supportedFile(const std::string &file, std::string &error)
{
    std::string ext = lowerExtension(file);
    if (ext == ".mp4" || ext == ".gif")
        return true;
    error = "unsupported video format '" + ext + "' for '" + file + "' (use .mp4 or .gif)";
    return false;
}

bool Video::ffmpegAvailable(std::string &error)
{
    std::string command = quoted(ffmpegProgram()) + " -hide_banner -version";
#ifdef _WIN32
    command += " 2>NUL";
#else
    command += " 2>/dev/null";
#endif
    FILE *pipe = popen(shellCommand(command).c_str(), "r");
    std::string out;
    if (pipe) {
        char buffer[256];
        while (std::fgets(buffer, sizeof(buffer), pipe))
            out += buffer;
        if (exitCode(pclose(pipe)) == 0 && out.rfind("ffmpeg version", 0) == 0)
            return true;
    }
    error = "ffmpeg cannot be run ('" + ffmpegProgram() + "'): install it (Windows: winget install Gyan.FFmpeg, "
            "Linux: sudo apt install ffmpeg) or set RAYTRACER_FFMPEG to its path";
    return false;
}

bool Video::exportAnimation(const std::string &text, const std::string &path, const std::string &file,
    const Progress &progress, std::string &error)
{
    if (!supportedFile(file, error) || !ffmpegAvailable(error))
        return false;
    RenderSettings first;
    std::vector<unsigned char> rgb;
    if (!renderFrame(text, path, 0.0, rgb, first)) {
        error = "invalid scene (see the messages above)";
        return false;
    }
    const double fps = first.animationFps;
    const int frames = std::max(1, static_cast<int>(std::lround(first.animationDuration * fps)));

    std::ostringstream command;
    command << quoted(ffmpegProgram()) << " -hide_banner -loglevel error -y -f rawvideo -pix_fmt rgb24 -s "
            << first.width << "x" << first.height << " -framerate " << fps << " -i - "
            << encoderArguments(lowerExtension(file)) << " " << quoted(file);
#ifndef _WIN32
    std::signal(SIGPIPE, SIG_IGN); // ffmpeg stopping must not kill the program
#endif
#ifdef _WIN32
    const char *mode = "wb"; // binary: no newline translation of the pixels
#else
    const char *mode = "w";
#endif
    FILE *pipe = popen(shellCommand(command.str()).c_str(), mode);
    if (!pipe) {
        error = "could not start ffmpeg";
        return false;
    }
    bool ok = true;
    for (int i = 0; i < frames && ok; ++i) {
        if (i > 0) {
            RenderSettings settings;
            if (!renderFrame(text, path, i / fps, rgb, settings)) {
                error = "invalid scene at t = " + std::to_string(i / fps) + " s";
                ok = false;
                break;
            }
        }
        if (std::fwrite(rgb.data(), 1, rgb.size(), pipe) != rgb.size()) {
            error = "ffmpeg stopped while receiving the frames (see its message above)";
            ok = false;
        } else if (progress && !progress(i + 1, frames)) {
            error = "cancelled";
            ok = false;
        }
    }
    int status = pclose(pipe);
    if (ok && exitCode(status) != 0) {
        error = "ffmpeg failed (exit code " + std::to_string(exitCode(status)) + ")";
        ok = false;
    }
    if (!ok) {
        std::error_code ec;
        std::filesystem::remove(std::filesystem::u8path(file), ec);
    }
    return ok;
}
