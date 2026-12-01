#pragma once

namespace RayTracer {
    struct RenderSettings {
        int width = 1920;
        int height = 1080;
        int samplesPerAxis = 1; // "antialiasing: N" -> N*N samples per pixel (supersampling)
    };
}
