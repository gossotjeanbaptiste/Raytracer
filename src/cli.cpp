// Rendering without a window: ./raytracer SCENE --output [FILE], --time, --animate, --video, --worker.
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
#include "cli.hpp"
#include "raytracer.hpp"
#include "utility/video.hpp"
#ifdef RAYTRACER_HAS_CLUSTER
    #include "network/cluster.hpp"
#endif

static const char *OUTPUT_FILE = "output.ppm";
static const int EXIT_ERROR = 84;

// --cpu, --hybrid and --antialiasing: the settings every render starts from
static RayTracer::RenderSettings options;

void printCliUsage(std::ostream &out)
{
    out << "Rendering without a window:\n"
        << "\t./raytracer SCENE_FILE --output [FILE.ppm] [--time SECONDS]\n"
        << "\t\twrites the image (binary PPM, default: " << OUTPUT_FILE << "), at this time of the animation\n"
        << "\t./raytracer SCENE_FILE --animate [DIRECTORY]\n"
        << "\t\twrites every frame of the animation (default: frames/)\n"
        << "\t./raytracer SCENE_FILE --video FILE.mp4|FILE.gif\n"
        << "\t\twrites the animation as a video (MP4) or an animated GIF, with ffmpeg\n"
        << "\t./raytracer --worker PORT\n"
        << "\t\tcluster worker (see 'cluster:' in the scene file)\n"
        << "\tOptions of every render:\n"
        << "\t\t--cpu            on the processor only (the graphics card is used when there is one)\n"
        << "\t\t--hybrid         on the graphics card and the processor at the same time\n"
        << "\t\t--antialiasing N | --antialiasing adaptive DEPTH THRESHOLD\n"
        << "\t\t                 replaces the 'antialiasing:' line of the scene\n";
}

bool isCliRequest(int argc, char **argv)
{
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--output" || a == "-o" || a == "--animate" || a == "--video" || a == "--worker")
            return true;
    }
    return false;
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
    std::vector<unsigned char> bytes = RayTracer::toRGB(pixels);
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

// "GPU: name" or "CPU (N threads)", and why not the GPU when it was not disabled
static std::string describe(const RayTracer::RenderReport &report)
{
    if (report.gpu)
        return "GPU: " + report.device;
    if (report.gpuError.empty() || report.gpuError == "disabled")
        return report.device;
    return report.device + ", GPU not used: " + report.gpuError;
}

// Loads the scene at `time` and renders it (locally when animating: cluster workers
// would read the scene at time 0).
static bool renderAt(const char *path, double time, bool allowCluster, std::vector<Math::Vector3D> &pixels,
    RayTracer::RenderSettings &settings, RayTracer::RenderReport &report)
{
    RayTracer::Scene scene;
    RayTracer::Camera camera;
    settings = options;
    // Debug switch used to measure the speed-up of the space partitioning.
    const char *noBVH = std::getenv("RAYTRACER_NO_BVH");
    settings.useBVH = !(noBVH && std::strcmp(noBVH, "1") == 0);
    settings.time = time;
    settings.ignoreCluster = !allowCluster;
    if (!RayTracer::SceneParser::loadScene(path, scene, camera, settings))
        return false;
#ifdef RAYTRACER_HAS_CLUSTER
    if (!settings.workers.empty()) {
        std::ifstream file(path);
        std::stringstream text;
        text << file.rdbuf();
        // The workers read the scene text themselves: its last antialiasing line wins
        if (settings.fixedAntialiasing)
            text << "\nantialiasing: " << RayTracer::SceneParser::antialiasingArgs(settings) << "\n";
        pixels = RayTracer::Cluster::render(scene, camera, settings, text.str(), path);
        report.device = "cluster";
        return true;
    }
#endif
    pixels = RayTracer::render(scene, camera, settings, &report);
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
    RayTracer::RenderReport report;
    for (int i = 0; i < frames; ++i) {
        RayTracer::RenderSettings settings;
        std::vector<Math::Vector3D> pixels;
        if (!renderAt(path, i / probe.animationFps, false, pixels, settings, report))
            return EXIT_ERROR;
        std::ostringstream name;
        name << "frame_" << std::setw(4) << std::setfill('0') << i << ".ppm";
        std::string file = (std::filesystem::path(directory) / name.str()).string();
        if (!writePPM(file, pixels, settings.width, settings.height))
            return EXIT_ERROR;
        std::cout << "\rFrame " << (i + 1) << " / " << frames << std::flush;
    }
    double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::cout << "\n" << frames << " frames written to " << directory << "/ in " << seconds << " s ("
              << describe(report) << ")\n"
              << "Video directly (MP4 or GIF): ./raytracer " << path << " --video animation.mp4\n";
    return 0;
}

// The whole animation encoded by ffmpeg into FILE (.mp4 / .gif)
static int renderVideo(const char *path, const std::string &file)
{
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        std::cerr << "Error: could not open '" << path << "'\n";
        return EXIT_ERROR;
    }
    std::stringstream text;
    text << in.rdbuf();
    auto start = std::chrono::steady_clock::now();
    int total = 0;
    std::string error;
    RayTracer::RenderReport report;
    bool ok = RayTracer::Video::exportAnimation(text.str(), path, file, [&total](int done, int frames) {
        total = frames;
        std::cout << "\rFrame " << done << " / " << frames << std::flush;
        return true;
    }, error, options, &report);
    if (!ok) {
        std::cerr << (total > 0 ? "\n" : "") << "Error: " << error << "\n";
        return EXIT_ERROR;
    }
    double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::cout << "\n" << total << " frames written to " << file << " in " << seconds << " s (" << describe(report)
              << ")\n";
    return 0;
}

static bool isOption(const char *arg)
{
    return arg[0] == '-' && arg[1] != '\0';
}

static int runWorker(const char *text)
{
    char *end = nullptr;
    long port = std::strtol(text, &end, 10);
    if (end == text || *end != '\0' || port < 1 || port > 65535) {
        std::cerr << "Error: invalid port '" << text << "'\n";
        return EXIT_ERROR;
    }
#ifdef RAYTRACER_HAS_CLUSTER
    return RayTracer::Cluster::runWorker(static_cast<int>(port));
#else
    std::cerr << "Error: the cluster mode is not available on this system\n";
    return EXIT_ERROR;
#endif
}

// The value of --output / --animate is optional: "--output scene.cfg" keeps the default name
static bool takesValue(int i, int argc, char **argv)
{
    return i + 1 < argc && !isOption(argv[i + 1]) && std::filesystem::path(argv[i + 1]).extension() != ".cfg";
}

static int run(int argc, char **argv)
{
    std::string scene, output, animateDir, video;
    bool animate = false, hasTime = false;
    double time = 0.0;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--worker") {
            if (argc != 3 || i + 1 >= argc) {
                printCliUsage(std::cerr);
                return EXIT_ERROR;
            }
            return runWorker(argv[i + 1]);
        } else if (a == "--cpu") {
            options.useGpu = false;
        } else if (a == "--hybrid") {
            options.hybrid = true;
        } else if (a == "--antialiasing" && i + 1 < argc) {
            std::vector<std::string> args = {argv[++i]};
            if (args[0] == "adaptive")
                for (int k = 0; k < 2 && i + 1 < argc; ++k)
                    args.push_back(argv[++i]);
            std::string error;
            if (!RayTracer::SceneParser::parseAntialiasingArgs(args, options, error)) {
                std::cerr << "Error: --antialiasing: " << error << "\n";
                return EXIT_ERROR;
            }
            options.fixedAntialiasing = true;
        } else if (a == "--output" || a == "-o") {
            output = takesValue(i, argc, argv) ? argv[++i] : OUTPUT_FILE;
        } else if (a == "--animate") {
            animate = true;
            animateDir = takesValue(i, argc, argv) ? argv[++i] : "frames";
        } else if (a == "--video" && i + 1 < argc && !isOption(argv[i + 1])) {
            video = argv[++i];
        } else if (a == "--time" && i + 1 < argc) {
            hasTime = true;
            if (!parseTime(argv[++i], time)) {
                std::cerr << "Error: invalid time '" << argv[i] << "' (seconds, >= 0)\n";
                return EXIT_ERROR;
            }
        } else if (!isOption(argv[i]) && scene.empty()) {
            scene = a;
        } else {
            std::cerr << "Error: unexpected argument '" << a << "'\n\n";
            printCliUsage(std::cerr);
            return EXIT_ERROR;
        }
    }
    int modes = int(animate) + int(!video.empty()) + int(!output.empty());
    if (scene.empty() || modes > 1 || ((animate || !video.empty()) && hasTime)) {
        printCliUsage(std::cerr);
        return EXIT_ERROR;
    }
    if (animate)
        return renderAnimation(scene.c_str(), animateDir);
    if (!video.empty())
        return renderVideo(scene.c_str(), video);
    if (output.empty())
        output = OUTPUT_FILE;

    auto start = std::chrono::steady_clock::now();
    RayTracer::RenderSettings settings;
    std::vector<Math::Vector3D> pixels;
    RayTracer::RenderReport report;
    if (!renderAt(scene.c_str(), time, time == 0.0, pixels, settings, report))
        return EXIT_ERROR;
    double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    if (!writePPM(output, pixels, settings.width, settings.height))
        return EXIT_ERROR;
    std::cout << "Image generated: " << output << " ("
              << settings.width << "x" << settings.height << ") in " << seconds << " s (" << describe(report) << ")\n";
    return 0;
}

int runCli(int argc, char **argv)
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
