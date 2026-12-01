// Raytracer scene editor: OpenGL preview of a .cfg scene (GPU rasterisation, cheap),
// the raytracer itself stays on the CPU and is only used on demand.
//
//   raytracer_editor [scene.cfg]
//   raytracer_editor scene.cfg --screenshot out.ppm [--ui]   (offscreen capture, for tests)
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include "editor/document.hpp"
#include "editor/gl.hpp"
#include "editor/sceneview.hpp"
#include "editor/viewport.hpp"
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <set>
#include <string>

using namespace Editor;

namespace {
    const float LEFT_PANEL_WIDTH = 320.0f;
    const float STATUS_BAR_HEIGHT = 28.0f;

    // Integrated GPUs get the economical mode (no extra effects in the viewport).
    bool isDedicatedGpu(const std::string &vendor, const std::string &renderer)
    {
        auto has = [&](const char *s) { return renderer.find(s) != std::string::npos || vendor.find(s) != std::string::npos; };
        if (has("llvmpipe") || has("Microsoft Basic") || has("SwiftShader") || has("D3D12"))
            return false;
        if (has("NVIDIA") || has("GeForce") || has("Quadro") || has("RTX"))
            return true;
        if (has("AMD") || has("ATI") || has("Radeon"))
            return !(has("Radeon(TM) Graphics") || has("Radeon Graphics") || has("Vega") || has("780M") || has("680M"));
        if (has("Intel"))
            return has("Arc(TM) A") || has("Arc(TM) B"); // discrete Arc cards; "Arc(TM) Graphics" is integrated
        return false;
    }

    struct App {
        GLFWwindow *window = nullptr;
        Document doc;
        SceneView view;
        Viewport viewport;
        OrbitCamera camera;
        const Node *selected = nullptr;
        std::set<const Node *> selection;
        char pathBuffer[1024] = {0};
        std::string message;
        bool messageIsError = false;
        std::string gpuName;
        bool dedicatedGpu = false;
        double lastFrameMs = 0.0;
        std::string pendingOpen;

        void collect(const Node &n)
        {
            selection.insert(&n);
            for (const Node &c : n.children)
                collect(c);
        }

        void select(const Node *n)
        {
            selected = n;
            selection.clear();
            if (n)
                collect(*n);
        }

        void resetCamera()
        {
            if (view.camera.valid) {
                double eye[3] = {view.camera.position[0], view.camera.position[1], view.camera.position[2]};
                double focus = 5.0;
                if (view.bounds.min.x <= view.bounds.max.x) {
                    Math::Point3D c = view.bounds.center();
                    double d[3] = {c.x - eye[0], c.y - eye[1], c.z - eye[2]};
                    focus = d[0] * view.camera.forward[0] + d[1] * view.camera.forward[1] + d[2] * view.camera.forward[2];
                    if (focus < 0.5)
                        focus = 5.0;
                }
                camera.setFromScene(view.camera, focus);
            } else {
                camera = OrbitCamera();
                camera.pitch = 0.35;
                camera.frame(view.bounds);
            }
        }

        bool open(const std::string &path)
        {
            Document loaded;
            std::string error;
            if (!Document::load(path, loaded, error)) {
                message = "Impossible d'ouvrir " + path + " :\n" + error;
                messageIsError = true;
                return false;
            }
            doc = std::move(loaded);
            view = buildSceneView(doc);
            viewport.upload(view);
            select(nullptr);
            resetCamera();
            std::snprintf(pathBuffer, sizeof(pathBuffer), "%s", path.c_str());
            message = "Scène chargée : " + std::to_string(view.items.size()) + " objets, "
                + std::to_string(view.triangleCount) + " triangles";
            for (const std::string &w : view.warnings)
                message += "\nAvertissement : " + w;
            messageIsError = false;
            glfwSetWindowTitle(window, ("Raytracer - éditeur - " + path).c_str());
            return true;
        }

        void save()
        {
            if (doc.path.empty())
                return;
            std::string error;
            if (doc.save(doc.path, error)) {
                message = "Enregistré : " + doc.path;
                messageIsError = false;
            } else {
                message = "Échec de l'enregistrement :\n" + error;
                messageIsError = true;
            }
        }

        void tree(const std::vector<Node> &nodes)
        {
            for (const Node &n : nodes) {
                if (n.kind == NodeKind::Orphan)
                    continue;
                ImGui::PushID(&n);
                bool container = (n.kind == NodeKind::Group || n.kind == NodeKind::Include) && !n.children.empty();
                ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
                if (!container)
                    flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
                if (selected == &n)
                    flags |= ImGuiTreeNodeFlags_Selected;
                bool dim = n.readOnly || n.kind == NodeKind::Setting || n.kind == NodeKind::Light;
                if (dim)
                    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
                bool openNode = ImGui::TreeNodeEx("node", flags, "%s", n.label().c_str());
                if (dim)
                    ImGui::PopStyleColor();
                if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
                    select(&n);
                if (container && openNode) {
                    tree(n.children);
                    ImGui::TreePop();
                }
                ImGui::PopID();
            }
        }

        void panels(float width, float height)
        {
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(ImVec2(LEFT_PANEL_WIDTH, height - STATUS_BAR_HEIGHT));
            ImGui::Begin("Scène", nullptr, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse);
            ImGui::TextUnformatted("Fichier (.cfg)");
            ImGui::SetNextItemWidth(-1);
            bool enter = ImGui::InputText("##path", pathBuffer, sizeof(pathBuffer), ImGuiInputTextFlags_EnterReturnsTrue);
            if (ImGui::Button("Ouvrir") || enter)
                pendingOpen = pathBuffer;
            ImGui::SameLine();
            if (ImGui::Button("Recharger") && !doc.path.empty())
                pendingOpen = doc.path;
            ImGui::SameLine();
            if (ImGui::Button("Enregistrer"))
                save();
            if (!message.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, messageIsError ? ImVec4(1.0f, 0.45f, 0.4f, 1.0f) : ImVec4(0.6f, 0.85f, 0.6f, 1.0f));
                ImGui::TextWrapped("%s", message.c_str());
                ImGui::PopStyleColor();
            }
            ImGui::Separator();
            ImGui::BeginChild("tree", ImVec2(0, -90));
            tree(doc.roots);
            ImGui::EndChild();
            ImGui::Separator();
            if (selected) {
                ImGui::TextDisabled("%s ligne %d%s", std::filesystem::path(selected->sourceFile).filename().string().c_str(),
                    selected->head.lineNumber, selected->readOnly ? " (fichier importé)" : "");
                for (const Line &p : selected->prefix)
                    ImGui::TextWrapped("%s", p.text().c_str());
                ImGui::TextWrapped("%s", selected->head.text().c_str());
            } else {
                ImGui::TextDisabled("Cliquez sur un objet de la liste");
            }
            ImGui::End();

            ImGui::SetNextWindowPos(ImVec2(0, height - STATUS_BAR_HEIGHT));
            ImGui::SetNextWindowSize(ImVec2(width, STATUS_BAR_HEIGHT));
            ImGui::Begin("status", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
            ImGui::Text("GPU : %s (%s)  |  %zu objets, %zu triangles  |  image : %.1f ms",
                gpuName.c_str(), dedicatedGpu ? "dédié" : "intégré, mode économe : rendu seulement quand ça change",
                view.items.size(), view.triangleCount, lastFrameMs);
            ImGui::End();
        }

        void viewportOverlay(float x, float y)
        {
            ImDrawList *draw = ImGui::GetForegroundDrawList();
            const char *help = "Clic gauche : orbiter   |   Clic droit / molette : déplacer   |   Molette : zoom   |   "
                "F : cadrer   |   C : caméra de la scène   |   Ctrl+S : enregistrer";
            draw->AddText(ImVec2(x + 10, y + 8), IM_COL32(255, 255, 255, 170), help);
            if (camera.exactScene)
                draw->AddText(ImVec2(x + 10, y + 28), IM_COL32(255, 220, 120, 200), "Vue : caméra du fichier");
        }

        void handleInput(float vx, float vy, float vw, float vh)
        {
            ImGuiIO &io = ImGui::GetIO();
            bool inside = io.MousePos.x >= vx && io.MousePos.x < vx + vw && io.MousePos.y >= vy && io.MousePos.y < vy + vh;
            if (!io.WantCaptureMouse && inside) {
                if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && !io.KeyShift)
                    camera.orbit(io.MouseDelta.x, io.MouseDelta.y);
                if (ImGui::IsMouseDown(ImGuiMouseButton_Right) || ImGui::IsMouseDown(ImGuiMouseButton_Middle)
                    || (ImGui::IsMouseDown(ImGuiMouseButton_Left) && io.KeyShift))
                    camera.pan(io.MouseDelta.x, io.MouseDelta.y);
                if (io.MouseWheel != 0.0f)
                    camera.zoom(io.MouseWheel);
            }
            if (!io.WantTextInput) {
                if (ImGui::IsKeyPressed(ImGuiKey_F)) {
                    RayTracer::AABB box;
                    for (const DrawItem &it : view.items)
                        if (selection.empty() || selection.count(it.node))
                            box.expand(it.bounds);
                    if (selection.empty())
                        box = view.bounds;
                    camera.frame(box);
                }
                if (ImGui::IsKeyPressed(ImGuiKey_C))
                    resetCamera();
                if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S))
                    save();
            }
        }

        // One complete frame (UI + 3D) into the currently bound framebuffer.
        void frame(int fbWidth, int fbHeight)
        {
            auto start = std::chrono::steady_clock::now();
            ImGui_ImplOpenGL3_NewFrame();
            ImGui_ImplGlfw_NewFrame();
            ImGui::NewFrame();
            ImGuiIO &io = ImGui::GetIO();
            float w = io.DisplaySize.x, h = io.DisplaySize.y;
            panels(w, h);
            float vx = LEFT_PANEL_WIDTH, vy = 0, vw = w - LEFT_PANEL_WIDTH, vh = h - STATUS_BAR_HEIGHT;
            handleInput(vx, vy, vw, vh);
            viewportOverlay(vx, vy);
            ImGui::Render();

            glViewport(0, 0, fbWidth, fbHeight);
            glClearColor(0.1f, 0.1f, 0.12f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            float sx = io.DisplaySize.x > 0 ? fbWidth / io.DisplaySize.x : 1.0f;
            float sy = io.DisplaySize.y > 0 ? fbHeight / io.DisplaySize.y : 1.0f;
            viewport.render(int(vx * sx), int((h - vy - vh) * sy), int(vw * sx), int(vh * sy), camera, selection);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            lastFrameMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        }
    };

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
            for (int i = 0; i < 3; ++i) // ImGui needs a couple of frames to lay out its windows
                app.frame(w, h);
        } else {
            app.viewport.render(0, 0, w, h, app.camera, app.selection);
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

    void loadFont()
    {
        ImGuiIO &io = ImGui::GetIO();
        const char *candidates[] = {"C:/Windows/Fonts/segoeui.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"};
        for (const char *path : candidates)
            if (std::filesystem::exists(path) && io.Fonts->AddFontFromFileTTF(path, 17.0f, nullptr,
                    io.Fonts->GetGlyphRangesDefault())) // Latin-1: accented French letters
                return;
        io.Fonts->AddFontDefault();
    }
}

int main(int argc, char **argv)
{
    std::string scenePath, screenshotPath;
    bool screenshotUi = false;
    bool hidden = false;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--screenshot" && i + 1 < argc)
            screenshotPath = argv[++i];
        else if (a == "--ui")
            screenshotUi = true;
        else if (a == "--hidden") // debug: run the normal loop without showing the window
            hidden = true;
        else if (a == "-h" || a == "--help") {
            std::cout << "USAGE: raytracer_editor [scene.cfg] [--screenshot out.ppm [--ui]]\n";
            return 0;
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
    if (!screenshotPath.empty() || hidden)
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    // Heap-allocated so its OpenGL objects can be released while the context still exists.
    auto appHolder = std::make_unique<App>();
    App &app = *appHolder;
    app.window = glfwCreateWindow(1600, 900, "Raytracer - éditeur", nullptr, nullptr);
    if (!app.window) {
        std::cerr << "Error: cannot create an OpenGL 3.3 window (driver too old?)\n";
        glfwTerminate();
        return 84;
    }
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

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr; // no imgui.ini written next to the scenes
    ImGui::StyleColorsDark();
    loadFont();
    ImGui_ImplGlfw_InitForOpenGL(app.window, true);
    ImGui_ImplOpenGL3_Init("#version 330");
    if (!app.viewport.init(error)) {
        std::cerr << "Error: " << error << "\n";
        return 84;
    }

    glfwSetWindowUserPointer(app.window, &app);
    glfwSetDropCallback(app.window, [](GLFWwindow *w, int count, const char **paths) {
        if (count > 0)
            static_cast<App *>(glfwGetWindowUserPointer(w))->pendingOpen = paths[0];
    });
    // Redraw while Windows is resizing the window (its modal loop blocks our main loop).
    glfwSetWindowRefreshCallback(app.window, [](GLFWwindow *w) {
        App *a = static_cast<App *>(glfwGetWindowUserPointer(w));
        int fw, fh;
        glfwGetFramebufferSize(w, &fw, &fh);
        a->frame(fw, fh);
        glfwSwapBuffers(w);
    });

    if (!scenePath.empty())
        app.open(scenePath);
    else
        app.message = "Ouvrez une scène : tapez son chemin ou glissez un fichier .cfg sur la fenêtre.";

    int code = 0;
    if (!screenshotPath.empty()) {
        code = screenshot(app, screenshotPath, screenshotUi);
    } else {
        // Event-driven loop: the program sleeps until something happens (mouse, keyboard,
        // window), then draws a few frames so ImGui can settle. Idle = no CPU / GPU use.
        int extraFrames = 2;
        while (!glfwWindowShouldClose(app.window)) {
            if (extraFrames > 0) {
                glfwPollEvents();
                --extraFrames;
            } else if (ImGui::GetIO().WantTextInput) {
                glfwWaitEventsTimeout(0.5); // keep the text cursor blinking
                extraFrames = 1;
            } else {
                glfwWaitEvents();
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
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    appHolder.reset(); // releases the viewport's buffers while the context is current
    glfwDestroyWindow(window);
    glfwTerminate();
    return code;
}
