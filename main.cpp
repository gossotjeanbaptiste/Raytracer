#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>
#include <sstream>
#include "raytracer.hpp"
#include "network/cluster.hpp"

static const char *OUTPUT_FILE = "output.ppm";
static const int EXIT_ERROR = 84;

static void printUsage(std::ostream &out)
{
    out << "USAGE: ./raytracer <SCENE_FILE> [--time SECONDS | --animate [DIRECTORY]]\n\n"
        << "\tSCENE_FILE: scene configuration\n\n"
        << "The image is written to " << OUTPUT_FILE << " (binary PPM).\n\n"
        << "Animation (see 'animate:' and 'animation:' in the scene file):\n"
        << "\t--time SECONDS     renders the scene at this time\n"
        << "\t--animate [DIR]    renders every frame of the animation into DIR (default: frames/)\n\n"
        << "Cluster worker mode (see 'cluster:' in the scene file):\n"
        << "\t./raytracer --worker PORT\n";
}

static unsigned char toByte(double value)
{
    return static_cast<unsigned char>(std::clamp(std::lround(value), 0L, 255L));
}

static bool writePPM(const std::string &filename, const std::vector<Math::Vector3D> &pixels,
    int width, int height)
{
    std::ofstream file(filename, std::ios::binary);
    if (!file.is_open()) {
        std::cerr << "Error: could not open '" << filename << "' for writing\n";
        return false;
    }
    file << "P6\n" << width << " " << height << "\n255\n";
    std::vector<unsigned char> bytes;
    bytes.reserve(pixels.size() * 3);
    for (const Math::Vector3D &color : pixels) {
        bytes.push_back(toByte(color.x));
        bytes.push_back(toByte(color.y));
        bytes.push_back(toByte(color.z));
    }
    file.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!file) {
        std::cerr << "Error: failed to write '" << filename << "'\n";
        return false;
    }
    return true;
}

static bool parseTime(const char *text, double &value)
{
    char *end = nullptr;
    value = std::strtod(text, &end);
    return end != text && *end == '\0' && std::isfinite(value) && value >= 0.0;
}

// Loads the scene at `time` and renders it (locally when animating: cluster workers
// would read the scene at time 0).
static bool renderAt(const char *path, double time, bool allowCluster, std::vector<Math::Vector3D> &pixels,
    RayTracer::RenderSettings &settings)
{
    RayTracer::Scene scene;
    RayTracer::Camera camera;
    // Debug switch used to measure the speed-up of the space partitioning.
    const char *noBVH = std::getenv("RAYTRACER_NO_BVH");
    settings.useBVH = !(noBVH && std::strcmp(noBVH, "1") == 0);
    settings.time = time;
    settings.ignoreCluster = !allowCluster;
    if (!RayTracer::SceneParser::loadScene(path, scene, camera, settings))
        return false;
    if (settings.workers.empty()) {
        pixels = RayTracer::renderMultithreaded(scene, camera, settings);
    } else {
        std::ifstream file(path);
        std::stringstream text;
        text << file.rdbuf();
        pixels = RayTracer::Cluster::render(scene, camera, settings, text.str(), path);
    }
    return true;
}

// Every frame of the animation: DIR/frame_0000.ppm, frame_0001.ppm ...
static int renderAnimation(const char *path, const std::string &directory)
{
    RayTracer::RenderSettings probe;
    {
        RayTracer::Scene scene;
        RayTracer::Camera camera;
        probe.ignoreCluster = true;
        if (!RayTracer::SceneParser::loadScene(path, scene, camera, probe))
            return EXIT_ERROR;
    }
    if (!probe.animationDefined)
        std::cerr << "Warning: no 'animation: DURATION FPS' line, using " << probe.animationDuration << " s at "
                  << probe.animationFps << " fps\n";
    int frames = std::max(1, static_cast<int>(std::lround(probe.animationDuration * probe.animationFps)));
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    if (ec) {
        std::cerr << "Error: could not create '" << directory << "': " << ec.message() << "\n";
        return EXIT_ERROR;
    }
    auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < frames; ++i) {
        RayTracer::RenderSettings settings;
        std::vector<Math::Vector3D> pixels;
        if (!renderAt(path, i / probe.animationFps, false, pixels, settings))
            return EXIT_ERROR;
        std::ostringstream name;
        name << "frame_" << std::setw(4) << std::setfill('0') << i << ".ppm";
        std::string file = (std::filesystem::path(directory) / name.str()).string();
        if (!writePPM(file, pixels, settings.width, settings.height))
            return EXIT_ERROR;
        std::cout << "\rFrame " << (i + 1) << " / " << frames << std::flush;
    }
    double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::cout << "\n" << frames << " frames written to " << directory << "/ in " << seconds << " s\n"
              << "Video: ffmpeg -framerate " << probe.animationFps << " -i " << directory
              << "/frame_%04d.ppm -c:v libx264 -pix_fmt yuv420p animation.mp4\n";
    return 0;
}

static int run(int argc, char **argv)
{
    if (argc == 2 && (std::strcmp(argv[1], "--help") == 0 || std::strcmp(argv[1], "-h") == 0)) {
        printUsage(std::cout);
        return 0;
    }
    if (argc == 3 && std::strcmp(argv[1], "--worker") == 0) {
        char *end = nullptr;
        long port = std::strtol(argv[2], &end, 10);
        if (end == argv[2] || *end != '\0' || port < 1 || port > 65535) {
            std::cerr << "Error: invalid port '" << argv[2] << "'\n";
            return EXIT_ERROR;
        }
        return RayTracer::Cluster::runWorker(static_cast<int>(port));
    }
    double time = 0.0;
    if (argc == 4 && std::strcmp(argv[2], "--time") == 0) {
        if (!parseTime(argv[3], time)) {
            std::cerr << "Error: invalid time '" << argv[3] << "' (seconds, >= 0)\n";
            return EXIT_ERROR;
        }
    } else if ((argc == 3 || argc == 4) && std::strcmp(argv[2], "--animate") == 0) {
        return renderAnimation(argv[1], argc == 4 ? argv[3] : "frames");
    } else if (argc != 2) {
        printUsage(std::cerr);
        return EXIT_ERROR;
    }

    auto start = std::chrono::steady_clock::now();
    RayTracer::RenderSettings settings;
    std::vector<Math::Vector3D> pixels;
    if (!renderAt(argv[1], time, time == 0.0, pixels, settings))
        return EXIT_ERROR;
    double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    if (!writePPM(OUTPUT_FILE, pixels, settings.width, settings.height))
        return EXIT_ERROR;
    std::cout << "Image generated: " << OUTPUT_FILE << " ("
              << settings.width << "x" << settings.height << ") in " << seconds << " s\n";
    return 0;
}

int main(int argc, char **argv)
{
    try {
        return run(argc, argv);
    } catch (const std::exception &e) {
        std::cerr << "Error: " << e.what() << "\n";
    } catch (...) {
        std::cerr << "Error: unknown failure\n";
    }
    return EXIT_ERROR;
}
