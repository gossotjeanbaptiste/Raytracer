// Scene editor window: command-line options, OpenGL / ImGui setup, event loop and test modes.
#include "editor/editor.hpp"
#include "editor/app.hpp"

using namespace Editor;
using Math::Vector3D;

namespace {

    void writePPM(const std::string &path, int w, int h, const std::vector<unsigned char> &rgba)
    {
        std::ofstream out(path, std::ios::binary);
        out << "P6\n" << w << " " << h << "\n255\n";
        for (int y = h - 1; y >= 0; --y) // OpenGL rows start at the bottom
            for (int x = 0; x < w; ++x)
                out.write(reinterpret_cast<const char *>(&rgba[(static_cast<std::size_t>(y) * w + x) * 4]), 3);
    }

    // Offscreen capture: renders into a framebuffer object and writes a PPM.
    // Without --ui only the 3D view is rendered, with the scene camera at the scene resolution,
    // so it can be compared pixel by pixel with the raytracer's image.
    int screenshot(App &app, const std::string &out, bool withUi)
    {
        int w = app.view.camera.valid ? app.view.camera.width : 1280;
        int h = app.view.camera.valid ? app.view.camera.height : 720;
        if (withUi)
            glfwGetFramebufferSize(app.window, &w, &h);
        GLuint fbo = 0, color = 0, depth = 0;
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glGenTextures(1, &color);
        glBindTexture(GL_TEXTURE_2D, color);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
        glGenRenderbuffers(1, &depth);
        glBindRenderbuffer(GL_RENDERBUFFER, depth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            std::cerr << "Error: framebuffer incomplete\n";
            return 84;
        }
        if (withUi) {
            for (int i = 0; i < 4; ++i) // ImGui needs a couple of frames to lay out its windows
                app.frame(w, h);
        } else {
            app.viewport.setQuality(app.qualityWanted());
            app.viewport.render(0, 0, w, h, app.camera, app.selected);
        }
        std::vector<unsigned char> pixels(static_cast<std::size_t>(w) * h * 4);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDeleteFramebuffers(1, &fbo);
        glDeleteRenderbuffers(1, &depth);
        glDeleteTextures(1, &color);
        writePPM(out, w, h, pixels);
        std::cout << "Screenshot written: " << out << " (" << w << "x" << h << ")\n";
        return 0;
    }

} // namespace

void printEditorUsage(std::ostream &out)
{
    out << "USAGE: ./raytracer [SCENE_FILE]\n"
        << "\topens the scene editor (a .cfg file can also be dropped on the window)\n"
        << "\t--time SECONDS     shows the animation at this time\n"
        << "\t--play             starts the animation\n";
}

int runEditor(int argc, char **argv)
{
    std::string scenePath, screenshotPath, selectArg, gizmoArg;
    bool screenshotUi = false, hidden = false, renderTab = false, renderNow = false, showRender = false;
    int benchDrag = 0;
    float uiScaleArg = 0.0f;
    bool hideUi = false, simulateDrag = false;
    std::string gpuModeArg;
    int benchOrbit = 0;
    double timeArg = 0.0;
    bool playArg = false;
    int benchAnim = 0;
    bool benchResize = false;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--screenshot" && i + 1 < argc)
            screenshotPath = argv[++i];
        else if (a == "--ui")
            screenshotUi = true;
        else if (a == "--hidden") // debug: run the normal loop without showing the window
            hidden = true;
        else if (a == "--select" && i + 1 < argc)
            selectArg = argv[++i];
        else if (a == "--gizmo" && i + 1 < argc)
            gizmoArg = argv[++i];
        else if (a == "--tab" && i + 1 < argc)
            renderTab = std::string(argv[++i]) == "render";
        else if (a == "--render")
            renderNow = true;
        else if (a == "--show-render")
            showRender = true;
        else if (a == "--bench-drag" && i + 1 < argc)
            benchDrag = std::atoi(argv[++i]);
        else if (a == "--ui-scale" && i + 1 < argc)
            uiScaleArg = float(std::atof(argv[++i]));
        else if (a == "--hide-ui")
            hideUi = true;
        else if (a == "--simulate-drag")
            simulateDrag = true;
        else if (a == "--gpu-mode" && i + 1 < argc)
            gpuModeArg = argv[++i];
        else if (a == "--time" && i + 1 < argc)
            timeArg = std::atof(argv[++i]);
        else if (a == "--play")
            playArg = true;
        else if (a == "--bench-resize")
            benchResize = true;
        else if (a == "--bench-anim" && i + 1 < argc)
            benchAnim = std::atoi(argv[++i]);
        else if (a == "--bench-orbit" && i + 1 < argc)
            benchOrbit = std::atoi(argv[++i]);
        else if (a.size() > 1 && a[0] == '-') {
            std::cerr << "Error: unknown option '" << a << "'\n";
            return 84;
        } else
            scenePath = a;
    }

    if (!glfwInit()) {
        std::cerr << "Error: cannot initialise GLFW\n";
        return 84;
    }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
    if (!screenshotPath.empty() || hidden || benchDrag > 0 || benchOrbit > 0)
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    // Heap-allocated so its OpenGL objects can be released while the context still exists.
    auto appHolder = std::make_unique<App>();
    App &app = *appHolder;
    app.window = glfwCreateWindow(1700, 950, "Raytracer - éditeur", nullptr, nullptr);
    if (!app.window) {
        std::cerr << "Error: cannot create an OpenGL 3.3 window (driver too old?)\n";
        glfwTerminate();
        return 84;
    }
    GLFWimage icons[3];
    for (int i = 0; i < 3; ++i)
        icons[i] = {EditorIcon::SIZES[i], EditorIcon::SIZES[i], const_cast<unsigned char *>(EditorIcon::PIXELS[i])};
    glfwSetWindowIcon(app.window, 3, icons); // title bar and taskbar (logo.svg)
    glfwMakeContextCurrent(app.window);
    glfwSwapInterval(1); // vsync: never more than the screen refresh rate
    std::string error;
    if (!GL::load([](const char *name) { return reinterpret_cast<void *>(glfwGetProcAddress(name)); }, error)) {
        std::cerr << "Error: " << error << "\n";
        glfwTerminate();
        return 84;
    }
    std::string vendor = reinterpret_cast<const char *>(glGetString(GL_VENDOR));
    app.gpuName = reinterpret_cast<const char *>(glGetString(GL_RENDERER));
    app.dedicatedGpu = isDedicatedGpu(vendor, app.gpuName);
    app.renderThreads = int(std::max(1u, std::min(4u, std::thread::hardware_concurrency() - 1)));

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr; // no imgui.ini written next to the scenes
    ImGui::StyleColorsDark();
    app.settingsPath = (std::filesystem::absolute(argv[0]).parent_path() / "editor_settings.ini").string();
    app.loadSettings();
    if (uiScaleArg > 0) {
        for (int i = 1; i < SCALE_PRESET_COUNT; ++i)
            if (std::abs(SCALE_PRESETS[i] - uiScaleArg) < 1e-3f)
                app.scaleChoice = i;
    }
    app.uiHidden = hideUi;
    if (!gpuModeArg.empty())
        app.gpuModeChoice = gpuModeArg == "economy" ? 1 : gpuModeArg == "quality" ? 2 : 0;
    loadFont(BASE_FONT_SIZE);
    ImGui_ImplGlfw_InitForOpenGL(app.window, true);
    ImGui_ImplOpenGL3_Init("#version 330");
    if (!app.viewport.init(error)) {
        std::cerr << "Error: " << error << "\n";
        return 84;
    }

    glfwSetWindowUserPointer(app.window, &app);
    app.renderer.setWakeCallback([]() { glfwPostEmptyEvent(); }); // thread-safe wake-up of the UI
    glfwSetDropCallback(app.window, [](GLFWwindow *w, int count, const char **paths) {
        if (count > 0) {
            App *a = static_cast<App *>(glfwGetWindowUserPointer(w));
            a->requestOpen(paths[0], Confirm::Open);
        }
    });
    glfwSetWindowCloseCallback(app.window, [](GLFWwindow *w) {
        App *a = static_cast<App *>(glfwGetWindowUserPointer(w));
        if (a->dirty) {
            glfwSetWindowShouldClose(w, GLFW_FALSE);
            a->confirm = Confirm::Quit;
        }
    });
    glfwSetWindowFocusCallback(app.window, [](GLFWwindow *w, int focused) {
        static_cast<App *>(glfwGetWindowUserPointer(w))->focused = focused != 0;
    });
    // Once: asking the screen mode while Windows moves / maximizes the window can block for seconds.
    // On a larger screen, the buffers simply grow once at the first maximize.
    app.reserveScreenSize();
    glfwSetWindowIconifyCallback(app.window, [](GLFWwindow *w, int iconified) {
        static_cast<App *>(glfwGetWindowUserPointer(w))->iconified = iconified != 0;
    });
    // Redraw while Windows is resizing the window (its modal loop blocks our main loop).
    glfwSetWindowRefreshCallback(app.window, [](GLFWwindow *w) {
        App *a = static_cast<App *>(glfwGetWindowUserPointer(w));
        int fw, fh;
        glfwGetFramebufferSize(w, &fw, &fh);
        if (fw > 0 && fh > 0) {
            a->frame(fw, fh);
            glfwSwapBuffers(w);
        }
    });

    if (!scenePath.empty())
        app.open(scenePath);
    else
        app.message = "Ouvrez une scène : tapez son chemin ou glissez un fichier .cfg sur la fenêtre.";
    if (!selectArg.empty())
        app.selected = pathFromString(selectArg);
    if (timeArg > 0.0 && app.anim.animated)
        app.setAnimTime(timeArg);
    if (playArg)
        app.setPlaying(true);
    if (gizmoArg == "rotate")
        app.gizmo.mode = Gizmo::Rotate;
    else if (gizmoArg == "scale")
        app.gizmo.mode = Gizmo::Scale;
    app.forceRenderTab = renderTab;
    if (renderNow) {
        app.renderCamera = 0;
        app.renderScale = 1.0f;
        app.renderThreads = int(std::max(1u, std::thread::hardware_concurrency()));
        app.startRender();
        app.renderer.wait();
    }
    app.showRender = showRender;

    int code = 0;
    if (benchOrbit > 0) {
        // Debug: cost of a camera orbit frame (no scene change), in ms.
        int w = 1280, h = 720;
        GLuint fbo = 0, color = 0, depth = 0;
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glGenTextures(1, &color);
        glBindTexture(GL_TEXTURE_2D, color);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
        glGenRenderbuffers(1, &depth);
        glBindRenderbuffer(GL_RENDERBUFFER, depth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
        unsigned char pixel[4];
        app.viewport.setQuality(app.qualityWanted());
        app.viewport.render(0, 0, w, h, app.camera, app.selected); // first frame: shadows / environment maps
        glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
        double firstLighting = app.viewport.stats().lightingMs;
        auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < benchOrbit; ++i) {
            app.camera.orbit(3.0, 0.0);
            app.viewport.render(0, 0, w, h, app.camera, app.selected);
            glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel); // waits for the GPU
        }
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / benchOrbit;
        const Viewport::Stats &st = app.viewport.stats();
        std::cout << "orbit frame (" << (app.viewport.quality() ? "qualite" : "econome") << "): " << ms
                  << " ms, lighting update " << firstLighting << " ms, shadowed lights " << st.shadowedLights
                  << ", env maps " << st.envObjects << ", mirrors " << st.planarReflectors << ", textures "
                  << st.textureMB << " MB\n";
        GLint maxUniforms = 0;
        glGetIntegerv(GL_MAX_FRAGMENT_UNIFORM_COMPONENTS, &maxUniforms);
        std::cout << "GL_MAX_FRAGMENT_UNIFORM_COMPONENTS = " << maxUniforms << "\n";
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDeleteFramebuffers(1, &fbo);
        glDeleteRenderbuffers(1, &depth);
        glDeleteTextures(1, &color);
    } else if (benchResize) {
        // Debug: cost of each frame around maximize / restore (the real window operations)
        auto waitGpu = []() {
            unsigned char pixel[4];
            glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
        };
        const struct { void (*apply)(GLFWwindow *); int frames; } steps[] = {
            {nullptr, 3}, {glfwMaximizeWindow, 4}, {glfwRestoreWindow, 3}, {glfwMaximizeWindow, 3}};
        glfwShowWindow(app.window);
        for (const auto &step : steps) {
            if (step.apply)
                step.apply(app.window);
            for (int i = 0; i < step.frames; ++i) {
                glfwPollEvents();
                int fw, fh;
                glfwGetFramebufferSize(app.window, &fw, &fh);
                auto t0 = std::chrono::steady_clock::now();
                app.frame(fw, fh);
                waitGpu();
                auto t1 = std::chrono::steady_clock::now();
                glfwSwapBuffers(app.window);
                waitGpu();
                auto t2 = std::chrono::steady_clock::now();
                std::cout << fw << "x" << fh << "  frame " << std::chrono::duration<double, std::milli>(t1 - t0).count()
                          << " ms, swap " << std::chrono::duration<double, std::milli>(t2 - t1).count() << " ms\n";
            }
        }
    } else if (benchAnim > 0) {
        // Debug: cost of one playback frame (scene at the next time + upload + render), in ms.
        int w = 1280, h = 720;
        GLuint fbo = 0, color = 0, depth = 0;
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glGenTextures(1, &color);
        glBindTexture(GL_TEXTURE_2D, color);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
        glGenRenderbuffers(1, &depth);
        glBindRenderbuffer(GL_RENDERBUFFER, depth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
        unsigned char pixel[4];
        app.viewport.setQuality(app.qualityWanted());
        app.playing = true;
        app.viewport.render(0, 0, w, h, app.camera, app.selected);
        double animateMs = 0, totalMs = 0, worst = 0;
        for (int i = 0; i < benchAnim; ++i) {
            auto t0 = std::chrono::steady_clock::now();
            app.animTime = std::fmod((i + 1) / 30.0, app.anim.duration);
            animateSceneView(app.doc, app.view, app.animTime);
            app.viewport.moved();
            auto t1 = std::chrono::steady_clock::now();
            app.viewport.render(0, 0, w, h, app.camera, app.selected, false, true);
            glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel); // waits for the GPU
            auto t2 = std::chrono::steady_clock::now();
            double frameMs = std::chrono::duration<double, std::milli>(t2 - t0).count();
            animateMs += std::chrono::duration<double, std::milli>(t1 - t0).count();
            totalMs += frameMs;
            worst = std::max(worst, frameMs);
        }
        double morphMs = 0;
        if (app.anim.morphs) {
            const int runs = 5;
            auto t0 = std::chrono::steady_clock::now();
            for (int i = 0; i < runs; ++i) {
                MeshCache scratch;
                buildSceneView(app.doc, scratch, 0.37 * (i + 1), true, true);
            }
            morphMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / runs;
        }
        std::cout << "animation frame (" << (app.viewport.quality() ? "qualite" : "econome") << "): " << totalMs / benchAnim
                  << " ms (matrices " << animateMs / benchAnim << " ms, worst frame " << worst << " ms), "
                  << app.view.triangleCount << " triangles, background re-mesh of the morphs " << morphMs << " ms\n";
        // The real playback path (advanceAnimation + background re-mesh + swap) for 1.5 s
        app.animTime = 0.0;
        app.playing = false;
        app.setPlaying(true);
        int frames = 0;
        auto start = std::chrono::steady_clock::now();
        while (std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() < 1.5) {
            app.advanceAnimation();
            app.viewport.render(0, 0, w, h, app.camera, app.selected, false, true);
            glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            ++frames;
        }
        std::size_t morphTriangles = 0;
        for (const DrawItem &it : app.view.items)
            if (it.morphing)
                morphTriangles += it.triangles.size() / (VERTEX_FLOATS * 3);
        std::cout << "playback: " << frames << " frames in 1.5 s, " << app.morphSwaps << " deformed meshes swapped in, "
                  << morphTriangles << " triangles in the deforming objects, t = " << app.animTime << " s\n";
        if (!screenshotPath.empty()) {
            // The view exactly as the playback left it (no rebuild), for a comparison with the CPU
            app.playing = false;
            if (app.morphJob.valid())
                app.morphJob.wait();
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            screenshot(app, screenshotPath, false);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDeleteFramebuffers(1, &fbo);
        glDeleteRenderbuffers(1, &depth);
        glDeleteTextures(1, &color);
    } else if (simulateDrag && app.selected) {
        int fw, fh;
        glfwGetFramebufferSize(app.window, &fw, &fh);
        app.frame(fw, fh);
        app.frame(fw, fh);
        app.gizmo.mode = Gizmo::Move;
        app.updateGizmoFrame();
        ImVec2 c, e;
        double end[3];
        for (int k = 0; k < 3; ++k)
            end[k] = app.gizmo.pivot[k] + app.gizmo.axes[0][k] * app.gizmo.length;
        app.toScreen(app.gizmo.pivot, c);
        app.toScreen(end, e);
        ImVec2 m0((c.x + e.x) / 2, (c.y + e.y) / 2);
        app.gizmo.hover = 0;
        app.beginGizmoDrag(m0);
        for (int step = 1; step <= 2; ++step) {
            ImVec2 m(m0.x + (e.x - c.x) * 0.5f * step, m0.y + (e.y - c.y) * 0.5f * step);
            for (int repeat = 0; repeat < 3; ++repeat) {
                app.updateGizmoDrag(m, false);
                app.updateGizmoFrame(); // what a real frame does between two drag updates
                std::cout << "mouse step " << step << ", frame " << repeat << ": pivot x = " << app.gizmo.pivot[0] << "\n";
            }
        }
        app.endGizmoDrag();
    } else if (benchDrag > 0 && app.selected) {
        // Debug: cost of one gizmo / slider frame (edit + rebuild + upload + render), in ms.
        int w = 1280, h = 720;
        GLuint fbo = 0, color = 0, depth = 0;
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glGenTextures(1, &color);
        glBindTexture(GL_TEXTURE_2D, color);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
        glGenRenderbuffers(1, &depth);
        glBindRenderbuffer(GL_RENDERBUFFER, depth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
        unsigned char pixel[4];
        double rebuildMs = 0, totalMs = 0;
        app.viewport.setQuality(app.qualityWanted());
        for (int i = 0; i < benchDrag; ++i) {
            auto t0 = std::chrono::steady_clock::now();
            translateNode(app.doc, *app.selected, Vector3D(0.01, 0, 0));
            app.view = buildSceneView(app.doc, app.cache);
            auto t1 = std::chrono::steady_clock::now();
            app.viewport.upload(app.view);
            app.viewport.render(0, 0, w, h, app.camera, app.selected);
            glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel); // waits for the GPU
            auto t2 = std::chrono::steady_clock::now();
            rebuildMs += std::chrono::duration<double, std::milli>(t1 - t0).count();
            totalMs += std::chrono::duration<double, std::milli>(t2 - t0).count();
        }
        std::cout << "drag frame (" << (app.viewport.quality() ? "qualite" : "econome") << "): " << totalMs / benchDrag
                  << " ms (scene rebuild " << rebuildMs / benchDrag << " ms, lighting " << app.viewport.stats().lightingMs
                  << " ms), " << app.view.triangleCount << " triangles, drawn " << app.viewport.stats().drawn << "/"
                  << app.viewport.stats().total << "\n";
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDeleteFramebuffers(1, &fbo);
        glDeleteRenderbuffers(1, &depth);
        glDeleteTextures(1, &color);
    } else if (!screenshotPath.empty()) {
        code = screenshot(app, screenshotPath, screenshotUi);
        if (renderNow && !app.renderPixels.empty()) {
            std::ofstream out(screenshotPath + ".render.ppm", std::ios::binary);
            out << "P6\n" << app.renderWidth << " " << app.renderHeight << "\n255\n";
            out.write(reinterpret_cast<const char *>(app.renderPixels.data()), std::streamsize(app.renderPixels.size()));
        }
    } else {
        // Event-driven loop: the program sleeps until something happens (mouse, keyboard,
        // window, render progress), then draws a few frames so ImGui can settle.
        int extraFrames = 2;
        while (!glfwWindowShouldClose(app.window)) {
            double timeout = -1.0;
            if (ImGui::GetIO().WantTextInput)
                timeout = 0.5; // keep the text cursor blinking
            if (app.renderPending)
                timeout = std::max(0.0, app.lastEditTime + 1.5 - now());
            if (app.playing && !app.iconified) {
                glfwPollEvents(); // playback: one frame per screen refresh (vsync)
            } else if (extraFrames > 0) {
                glfwPollEvents();
                --extraFrames;
            } else {
                if (timeout >= 0)
                    glfwWaitEventsTimeout(timeout);
                else
                    glfwWaitEvents();
                extraFrames = 2;
            }
            app.renderer.setPaused(app.pauseWhenUnfocused && (!app.focused || app.iconified));
            if (app.renderPending && now() >= app.lastEditTime + 1.5)
                app.startRender();
            if (app.browseRequested) {
                app.browseRequested = false;
                std::string chosen;
                FileDialogResult result = openSceneDialog(app.window, app.doc.path, chosen);
                if (result == FileDialogResult::Picked) {
                    app.requestOpen(chosen, Confirm::Open);
                } else if (result == FileDialogResult::Unavailable) {
                    app.message = "Pas de fenêtre de choix de fichier (installer zenity ou kdialog) : "
                                  "tapez le chemin du .cfg puis Entrée.";
                    app.messageIsError = true;
                }
                extraFrames = 2;
            }
            if (!app.pendingOpen.empty()) {
                std::string path = app.pendingOpen;
                app.pendingOpen.clear();
                app.open(path);
                extraFrames = 2;
            }
            int fw, fh;
            glfwGetFramebufferSize(app.window, &fw, &fh);
            if (fw == 0 || fh == 0)
                continue; // minimised
            app.frame(fw, fh);
            glfwSwapBuffers(app.window);
        }
    }

    GLFWwindow *window = app.window;
    app.renderer.cancel();
    if (app.morphJob.valid())
        app.morphJob.wait();
    if (app.renderTexture)
        glDeleteTextures(1, &app.renderTexture);
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    appHolder.reset(); // releases the viewport's buffers while the context is current
    glfwDestroyWindow(window);
    glfwTerminate();
    return code;
}
