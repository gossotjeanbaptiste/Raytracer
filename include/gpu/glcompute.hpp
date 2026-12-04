#pragma once

// Off-screen OpenGL 4.3 context for the GPU raytracer (compute shaders), without any window
// library: WGL with a hidden window on Windows, EGL (loaded at run time) on Linux. Only the
// functions the raytracer uses are loaded. Independent of the editor's own loader (editor/gl.hpp).
#include <cstddef>
#include <cstdint>
#include <string>

#if defined(_WIN32)
    #define RAYTRACER_GLAPI __stdcall
#else
    #define RAYTRACER_GLAPI
#endif

namespace RayTracer {
    namespace Gpu {
        namespace GL {
            using Enum = unsigned int;
            using Uint = unsigned int;
            using Int = int;
            using Sizei = int;
            using Bitfield = unsigned int;
            using Char = char;
            using Sizeiptr = std::ptrdiff_t;
            using Intptr = std::ptrdiff_t;

            constexpr Enum NO_ERROR_ = 0;
            constexpr Enum VENDOR = 0x1F00;
            constexpr Enum RENDERER = 0x1F01;
            constexpr Enum VERSION = 0x1F02;
            constexpr Enum MAJOR_VERSION = 0x821B;
            constexpr Enum MINOR_VERSION = 0x821C;
            constexpr Enum COMPUTE_SHADER = 0x91B9;
            constexpr Enum COMPILE_STATUS = 0x8B81;
            constexpr Enum LINK_STATUS = 0x8B82;
            constexpr Enum INFO_LOG_LENGTH = 0x8B84;
            constexpr Enum SHADER_STORAGE_BUFFER = 0x90D2;
            constexpr Enum STATIC_DRAW = 0x88E4;
            constexpr Enum DYNAMIC_READ = 0x88E9;
            constexpr Enum SHADER_STORAGE_BARRIER_BIT = 0x00002000;
            constexpr Enum BUFFER_UPDATE_BARRIER_BIT = 0x00000200;
            constexpr Enum MAX_SHADER_STORAGE_BLOCK_SIZE = 0x90DE;
            constexpr Enum NO_RESET = 0;
            constexpr Enum OUT_OF_MEMORY = 0x0505;
            constexpr Enum CONTEXT_LOST = 0x0507;
        }

        struct GLApi {
            const unsigned char *(RAYTRACER_GLAPI *GetString)(GL::Enum) = nullptr;
            void (RAYTRACER_GLAPI *GetIntegerv)(GL::Enum, GL::Int *) = nullptr;
            void (RAYTRACER_GLAPI *GetInteger64v)(GL::Enum, long long *) = nullptr;
            GL::Enum (RAYTRACER_GLAPI *GetError)() = nullptr;
            void (RAYTRACER_GLAPI *Finish)() = nullptr;
            void (RAYTRACER_GLAPI *Flush)() = nullptr;
            GL::Uint (RAYTRACER_GLAPI *CreateShader)(GL::Enum) = nullptr;
            void (RAYTRACER_GLAPI *ShaderSource)(GL::Uint, GL::Sizei, const GL::Char *const *, const GL::Int *) = nullptr;
            void (RAYTRACER_GLAPI *CompileShader)(GL::Uint) = nullptr;
            void (RAYTRACER_GLAPI *GetShaderiv)(GL::Uint, GL::Enum, GL::Int *) = nullptr;
            void (RAYTRACER_GLAPI *GetShaderInfoLog)(GL::Uint, GL::Sizei, GL::Sizei *, GL::Char *) = nullptr;
            void (RAYTRACER_GLAPI *DeleteShader)(GL::Uint) = nullptr;
            GL::Uint (RAYTRACER_GLAPI *CreateProgram)() = nullptr;
            void (RAYTRACER_GLAPI *AttachShader)(GL::Uint, GL::Uint) = nullptr;
            void (RAYTRACER_GLAPI *LinkProgram)(GL::Uint) = nullptr;
            void (RAYTRACER_GLAPI *GetProgramiv)(GL::Uint, GL::Enum, GL::Int *) = nullptr;
            void (RAYTRACER_GLAPI *GetProgramInfoLog)(GL::Uint, GL::Sizei, GL::Sizei *, GL::Char *) = nullptr;
            void (RAYTRACER_GLAPI *DeleteProgram)(GL::Uint) = nullptr;
            void (RAYTRACER_GLAPI *UseProgram)(GL::Uint) = nullptr;
            GL::Int (RAYTRACER_GLAPI *GetUniformLocation)(GL::Uint, const GL::Char *) = nullptr;
            void (RAYTRACER_GLAPI *Uniform1i)(GL::Int, GL::Int) = nullptr;
            void (RAYTRACER_GLAPI *Uniform1ui)(GL::Int, GL::Uint) = nullptr;
            void (RAYTRACER_GLAPI *Uniform2i)(GL::Int, GL::Int, GL::Int) = nullptr;
            void (RAYTRACER_GLAPI *Uniform1f)(GL::Int, float) = nullptr;
            void (RAYTRACER_GLAPI *Uniform3f)(GL::Int, float, float, float) = nullptr;
            void (RAYTRACER_GLAPI *GenBuffers)(GL::Sizei, GL::Uint *) = nullptr;
            void (RAYTRACER_GLAPI *DeleteBuffers)(GL::Sizei, const GL::Uint *) = nullptr;
            void (RAYTRACER_GLAPI *BindBuffer)(GL::Enum, GL::Uint) = nullptr;
            void (RAYTRACER_GLAPI *BufferData)(GL::Enum, GL::Sizeiptr, const void *, GL::Enum) = nullptr;
            void (RAYTRACER_GLAPI *BindBufferBase)(GL::Enum, GL::Uint, GL::Uint) = nullptr;
            void (RAYTRACER_GLAPI *GetBufferSubData)(GL::Enum, GL::Intptr, GL::Sizeiptr, void *) = nullptr;
            void (RAYTRACER_GLAPI *DispatchCompute)(GL::Uint, GL::Uint, GL::Uint) = nullptr;
            void (RAYTRACER_GLAPI *Barrier)(GL::Bitfield) = nullptr; // glMemoryBarrier (a macro of windows.h)
            // Optional (robustness): tells whether the driver reset the GPU (watchdog)
            GL::Enum (RAYTRACER_GLAPI *GetGraphicsResetStatus)() = nullptr;
        };

        // The context is current on the thread that created it, until destroy().
        class ComputeContext {
            public:
                ComputeContext() = default;
                ~ComputeContext();
                ComputeContext(const ComputeContext &) = delete;
                ComputeContext &operator=(const ComputeContext &) = delete;

                // False + `error` if no hardware OpenGL 4.3 is available (software renderers are refused:
                // the CPU raytracer is faster than a GPU emulated by the CPU).
                bool create(std::string &error);
                void destroy();

                GLApi gl;
                std::string renderer; // name of the graphics card

            private:
                struct Platform;
                Platform *platform = nullptr;
        };
    }
}
