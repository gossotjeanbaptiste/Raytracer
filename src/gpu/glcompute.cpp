#include "gpu/glcompute.hpp"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <type_traits>
#include <vector>

#if defined(_WIN32)
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <windows.h>
#else
    #include <cstdlib>
    #include <dlfcn.h>
#endif

using namespace RayTracer::Gpu;

namespace {
    // Software implementations of OpenGL: slower than the CPU raytracer itself
    bool isSoftwareRenderer(std::string name)
    {
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        for (const char *soft : {"llvmpipe", "softpipe", "swiftshader", "gdi generic", "microsoft basic render", "swrast"})
            if (name.find(soft) != std::string::npos)
                return true;
        return false;
    }

    template <typename Loader>
    bool loadFunctions(GLApi &gl, Loader load, std::string &missing)
    {
        bool ok = true;
        auto get = [&](auto &fn, const char *name, bool required = true) {
            fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(load(name));
            if (!fn && required) {
                ok = false;
                missing += std::string(missing.empty() ? "" : ", ") + name;
            }
        };
        get(gl.GetString, "glGetString");
        get(gl.GetIntegerv, "glGetIntegerv");
        get(gl.GetInteger64v, "glGetInteger64v");
        get(gl.GetError, "glGetError");
        get(gl.Finish, "glFinish");
        get(gl.Flush, "glFlush");
        get(gl.CreateShader, "glCreateShader");
        get(gl.ShaderSource, "glShaderSource");
        get(gl.CompileShader, "glCompileShader");
        get(gl.GetShaderiv, "glGetShaderiv");
        get(gl.GetShaderInfoLog, "glGetShaderInfoLog");
        get(gl.DeleteShader, "glDeleteShader");
        get(gl.CreateProgram, "glCreateProgram");
        get(gl.AttachShader, "glAttachShader");
        get(gl.LinkProgram, "glLinkProgram");
        get(gl.GetProgramiv, "glGetProgramiv");
        get(gl.GetProgramInfoLog, "glGetProgramInfoLog");
        get(gl.DeleteProgram, "glDeleteProgram");
        get(gl.UseProgram, "glUseProgram");
        get(gl.GetUniformLocation, "glGetUniformLocation");
        get(gl.Uniform1i, "glUniform1i");
        get(gl.Uniform1ui, "glUniform1ui");
        get(gl.Uniform2i, "glUniform2i");
        get(gl.Uniform1f, "glUniform1f");
        get(gl.Uniform3f, "glUniform3f");
        get(gl.GenBuffers, "glGenBuffers");
        get(gl.DeleteBuffers, "glDeleteBuffers");
        get(gl.BindBuffer, "glBindBuffer");
        get(gl.BufferData, "glBufferData");
        get(gl.BindBufferBase, "glBindBufferBase");
        get(gl.GetBufferSubData, "glGetBufferSubData");
        get(gl.DispatchCompute, "glDispatchCompute");
        get(gl.Barrier, "glMemoryBarrier");
        get(gl.GetGraphicsResetStatus, "glGetGraphicsResetStatus", false);
        if (!gl.GetGraphicsResetStatus)
            get(gl.GetGraphicsResetStatus, "glGetGraphicsResetStatusARB", false);
        return ok;
    }

    // Version and renderer checks shared by both platforms
    bool checkContext(GLApi &gl, std::string &renderer, std::string &error)
    {
        GL::Int major = 0, minor = 0;
        gl.GetIntegerv(GL::MAJOR_VERSION, &major);
        gl.GetIntegerv(GL::MINOR_VERSION, &minor);
        const unsigned char *name = gl.GetString(GL::RENDERER);
        renderer = name ? reinterpret_cast<const char *>(name) : "unknown";
        // "NVIDIA GeForce RTX 4060/PCIe/SSE2": the bus and the instruction set say nothing to the user
        renderer = renderer.substr(0, renderer.find('/'));
        if (major < 4 || (major == 4 && minor < 3)) {
            error = "OpenGL 4.3 is needed for compute shaders (" + renderer + " has " + std::to_string(major) + "."
                + std::to_string(minor) + ")";
            return false;
        }
        if (isSoftwareRenderer(renderer)) {
            error = "no graphics card, only a software renderer (" + renderer + ")";
            return false;
        }
        return true;
    }
}

#if defined(_WIN32)

// ---------------- Windows: WGL on a hidden window ----------------

struct ComputeContext::Platform {
    HWND window = nullptr;
    HDC dc = nullptr;
    HGLRC context = nullptr;
    HMODULE opengl = nullptr;
};

namespace {
    using CreateContextAttribs = HGLRC(WINAPI *)(HDC, HGLRC, const int *);
    using GetExtensionsString = const char *(WINAPI *)(HDC);

    const int WGL_CONTEXT_MAJOR_VERSION_ARB = 0x2091;
    const int WGL_CONTEXT_MINOR_VERSION_ARB = 0x2092;
    const int WGL_CONTEXT_FLAGS_ARB = 0x2094;
    const int WGL_CONTEXT_PROFILE_MASK_ARB = 0x9126;
    const int WGL_CONTEXT_CORE_PROFILE_BIT_ARB = 0x0001;
    const int WGL_CONTEXT_ROBUST_ACCESS_BIT_ARB = 0x0004;
    const int WGL_CONTEXT_RESET_NOTIFICATION_STRATEGY_ARB = 0x8256;
    const int WGL_LOSE_CONTEXT_ON_RESET_ARB = 0x8252;
    const wchar_t *WINDOW_CLASS = L"RaytracerGpuContext";
}

bool ComputeContext::create(std::string &error)
{
    destroy();
    platform = new Platform();
    Platform &p = *platform;
    HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSW wc = {};
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = instance;
    wc.lpszClassName = WINDOW_CLASS;
    if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        error = "could not register the window class of the GPU context";
        return false;
    }
    // Never shown: only gives a device context to OpenGL
    p.window = CreateWindowExW(0, WINDOW_CLASS, L"Raytracer GPU", WS_OVERLAPPEDWINDOW, 0, 0, 16, 16, nullptr, nullptr,
        instance, nullptr);
    if (!p.window || !(p.dc = GetDC(p.window))) {
        error = "could not create the hidden window of the GPU context";
        return false;
    }
    PIXELFORMATDESCRIPTOR pfd = {};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.iLayerType = PFD_MAIN_PLANE;
    int format = ChoosePixelFormat(p.dc, &pfd);
    if (format == 0 || !SetPixelFormat(p.dc, format, &pfd)) {
        error = "no OpenGL pixel format";
        return false;
    }
    HGLRC legacy = wglCreateContext(p.dc);
    if (!legacy || !wglMakeCurrent(p.dc, legacy)) {
        if (legacy)
            wglDeleteContext(legacy);
        error = "could not create an OpenGL context";
        return false;
    }
    // A 4.3 core context, robust if possible: a GPU reset (watchdog) is then reported, not fatal
    auto createAttribs = reinterpret_cast<CreateContextAttribs>(wglGetProcAddress("wglCreateContextAttribsARB"));
    auto extensions = reinterpret_cast<GetExtensionsString>(wglGetProcAddress("wglGetExtensionsStringARB"));
    bool robust = extensions && std::strstr(extensions(p.dc), "WGL_ARB_create_context_robustness") != nullptr;
    HGLRC modern = nullptr;
    if (createAttribs) {
        for (int attempt = robust ? 0 : 1; attempt < 2 && !modern; ++attempt) {
            std::vector<int> attribs = {WGL_CONTEXT_MAJOR_VERSION_ARB, 4, WGL_CONTEXT_MINOR_VERSION_ARB, 3,
                WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB};
            if (attempt == 0)
                attribs.insert(attribs.end(), {
                    WGL_CONTEXT_RESET_NOTIFICATION_STRATEGY_ARB, WGL_LOSE_CONTEXT_ON_RESET_ARB});
            attribs.push_back(0);
            modern = createAttribs(p.dc, nullptr, attribs.data());
        }
    }
    if (modern && wglMakeCurrent(p.dc, modern)) {
        wglDeleteContext(legacy);
        p.context = modern;
    } else {
        if (modern)
            wglDeleteContext(modern);
        wglMakeCurrent(p.dc, legacy);
        p.context = legacy; // drivers give their highest version to a plain context
    }
    p.opengl = GetModuleHandleW(L"opengl32.dll");
    std::string missing;
    auto load = [&p](const char *name) -> void * {
        PROC fn = wglGetProcAddress(name);
        auto value = reinterpret_cast<std::intptr_t>(fn);
        if (value == 0 || value == 1 || value == 2 || value == 3 || value == -1)
            fn = p.opengl ? GetProcAddress(p.opengl, name) : nullptr;
        return reinterpret_cast<void *>(fn);
    };
    if (!loadFunctions(gl, load, missing)) {
        error = "missing OpenGL functions: " + missing;
        return false;
    }
    return checkContext(gl, renderer, error);
}

void ComputeContext::destroy()
{
    if (!platform)
        return;
    Platform &p = *platform;
    if (p.context) {
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(p.context);
    }
    if (p.window) {
        if (p.dc)
            ReleaseDC(p.window, p.dc);
        DestroyWindow(p.window);
    }
    delete platform;
    platform = nullptr;
    gl = GLApi();
}

#else

// ---------------- Linux: EGL without any window (works on a server with a GPU) ----------------

struct ComputeContext::Platform {
    void *egl = nullptr;
    void *opengl = nullptr;
    void *display = nullptr;
    void *context = nullptr;
    void *surface = nullptr;
};

namespace {
    using EGLBoolean = unsigned int;
    using EGLint = std::int32_t;
    using EGLenum = unsigned int;
    using EGLDisplay = void *;
    using EGLConfig = void *;
    using EGLContext = void *;
    using EGLSurface = void *;
    using EGLDeviceEXT = void *;

    const EGLint EGL_NONE = 0x3038;
    const EGLint EGL_SURFACE_TYPE = 0x3033;
    const EGLint EGL_PBUFFER_BIT = 0x0001;
    const EGLint EGL_RENDERABLE_TYPE = 0x3040;
    const EGLint EGL_OPENGL_BIT = 0x0008;
    const EGLint EGL_WIDTH = 0x3057;
    const EGLint EGL_HEIGHT = 0x3056;
    const EGLenum EGL_OPENGL_API = 0x30A2;
    const EGLint EGL_CONTEXT_MAJOR_VERSION = 0x3098;
    const EGLint EGL_CONTEXT_MINOR_VERSION = 0x30FB;
    const EGLint EGL_CONTEXT_OPENGL_PROFILE_MASK = 0x30FD;
    const EGLint EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT = 0x0001;
    const EGLint EGL_EXTENSIONS = 0x3055;
    const EGLenum EGL_PLATFORM_DEVICE_EXT = 0x313F;
    const EGLenum EGL_PLATFORM_SURFACELESS_MESA = 0x31DD;

    struct Egl {
        void *(*GetProcAddress)(const char *) = nullptr;
        EGLDisplay (*GetDisplay)(void *) = nullptr;
        EGLBoolean (*Initialize)(EGLDisplay, EGLint *, EGLint *) = nullptr;
        EGLBoolean (*Terminate)(EGLDisplay) = nullptr;
        EGLBoolean (*BindAPI)(EGLenum) = nullptr;
        EGLBoolean (*ChooseConfig)(EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint *) = nullptr;
        EGLContext (*CreateContext)(EGLDisplay, EGLConfig, EGLContext, const EGLint *) = nullptr;
        EGLBoolean (*DestroyContext)(EGLDisplay, EGLContext) = nullptr;
        EGLSurface (*CreatePbufferSurface)(EGLDisplay, EGLConfig, const EGLint *) = nullptr;
        EGLBoolean (*DestroySurface)(EGLDisplay, EGLSurface) = nullptr;
        EGLBoolean (*MakeCurrent)(EGLDisplay, EGLSurface, EGLSurface, EGLContext) = nullptr;
        const char *(*QueryString)(EGLDisplay, EGLint) = nullptr;
        EGLBoolean (*QueryDevicesEXT)(EGLint, EGLDeviceEXT *, EGLint *) = nullptr;
        EGLDisplay (*GetPlatformDisplayEXT)(EGLenum, void *, const EGLint *) = nullptr;
    };

    Egl egl;

    bool loadEgl(void *library)
    {
        auto sym = [library](auto &fn, const char *name) {
            fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(dlsym(library, name));
            return fn != nullptr;
        };
        bool ok = sym(egl.GetProcAddress, "eglGetProcAddress") && sym(egl.GetDisplay, "eglGetDisplay")
            && sym(egl.Initialize, "eglInitialize") && sym(egl.Terminate, "eglTerminate")
            && sym(egl.BindAPI, "eglBindAPI") && sym(egl.ChooseConfig, "eglChooseConfig")
            && sym(egl.CreateContext, "eglCreateContext") && sym(egl.DestroyContext, "eglDestroyContext")
            && sym(egl.CreatePbufferSurface, "eglCreatePbufferSurface")
            && sym(egl.DestroySurface, "eglDestroySurface") && sym(egl.MakeCurrent, "eglMakeCurrent")
            && sym(egl.QueryString, "eglQueryString");
        if (!ok)
            return false;
        egl.QueryDevicesEXT = reinterpret_cast<decltype(egl.QueryDevicesEXT)>(egl.GetProcAddress("eglQueryDevicesEXT"));
        egl.GetPlatformDisplayEXT =
            reinterpret_cast<decltype(egl.GetPlatformDisplayEXT)>(egl.GetProcAddress("eglGetPlatformDisplayEXT"));
        return true;
    }

    // An OpenGL 4.3 core context on `display`, current without a surface (or on a 1x1 pbuffer)
    bool tryDisplay(EGLDisplay display, void *&context, void *&surface)
    {
        if (!display || !egl.Initialize(display, nullptr, nullptr))
            return false;
        if (!egl.BindAPI(EGL_OPENGL_API)) {
            egl.Terminate(display);
            return false;
        }
        const EGLint withPbuffer[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE};
        const EGLint anySurface[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE};
        EGLConfig config = nullptr;
        EGLint count = 0;
        bool pbuffer = egl.ChooseConfig(display, withPbuffer, &config, 1, &count) && count > 0;
        if (!pbuffer && !(egl.ChooseConfig(display, anySurface, &config, 1, &count) && count > 0)) {
            egl.Terminate(display);
            return false;
        }
        const EGLint attribs[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 3,
            EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
        context = egl.CreateContext(display, config, nullptr, attribs);
        if (!context) {
            egl.Terminate(display);
            return false;
        }
        const char *extensions = egl.QueryString(display, EGL_EXTENSIONS);
        bool surfaceless = extensions && std::strstr(extensions, "EGL_KHR_surfaceless_context");
        surface = nullptr;
        if (surfaceless && egl.MakeCurrent(display, nullptr, nullptr, context))
            return true;
        if (pbuffer) {
            const EGLint size[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
            surface = egl.CreatePbufferSurface(display, config, size);
            if (surface && egl.MakeCurrent(display, surface, surface, context))
                return true;
            if (surface)
                egl.DestroySurface(display, surface);
            surface = nullptr;
        }
        egl.DestroyContext(display, context);
        context = nullptr;
        egl.Terminate(display);
        return false;
    }
}

bool ComputeContext::create(std::string &error)
{
    destroy();
    platform = new Platform();
    Platform &p = *platform;
    // Mesa prints its own warnings while the displays are tried (no DRI3, no GPU): the outcome is
    // reported by the caller instead
    setenv("EGL_LOG_LEVEL", "fatal", 0);
    p.egl = dlopen("libEGL.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!p.egl)
        p.egl = dlopen("libEGL.so", RTLD_NOW | RTLD_LOCAL);
    if (!p.egl || !loadEgl(p.egl)) {
        error = "EGL is not installed (libEGL.so.1)";
        return false;
    }
    // Candidate displays: each GPU device (headless servers), Mesa without a window system, the default one
    std::vector<EGLDisplay> displays;
    if (egl.QueryDevicesEXT && egl.GetPlatformDisplayEXT) {
        EGLDeviceEXT devices[16];
        EGLint count = 0;
        if (egl.QueryDevicesEXT(16, devices, &count))
            for (EGLint i = 0; i < count; ++i)
                displays.push_back(egl.GetPlatformDisplayEXT(EGL_PLATFORM_DEVICE_EXT, devices[i], nullptr));
    }
    if (egl.GetPlatformDisplayEXT)
        displays.push_back(egl.GetPlatformDisplayEXT(EGL_PLATFORM_SURFACELESS_MESA, nullptr, nullptr));
    displays.push_back(egl.GetDisplay(nullptr));

    p.opengl = dlopen("libOpenGL.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!p.opengl)
        p.opengl = dlopen("libGL.so.1", RTLD_NOW | RTLD_LOCAL);
    auto load = [&p](const char *name) -> void * {
        void *fn = egl.GetProcAddress(name);
        if (!fn && p.opengl)
            fn = dlsym(p.opengl, name);
        return fn;
    };
    error = "no EGL display with OpenGL 4.3";
    for (EGLDisplay display : displays) {
        void *context = nullptr, *surface = nullptr;
        if (!tryDisplay(display, context, surface))
            continue;
        p.display = display;
        p.context = context;
        p.surface = surface;
        std::string missing, why;
        gl = GLApi();
        if (loadFunctions(gl, load, missing) && checkContext(gl, renderer, why))
            return true;
        error = missing.empty() ? why : "missing OpenGL functions: " + missing;
        egl.MakeCurrent(display, nullptr, nullptr, nullptr);
        if (surface)
            egl.DestroySurface(display, surface);
        egl.DestroyContext(display, context);
        p.display = p.context = p.surface = nullptr;
    }
    return false;
}

void ComputeContext::destroy()
{
    if (!platform)
        return;
    Platform &p = *platform;
    if (p.display) {
        egl.MakeCurrent(p.display, nullptr, nullptr, nullptr);
        if (p.surface)
            egl.DestroySurface(p.display, p.surface);
        if (p.context)
            egl.DestroyContext(p.display, p.context);
    }
    // The libraries stay loaded: drivers do not always support being unloaded
    delete platform;
    platform = nullptr;
    gl = GLApi();
}

#endif

ComputeContext::~ComputeContext()
{
    destroy();
}
