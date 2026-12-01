#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>
#include "raytracer.hpp"

static const char *OUTPUT_FILE = "output.ppm";
static const int EXIT_ERROR = 84;

static void printUsage(std::ostream &out)
{
    out << "USAGE: ./raytracer <SCENE_FILE>\n\n"
        << "\tSCENE_FILE: scene configuration\n\n"
        << "The image is written to " << OUTPUT_FILE << " (binary PPM).\n";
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
    if (argc != 2) {
        printUsage(std::cerr);
        return EXIT_ERROR;
    }

    RayTracer::Scene scene;
    RayTracer::Camera camera;
    RayTracer::RenderSettings settings;
    if (!RayTracer::SceneParser::loadScene(argv[1], scene, camera, settings))
        return EXIT_ERROR;

    std::vector<Math::Vector3D> pixels = RayTracer::renderMultithreaded(scene, camera, settings);
    if (!writePPM(OUTPUT_FILE, pixels, settings.width, settings.height))
        return EXIT_ERROR;
    std::cout << "Image generated: " << OUTPUT_FILE << " ("
              << settings.width << "x" << settings.height << ")\n";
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
