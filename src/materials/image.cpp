#include "materials/image.hpp"
#include <cmath>
#include <fstream>
#include <stdexcept>

using namespace RayTracer;

static void skipBlanksAndComments(std::istream &in)
{
    while (in) {
        int c = in.peek();
        if (c == '#') {
            std::string dummy;
            std::getline(in, dummy);
        } else if (c == ' ' || c == '\n' || c == '\r' || c == '\t') {
            in.get();
        } else {
            break;
        }
    }
}

static int readHeaderInt(std::istream &in, const std::string &path)
{
    skipBlanksAndComments(in);
    int value = -1;
    if (!(in >> value) || value <= 0)
        throw std::runtime_error("invalid PPM header in '" + path + "'");
    return value;
}

std::shared_ptr<Image> Image::loadPPM(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open())
        throw std::runtime_error("could not open image '" + path + "'");
    std::string magic;
    in >> magic;
    if (magic != "P3" && magic != "P6")
        throw std::runtime_error("'" + path + "' is not a PPM image (P3 or P6 expected)");

    auto img = std::make_shared<Image>();
    img->width = readHeaderInt(in, path);
    img->height = readHeaderInt(in, path);
    int maxValue = readHeaderInt(in, path);
    if (maxValue > 255 || img->width > 16384 || img->height > 16384)
        throw std::runtime_error("unsupported PPM image '" + path + "' (max 255, 16384x16384)");
    double scale = 255.0 / maxValue;
    std::size_t count = static_cast<std::size_t>(img->width) * img->height;
    img->pixels.resize(count);

    if (magic == "P6") {
        in.get(); // single whitespace after the header
        std::vector<unsigned char> bytes(count * 3);
        in.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (in.gcount() != static_cast<std::streamsize>(bytes.size()))
            throw std::runtime_error("truncated PPM image '" + path + "'");
        for (std::size_t i = 0; i < count; ++i)
            img->pixels[i] = Math::Vector3D(bytes[i * 3], bytes[i * 3 + 1], bytes[i * 3 + 2]) * scale;
    } else {
        for (std::size_t i = 0; i < count; ++i) {
            int r, g, b;
            if (!(in >> r >> g >> b))
                throw std::runtime_error("truncated PPM image '" + path + "'");
            img->pixels[i] = Math::Vector3D(r, g, b) * scale;
        }
    }
    return img;
}

std::shared_ptr<Image> Image::fromPixels(int width, int height, std::vector<Math::Vector3D> pixels)
{
    auto img = std::make_shared<Image>();
    img->width = width;
    img->height = height;
    img->pixels = std::move(pixels);
    return img;
}

Math::Vector3D Image::sample(double u, double v) const
{
    u -= std::floor(u);
    v -= std::floor(v);
    double x = u * width - 0.5;
    double y = (1.0 - v) * height - 0.5;
    int x0 = static_cast<int>(std::floor(x));
    int y0 = static_cast<int>(std::floor(y));
    double fx = x - x0;
    double fy = y - y0;
    auto at = [this](int px, int py) {
        px = ((px % width) + width) % width;
        py = ((py % height) + height) % height;
        return pixels[static_cast<std::size_t>(py) * width + px];
    };
    Math::Vector3D top = at(x0, y0) * (1.0 - fx) + at(x0 + 1, y0) * fx;
    Math::Vector3D bottom = at(x0, y0 + 1) * (1.0 - fx) + at(x0 + 1, y0 + 1) * fx;
    return top * (1.0 - fy) + bottom * fy;
}
