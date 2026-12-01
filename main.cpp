#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <exception>
#include <fstream>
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
    out << "USAGE: ./raytracer <SCENE_FILE>\n\n"
        << "\tSCENE_FILE: scene configuration\n\n"
        << "The image is written to " << OUTPUT_FILE << " (binary PPM).\n\n"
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
    if (argc != 2) {
        printUsage(std::cerr);
        return EXIT_ERROR;
    }

    RayTracer::Scene scene;
    RayTracer::Camera camera;
    RayTracer::RenderSettings settings;
    // Debug switch used to measure the speed-up of the space partitioning.
    const char *noBVH = std::getenv("RAYTRACER_NO_BVH");
    settings.useBVH = !(noBVH && std::strcmp(noBVH, "1") == 0);
    if (!RayTracer::SceneParser::loadScene(argv[1], scene, camera, settings))
        return EXIT_ERROR;

    auto start = std::chrono::steady_clock::now();
    std::vector<Math::Vector3D> pixels;
    if (settings.workers.empty()) {
        pixels = RayTracer::renderMultithreaded(scene, camera, settings);
    } else {
        std::ifstream file(argv[1]);
        std::stringstream text;
        text << file.rdbuf();
        pixels = RayTracer::Cluster::render(scene, camera, settings, text.str(), argv[1]);
    }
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
