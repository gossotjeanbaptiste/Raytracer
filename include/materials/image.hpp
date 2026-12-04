#pragma once

#include "../utility/math/math.hpp"
#include <memory>
#include <string>
#include <vector>

namespace RayTracer {
    // RGB image loaded from a PPM file (P3 or P6). Only PPM is supported because
    // the subject does not allow image libraries.
    class Image {
        private:
            int width = 0;
            int height = 0;
            std::vector<Math::Vector3D> pixels; // 0..255 per channel

        public:
            // Throws std::runtime_error with a readable message on failure.
            static std::shared_ptr<Image> loadPPM(const std::string &path);
            // Image made by code: `pixels` row by row from the top, width * height of them.
            static std::shared_ptr<Image> fromPixels(int width, int height, std::vector<Math::Vector3D> pixels);

            int getWidth() const { return width; }
            int getHeight() const { return height; }
            const std::vector<Math::Vector3D> &getPixels() const { return pixels; }

            // Bilinear sample, u and v wrap around (tiling). v = 0 is the bottom of the image.
            Math::Vector3D sample(double u, double v) const;
    };
}
