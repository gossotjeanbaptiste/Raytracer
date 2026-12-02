// Raytracer scene editor: OpenGL preview of a .cfg scene (GPU rasterisation, cheap),
// the raytracer itself runs on the CPU, on demand, in the "Rendu" tab.
//
//   raytracer_editor [scene.cfg]
//   raytracer_editor scene.cfg --screenshot out.ppm [--ui] [--select 3/0] [--gizmo move|rotate|scale]
//                    [--tab render] [--render] [--show-render]        (offscreen capture, for tests)
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include "editor/document.hpp"
#include "editor/editing.hpp"
#include "editor/filedialog.hpp"
#include "editor/gl.hpp"
#include "editor/icon.hpp"
#include "editor/orbitcamera.hpp"
#include "editor/renderjob.hpp"
#include "editor/sceneview.hpp"
#include "editor/viewport.hpp"
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <thread>

using namespace Editor;
using Math::Matrix4;
using Math::Point3D;
using Math::Vector3D;

namespace {
    const float LEFT_PANEL_WIDTH = 300.0f;   // at 100 % interface scale
    const float RIGHT_PANEL_WIDTH = 390.0f;
    const float BASE_FONT_SIZE = 17.0f;
    // Interface scale presets (like a game's "GUI scale"); 0 = automatic
    const float SCALE_PRESETS[] = {0.0f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f, 2.5f, 3.0f};
    const int SCALE_PRESET_COUNT = 8;
    const double PI = 3.14159265358979323846;

    double now()
    {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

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

    double dot3(const double a[3], const double b[3])
    {
        return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    }

    // Rotation of `angle` radians around a unit axis (Rodrigues).
    Matrix4 axisRotation(const Vector3D &a, double angle)
    {
        double c = std::cos(angle), s = std::sin(angle), k = 1 - c;
        Matrix4 r;
        r.m[0][0] = c + a.x * a.x * k;       r.m[0][1] = a.x * a.y * k - a.z * s; r.m[0][2] = a.x * a.z * k + a.y * s;
        r.m[1][0] = a.y * a.x * k + a.z * s; r.m[1][1] = c + a.y * a.y * k;       r.m[1][2] = a.y * a.z * k - a.x * s;
        r.m[2][0] = a.z * a.x * k - a.y * s; r.m[2][1] = a.z * a.y * k + a.x * s; r.m[2][2] = c + a.z * a.z * k;
        return r;
    }

    Matrix4 linearOnly(Matrix4 m)
    {
        m.m[0][3] = m.m[1][3] = m.m[2][3] = 0.0;
        return m;
    }

    std::string pathToString(const NodePath &p)
    {
        std::string s;
        for (std::size_t i = 0; i < p.size(); ++i)
            s += (i ? "/" : "") + std::to_string(p[i]);
        return s;
    }

    NodePath pathFromString(const std::string &s)
    {
        NodePath p;
        std::stringstream in(s);
        for (std::string part; std::getline(in, part, '/');)
            if (!part.empty())
                p.push_back(std::stoi(part));
        return p;
    }

    struct Gizmo {
        enum Mode { Move = 0, Rotate = 1, Scale = 2 } mode = Move;
        bool visible = false;
        int hover = -1;            // 0..2 axis, 3 centre
        int active = -1;
        // Frame of the selected node (world space)
        double pivot[3] = {0, 0, 0};
        double axes[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        double length = 1.0;
        bool canRotateScale = false;
        std::string why;
        // Drag state
        double startPivot[3] = {0, 0, 0};
        double startAxes[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        Document startDoc;
        NodePath path;
        double startParam = 0.0;
        double startPoint[3] = {0, 0, 0};
        float startMouseDistance = 1.0f;
        Matrix4 startRotation;
        Vector3D startScale;
    };

    enum class Confirm { None, Open, Reload, Quit };
    void loadFont(float size);

    const double ANIMATION_SPEEDS[] = {0.25, 0.5, 1.0, 2.0, 4.0};
    const char *const ANIMATION_SPEED_LABELS[] = {"x0.25", "x0.5", "x1", "x2", "x4"};
    const int ANIMATION_SPEED_COUNT = 5;

    struct App {
        GLFWwindow *window = nullptr;
        Document doc;
        SceneView view;
        MeshCache cache;
        Viewport viewport;
        OrbitCamera camera;
        std::optional<NodePath> selected;
        std::vector<Document> undoStack, redoStack;
        std::optional<Document> gesture;  // document before the current widget gesture
        bool dirty = false;
        std::string validation;           // engine parser messages for the current document
        std::string message;
        bool messageIsError = false;
        std::string gpuName;
        bool dedicatedGpu = false;
        double lastFrameMs = 0.0;
        std::string pendingOpen;
        bool browseRequested = false; // "Ouvrir...": file dialog shown by the main loop, outside the ImGui frame
        Confirm confirm = Confirm::None;
        std::string confirmTarget;
        char pathBuffer[1024] = {0};
        bool forceRenderTab = false;

        // Interface scale and visibility
        int scaleChoice = 0;              // index in SCALE_PRESETS (0 = automatic)
        float uiScale = 0.0f;             // scale currently applied (fonts + style)
        bool uiHidden = false;            // F1: only the 3D view
        int gpuModeChoice = 0;            // viewport rendering: 0 auto, 1 économe, 2 qualité
        std::string settingsPath;         // editor_settings.ini next to the executable

        // Render tab
        ProgressiveRenderer renderer;
        GLuint renderTexture = 0;
        std::vector<unsigned char> renderPixels;
        int renderWidth = 0, renderHeight = 0;
        std::uint64_t renderVersion = ~0ull;
        bool showRender = false;
        bool autoRender = false;
        bool renderPending = false;
        double lastEditTime = 0.0;
        int renderThreads = 4;
        float renderScale = 0.5f;
        int renderCamera = 0;             // 0 file camera, 1 current view
        bool pauseWhenUnfocused = true;
        bool focused = true;
        bool iconified = false;
        char exportPath[512] = "render.ppm";
        std::string renderMessage;

        // Animation ("animate:" lines): the scene is shown at animTime
        AnimationInfo anim;
        double animTime = 0.0;
        bool playing = false;
        double lastTick = 0.0;            // wall clock of the previous playback step
        int speedChoice = 2;              // index in ANIMATION_SPEEDS
        bool loopAnimation = true;
        // Deformations ("animate: morph") are re-meshed in the background during playback.
        // The cache is declared first so that it is destroyed after the job (which writes into it).
        MeshCache morphCache;             // used only by the background job
        std::future<SceneView> morphJob;
        int morphSwaps = 0;               // re-meshed deformations swapped in (statistics)
        bool scrubPreview = false;        // the time slider is being dragged

        // Viewport interaction
        float vx = 0, vy = 0, vw = 1, vh = 1;
        Gizmo gizmo;
        bool pressInViewport = false;
        bool pressOnGizmo = false;
        ImVec2 pressPos;
        bool dragged = false;

        // ---------------- Interface scale ----------------

        float autoScale() const
        {
            float xs = 1.0f, ys = 1.0f;
            glfwGetWindowContentScale(window, &xs, &ys);
            float byHeight = 1.0f;
            if (const GLFWvidmode *mode = glfwGetVideoMode(glfwGetPrimaryMonitor()))
                byHeight = std::round(mode->height / 1080.0f * 4.0f) / 4.0f; // 1400 px -> 1.25
            return std::clamp(std::max(xs, byHeight), 1.0f, 3.0f);
        }

        float targetScale() const
        {
            return scaleChoice == 0 ? autoScale() : SCALE_PRESETS[scaleChoice];
        }

        float px(float value) const
        {
            return value * uiScale;
        }

        // Side panels grow with the interface scale but keep at least ~45 % of the window for the view.
        float leftWidth() const
        {
            return std::min(px(LEFT_PANEL_WIDTH), ImGui::GetIO().DisplaySize.x * 0.24f);
        }

        float rightWidth() const
        {
            return std::min(px(RIGHT_PANEL_WIDTH), ImGui::GetIO().DisplaySize.x * 0.31f);
        }

        // Rebuilds the font atlas and the style when the scale changes (between two frames).
        void applyUiScale()
        {
            float target = targetScale();
            if (std::abs(target - uiScale) < 1e-4f)
                return;
            uiScale = target;
            ImGuiIO &io = ImGui::GetIO();
            io.Fonts->Clear();
            loadFont(std::round(BASE_FONT_SIZE * uiScale));
            ImGui_ImplOpenGL3_DestroyFontsTexture();
            ImGui_ImplOpenGL3_CreateFontsTexture();
            ImGuiStyle style;
            ImGui::StyleColorsDark(&style);
            style.ScaleAllSizes(uiScale);
            ImGui::GetStyle() = style;
        }

        void setScaleChoice(int choice)
        {
            scaleChoice = std::clamp(choice, 0, SCALE_PRESET_COUNT - 1);
            saveSettings();
        }

        static const char *gpuModeKey(int choice)
        {
            return choice == 1 ? "economy" : choice == 2 ? "quality" : "auto";
        }

        void loadSettings()
        {
            std::ifstream in(settingsPath);
            for (std::string line; std::getline(in, line);) {
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                if (line.rfind("ui_scale=", 0) == 0) {
                    std::string value = line.substr(9);
                    scaleChoice = 0;
                    for (int i = 1; i < SCALE_PRESET_COUNT; ++i)
                        if (value == formatNumber(SCALE_PRESETS[i]))
                            scaleChoice = i;
                } else if (line.rfind("gpu_mode=", 0) == 0) {
                    std::string value = line.substr(9);
                    gpuModeChoice = value == "economy" ? 1 : value == "quality" ? 2 : 0;
                }
            }
        }

        // Rewrites every setting (so changing one never erases the others).
        void saveSettings() const
        {
            if (settingsPath.empty())
                return;
            std::ofstream out(settingsPath);
            out << "ui_scale=" << (scaleChoice == 0 ? std::string("auto") : formatNumber(SCALE_PRESETS[scaleChoice])) << "\n";
            out << "gpu_mode=" << gpuModeKey(gpuModeChoice) << "\n";
        }

        // Auto = qualité on a dedicated GPU, économe otherwise; both can be forced.
        bool qualityWanted() const
        {
            return gpuModeChoice == 2 || (gpuModeChoice == 0 && dedicatedGpu);
        }

        std::string gpuModeLabel(int choice) const
        {
            if (choice == 1)
                return "Économe";
            if (choice == 2)
                return "Qualité";
            return std::string("Auto (") + (dedicatedGpu ? "Qualité" : "Économe") + ")";
        }

        std::string scaleLabel(int choice) const
        {
            if (choice == 0)
                return "Auto (" + std::to_string(int(std::lround(autoScale() * 100))) + " %)";
            return std::to_string(int(std::lround(SCALE_PRESETS[choice] * 100))) + " %";
        }

        // ---------------- Document changes ----------------

        void rebuild()
        {
            if (morphJob.valid())
                morphJob.wait(); // its result belongs to the previous view: dropped below
            morphJob = std::future<SceneView>();
            anim = animationInfo(doc);
            if (!anim.animated) {
                playing = false;
                animTime = 0.0;
            }
            // Coarser deforming fractals while they change at every frame (playback, time slider)
            view = buildSceneView(doc, cache, animTime, (playing || scrubPreview) && anim.morphs);
            viewport.upload(view);
            if (selected && !findNode(doc, *selected))
                selected.reset();
        }

        void validate()
        {
            std::string error;
            validation = validateSceneText(doc.serialize(), doc.path, error) ? std::string() : error;
        }

        void edited()
        {
            dirty = true;
            validate();
            lastEditTime = now();
            renderPending = autoRender;
            updateTitle();
        }

        // Snapshot taken before the first modification of a gesture (drag, typing, click).
        void ensureSnapshot()
        {
            if (!gesture)
                gesture = doc;
        }

        void endGesture()
        {
            if (!gesture)
                return;
            if (gesture->serialize() != doc.serialize()) {
                undoStack.push_back(std::move(*gesture));
                if (undoStack.size() > 100)
                    undoStack.erase(undoStack.begin());
                redoStack.clear();
                edited();
            }
            gesture.reset();
        }

        // After a widget: start / end the gesture around it.
        void trackItem()
        {
            if (ImGui::IsItemActivated())
                ensureSnapshot();
            if (ImGui::IsItemDeactivated())
                endGesture();
        }

        void undo()
        {
            if (undoStack.empty())
                return;
            redoStack.push_back(doc);
            doc = std::move(undoStack.back());
            undoStack.pop_back();
            rebuild();
            edited();
        }

        void redo()
        {
            if (redoStack.empty())
                return;
            undoStack.push_back(doc);
            doc = std::move(redoStack.back());
            redoStack.pop_back();
            rebuild();
            edited();
        }

        void updateTitle()
        {
            std::string title = "Raytracer - éditeur - " + (doc.path.empty() ? std::string("(aucune scène)") : doc.path);
            if (dirty)
                title += " *";
            glfwSetWindowTitle(window, title.c_str());
        }

        // ---------------- Files ----------------

        void resetCamera()
        {
            if (view.camera.valid) {
                double focus = 5.0;
                if (view.bounds.min.x <= view.bounds.max.x) {
                    Point3D c = view.bounds.center();
                    double d[3] = {c.x - view.camera.position[0], c.y - view.camera.position[1], c.z - view.camera.position[2]};
                    focus = dot3(d, view.camera.forward);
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
            bool reloading = !doc.path.empty() && path == doc.path;
            Document loaded;
            std::string error;
            if (!Document::load(path, loaded, error)) {
                message = "Impossible d'ouvrir " + path + " :\n" + error;
                messageIsError = true;
                return false;
            }
            renderer.cancel();
            doc = std::move(loaded);
            cache.clear();
            playing = false;
            animTime = 0.0;
            viewport.releaseTextures();
            undoStack.clear();
            redoStack.clear();
            gesture.reset();
            dirty = false;
            selected.reset();
            rebuild();
            validate();
            resetCamera();
            std::snprintf(pathBuffer, sizeof(pathBuffer), "%s", path.c_str());
            char clock[16] = "";
            std::time_t t = std::time(nullptr);
            std::strftime(clock, sizeof(clock), "%H:%M:%S", std::localtime(&t));
            message = std::string(reloading ? "Scène rechargée" : "Scène chargée") + " (" + clock + ") : " + std::to_string(view.items.size()) + " objets, " + std::to_string(view.triangleCount) + " triangles";
            for (const std::string &w : view.warnings)
                message += "\nAvertissement : " + w;
            messageIsError = false;
            showRender = false;
            renderPixels.clear();
            updateTitle();
            return true;
        }

        bool save()
        {
            if (doc.path.empty())
                return false;
            std::string error;
            if (doc.save(doc.path, error)) {
                dirty = false;
                message = "Enregistré : " + doc.path;
                messageIsError = false;
                updateTitle();
                return true;
            }
            message = "Échec de l'enregistrement (le fichier n'a pas été modifié) :\n" + error;
            messageIsError = true;
            return false;
        }

        void requestOpen(const std::string &path, Confirm kind)
        {
            if (dirty) {
                confirm = kind;
                confirmTarget = path;
            } else {
                pendingOpen = path;
            }
        }

        Node *selectedNode()
        {
            return selected ? findNode(doc, *selected) : nullptr;
        }

        // ---------------- Scene tree (left panel) ----------------

        void tree(const std::vector<Node> &nodes, const NodePath &parent)
        {
            for (std::size_t i = 0; i < nodes.size(); ++i) {
                const Node &n = nodes[i];
                if (n.kind == NodeKind::Orphan)
                    continue;
                NodePath path = parent;
                path.push_back(static_cast<int>(i));
                ImGui::PushID(static_cast<int>(i));
                bool container = (n.kind == NodeKind::Group || n.kind == NodeKind::Include) && !n.children.empty();
                ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
                if (!container)
                    flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
                if (selected && *selected == path)
                    flags |= ImGuiTreeNodeFlags_Selected;
                if (selected && isPrefix(path, *selected) && path != *selected)
                    ImGui::SetNextItemOpen(true, ImGuiCond_Once);
                bool dim = n.readOnly || n.kind == NodeKind::Setting || n.kind == NodeKind::Light;
                if (dim)
                    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
                bool openNode = ImGui::TreeNodeEx("node", flags, "%s", n.label().c_str());
                if (dim)
                    ImGui::PopStyleColor();
                if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
                    selected = path;
                if (container && openNode) {
                    tree(n.children, path);
                    ImGui::TreePop();
                }
                ImGui::PopID();
            }
        }

        void addMenu()
        {
            if (ImGui::Button("Ajouter..."))
                ImGui::OpenPopup("add");
            if (ImGui::BeginPopup("add")) {
                Point3D at(camera.target[0], camera.target[1], camera.target[2]);
                std::string chosen;
                ImGui::TextDisabled("Primitives");
                for (const std::string &t : primitiveTypes())
                    if (ImGui::MenuItem(t.c_str()))
                        chosen = t;
                ImGui::Separator();
                ImGui::TextDisabled("Lumières");
                for (const std::string &t : lightTypes())
                    if (ImGui::MenuItem(t.c_str()))
                        chosen = t;
                ImGui::Separator();
                if (ImGui::MenuItem("group (groupe vide)"))
                    chosen = "group";
                if (!chosen.empty() && !doc.path.empty()) {
                    ensureSnapshot();
                    selected = insertNode(doc, selected ? *selected : NodePath(), makeNode(chosen, at, doc.path));
                    rebuild();
                    endGesture();
                }
                ImGui::EndPopup();
            }
        }

        void duplicateSelected()
        {
            if (!selected || isReadOnly(doc, *selected))
                return;
            ensureSnapshot();
            NodePath p = duplicateNode(doc, *selected);
            if (!p.empty())
                selected = p;
            rebuild();
            endGesture();
        }

        void deleteSelected()
        {
            if (!selected || isReadOnly(doc, *selected))
                return;
            ensureSnapshot();
            removeNode(doc, *selected);
            selected.reset();
            rebuild();
            endGesture();
        }

        void leftPanel(float height)
        {
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(ImVec2(leftWidth(), height - statusHeight()));
            ImGui::Begin("Scène", nullptr, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse);
            ImGui::TextUnformatted("Fichier (.cfg)");
            ImGui::SetNextItemWidth(-1);
            bool enter = ImGui::InputText("##path", pathBuffer, sizeof(pathBuffer), ImGuiInputTextFlags_EnterReturnsTrue);
            if (enter)
                requestOpen(pathBuffer, Confirm::Open);
            if (ImGui::Button("Ouvrir..."))
                browseRequested = true;
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Choisir un fichier .cfg (ou taper son chemin ci-dessus puis Entrée)");
            ImGui::SameLine();
            ImGui::BeginDisabled(doc.path.empty());
            if (ImGui::Button("Recharger"))
                requestOpen(doc.path, Confirm::Reload);
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("Relire le fichier depuis le disque (après une modification dans un autre éditeur)");
            ImGui::SameLine();
            if (ImGui::Button(dirty ? "Enregistrer *" : "Enregistrer"))
                save();
            if (!message.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, messageIsError ? ImVec4(1.0f, 0.45f, 0.4f, 1.0f) : ImVec4(0.6f, 0.85f, 0.6f, 1.0f));
                ImGui::TextWrapped("%s", message.c_str());
                ImGui::PopStyleColor();
            }
            ImGui::Separator();
            ImGui::BeginDisabled(doc.path.empty());
            addMenu();
            ImGui::SameLine();
            bool canEdit = selected && !isReadOnly(doc, *selected);
            ImGui::BeginDisabled(!canEdit);
            if (ImGui::Button("Dupliquer"))
                duplicateSelected();
            ImGui::SameLine();
            if (ImGui::Button("Supprimer"))
                deleteSelected();
            ImGui::EndDisabled();
            ImGui::BeginDisabled(undoStack.empty());
            if (ImGui::Button("Annuler"))
                undo();
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(redoStack.empty());
            if (ImGui::Button("Rétablir"))
                redo();
            ImGui::EndDisabled();
            ImGui::EndDisabled();
            ImGui::Separator();
            ImGui::BeginChild("tree");
            tree(doc.roots, {});
            ImGui::EndChild();
            ImGui::End();
        }

        // ---------------- Inspector ----------------

        // Number editor bound to arguments [offset, offset + count) of a line.
        bool numbers(const char *label, Line &line, std::size_t offset, int count, double speed, double min, double max,
            bool integer = false)
        {
            if (offset + count > line.args.size())
                return false;
            double v[12];
            for (int k = 0; k < count; ++k) {
                // Only the edited arguments are parsed (an obj: line starts with a file path)
                try {
                    v[k] = std::stod(line.args[offset + k]);
                } catch (const std::exception &) {
                    return false;
                }
            }
            bool changed = ImGui::DragScalarN(label, ImGuiDataType_Double, v, count, float(speed), &min, &max,
                integer ? "%.0f" : "%.4g");
            trackItem();
            if (changed) {
                ensureSnapshot();
                bool any = false;
                for (int k = 0; k < count; ++k)
                    any |= setArgNumber(line, offset + k, integer ? std::round(v[k]) : v[k]);
                if (any)
                    rebuild();
            }
            return changed;
        }

        bool color(const char *label, Line &line, std::size_t offset)
        {
            if (offset + 3 > line.args.size())
                return false;
            float c[3];
            for (int k = 0; k < 3; ++k) {
                try {
                    c[k] = float(std::stod(line.args[offset + k]) / 255.0);
                } catch (const std::exception &) {
                    return false;
                }
            }
            bool changed = ImGui::ColorEdit3(label, c);
            trackItem();
            if (changed) {
                ensureSnapshot();
                bool any = false;
                for (int k = 0; k < 3; ++k)
                    any |= setArgNumber(line, offset + k, std::round(std::clamp(c[k], 0.0f, 1.0f) * 255.0)); // integers 0..255
                if (any)
                    rebuild();
            }
            return changed;
        }

        // Text argument (file path, host): applied when the field loses focus.
        void textArg(const char *label, Line &line, std::size_t index)
        {
            if (index >= line.args.size())
                return;
            char buffer[512];
            std::snprintf(buffer, sizeof(buffer), "%s", line.args[index].c_str());
            ImGui::InputText(label, buffer, sizeof(buffer));
            if (ImGui::IsItemDeactivatedAfterEdit() && buffer[0] != '\0' && line.args[index] != buffer
                && std::strchr(buffer, ' ') == nullptr) {
                ensureSnapshot();
                line.args[index] = buffer;
                line.markEdited();
                cache.clear();
                rebuild();
                endGesture();
            }
        }

        void headFields(Node &node)
        {
            Line &head = node.head;
            std::size_t off = numberOffset(node);
            if (node.kind == NodeKind::Obj || node.kind == NodeKind::Include)
                textArg(node.kind == NodeKind::Obj ? "Fichier .obj" : "Scène importée", head, 0);
            if (node.type() == "cluster") {
                textArg("Hôte", head, 0);
                numbers("Port", head, 1, 1, 1, 1, 65535, true);
                return;
            }
            if (node.type() == "antialiasing") {
                bool adaptive = !head.args.empty() && head.args[0] == "adaptive";
                int mode = adaptive ? 1 : 0;
                if (ImGui::Combo("Mode", &mode, "Suréchantillonnage N x N\0Adaptatif\0")) {
                    ensureSnapshot();
                    head.args = mode == 1 ? std::vector<std::string>{"adaptive", "2", "16"} : std::vector<std::string>{"2"};
                    head.markEdited();
                    rebuild();
                    endGesture();
                }
                if (head.args.empty())
                    return;
                if (head.args[0] == "adaptive") {
                    std::vector<double> v;
                    if (lineNumbers(head, v, 1) && v.size() == 2) {
                        Line tmp = head; // numbers() works on numeric lines: edit a copy without the keyword
                        tmp.args.erase(tmp.args.begin());
                        bool c1 = numbers("Profondeur", tmp, 0, 1, 0.05, 1, 6, true);
                        bool c2 = numbers("Seuil", tmp, 1, 1, 0.2, 1, 255);
                        if (c1 || c2) {
                            head.args = {"adaptive", tmp.args[0], tmp.args[1]};
                            head.markEdited();
                        }
                    }
                } else {
                    numbers("N", head, 0, 1, 0.05, 1, 16, true);
                }
                return;
            }
            std::string usage = usageOf(node);
            for (const Field &f : fieldsFromUsage(usage)) {
                std::size_t index = off + f.first;
                int count = f.kind == Field::Vec3 || f.kind == Field::Color ? 3 : 1;
                ImGui::PushID(int(f.first));
                bool present = index + count <= head.args.size();
                if (f.optional) {
                    bool enabled = present;
                    if (ImGui::Checkbox(("##opt" + f.label).c_str(), &enabled)) {
                        ensureSnapshot();
                        if (enabled) {
                            while (head.args.size() < index)
                                head.args.push_back("0");
                            for (int k = 0; k < count; ++k)
                                head.args.push_back(f.label.find("alpha") != std::string::npos ? "1" : "0");
                        } else {
                            head.args.resize(index);
                        }
                        head.markEdited();
                        rebuild();
                        endGesture();
                        present = enabled;
                    }
                    ImGui::SameLine();
                    if (!present) {
                        ImGui::TextDisabled("%s (désactivé)", f.label.c_str());
                        ImGui::PopID();
                        continue;
                    }
                }
                if (present) {
                    if (f.kind == Field::Color)
                        color(f.label.c_str(), head, index);
                    else
                        numbers(f.label.c_str(), head, index, count, f.speed, f.kind == Field::Vec3 ? -1e9 : f.min,
                            f.kind == Field::Vec3 ? 1e9 : f.max, f.kind == Field::Integer);
                }
                ImGui::PopID();
            }
            if (node.type() == "camera") {
                if (ImGui::Button("Prendre la vue actuelle")) {
                    std::vector<double> v;
                    lineNumbers(head, v);
                    ensureSnapshot();
                    head.args = camera.cameraArgs(v.size() > 4 ? int(v[4]) : 1920, v.size() > 5 ? int(v[5]) : 1080);
                    head.markEdited();
                    rebuild();
                    endGesture();
                    resetCamera();
                }
                ImGui::SameLine();
                if (ImGui::Button("Voir par cette caméra"))
                    resetCamera();
            }
        }

        void prefixLine(Node &node, std::size_t i)
        {
            Line &l = node.prefix[i];
            ImGui::PushID(int(i));
            static const char *transformKinds[] = {"rotate", "translate", "scale", "shear", "matrix"};
            static const char *materialKinds[] = {"reflection", "refraction", "phong", "chessboard", "perlin", "texture", "normalmap"};
            static const char *animateKinds[] = {"rotate", "translate", "oscillate", "swing", "pulse", "morph"};
            bool isTransform = l.command == "transform";
            bool isAnimate = l.command == "animate";
            const char *const *kinds = isTransform ? transformKinds : isAnimate ? animateKinds : materialKinds;
            int kindCount = isTransform ? 5 : isAnimate ? (node.kind == NodeKind::Primitive ? 6 : 5) : 7;
            int current = 0;
            for (int k = 0; k < kindCount; ++k)
                if (!l.args.empty() && l.args[0] == kinds[k])
                    current = k;
            ImGui::SetNextItemWidth(px(130));
            if (ImGui::Combo(isTransform ? "##kindT" : isAnimate ? "##kindA" : "##kindM", &current, kinds, kindCount)) {
                ensureSnapshot();
                l.args = isAnimate && std::string(kinds[current]) == "morph" ? defaultMorphArgs(node)
                    : defaultPrefixArgs(l.command, kinds[current]);
                l.markEdited();
                cache.clear();
                rebuild();
                endGesture();
            }
            ImGui::SameLine();
            ImGui::TextDisabled(isTransform ? "transformation" : isAnimate ? "animation" : "matériau");
            ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - ImGui::GetFrameHeight());
            bool remove = ImGui::SmallButton("x");
            Line numeric = l; // numbers() edits numeric arguments: work on the values after the keyword
            numeric.args.erase(numeric.args.begin());
            const std::string kind = l.args.empty() ? "" : l.args[0];
            bool changed = false;
            auto num = [&](const char *label, std::size_t off, int n, double speed, double mn, double mx) {
                changed |= numbers(label, numeric, off, n, speed, mn, mx);
            };
            auto col = [&](const char *label, std::size_t off) { changed |= color(label, numeric, off); };
            if (isAnimate) {
                if (kind == "rotate")
                    num("Vitesse (°/s)", 0, 3, 0.5, -1e9, 1e9);
                else if (kind == "translate")
                    num("Vitesse (/s)", 0, 3, 0.01, -1e9, 1e9);
                else if (kind == "oscillate") {
                    num("Amplitude", 0, 3, 0.01, -1e9, 1e9);
                    num("Période (s)", 3, 1, 0.01, 0.01, 1e9);
                } else if (kind == "swing") {
                    num("Angles max (°)", 0, 3, 0.5, -1e9, 1e9);
                    num("Période (s)", 3, 1, 0.01, 0.01, 1e9);
                } else if (kind == "pulse") {
                    num("Amplitude", 0, 1, 0.005, -0.95, 0.95);
                    num("Période (s)", 1, 1, 0.01, 0.01, 1e9);
                } else if (kind == "morph") {
                    // "morph PARAM VALUE PERIOD": the parameter is chosen among the object's numbers
                    std::vector<std::string> params;
                    std::istringstream in(usageOf(node));
                    for (std::string tok; in >> tok;)
                        params.push_back(tok.front() == '[' ? tok.substr(1, tok.size() - 2) : tok);
                    std::string currentParam = l.args.size() > 1 ? l.args[1] : "";
                    if (ImGui::BeginCombo("Paramètre", currentParam.c_str())) {
                        for (const std::string &param : params)
                            if (ImGui::Selectable(param.c_str(), param == currentParam) && l.args.size() > 1) {
                                ensureSnapshot();
                                l.args[1] = param;
                                l.markEdited();
                                rebuild();
                                endGesture();
                            }
                        ImGui::EndCombo();
                    }
                    Line values = l; // numbers after "morph PARAM"
                    values.args.erase(values.args.begin(), values.args.begin() + std::min<std::size_t>(2, values.args.size()));
                    bool c = numbers("Valeur visée", values, 0, 1, 0.01, -1e9, 1e9);
                    c |= numbers("Période (s)", values, 1, 1, 0.01, 0.01, 1e9);
                    if (c) {
                        for (std::size_t k = 0; k < values.args.size(); ++k)
                            l.args[2 + k] = values.args[k];
                        l.markEdited();
                        rebuild();
                    }
                }
            } else if (kind == "rotate")
                num("Angles (°)", 0, 3, 0.5, -1e9, 1e9);
            else if (kind == "translate")
                num("Déplacement", 0, 3, 0.01, -1e9, 1e9);
            else if (kind == "scale")
                num("Facteurs", 0, 3, 0.005, -1e9, 1e9);
            else if (kind == "shear") {
                num("xy xz yx", 0, 3, 0.005, -1e9, 1e9);
                num("yz zx zy", 3, 3, 0.005, -1e9, 1e9);
            } else if (kind == "matrix") {
                num("Ligne 1", 0, 3, 0.005, -1e9, 1e9);
                num("Ligne 2", 3, 3, 0.005, -1e9, 1e9);
                num("Ligne 3", 6, 3, 0.005, -1e9, 1e9);
                if (numeric.args.size() >= 12)
                    num("Translation", 9, 3, 0.01, -1e9, 1e9);
            } else if (kind == "reflection")
                num("Réflexion", 0, 1, 0.005, 0, 1);
            else if (kind == "refraction")
                num("Indice", 0, 1, 0.005, 1, 5);
            else if (kind == "phong") {
                num("Spéculaire", 0, 1, 0.01, 0, 10);
                num("Brillance", 1, 1, 1, 1, 10000);
            } else if (kind == "chessboard" || kind == "perlin") {
                col("Couleur A", 0);
                col("Couleur B", 3);
                num(kind == "chessboard" ? "Taille des cases" : "Échelle", 6, 1, 0.005, 0.0001, 1e9);
            } else if (kind == "texture" || kind == "normalmap") {
                textArg("Image (.ppm)", l, 1);
                int mapping = l.args.size() > 2 ? (l.args[2] == "spherical" ? 1 : l.args[2] == "cylindrical" ? 2 : 0) : 0;
                if (ImGui::Combo("Projection", &mapping, "planar\0spherical\0cylindrical\0") && l.args.size() > 2) {
                    ensureSnapshot();
                    l.args[2] = mapping == 1 ? "spherical" : mapping == 2 ? "cylindrical" : "planar";
                    l.markEdited();
                    rebuild();
                    endGesture();
                }
                Line nums = l; // numbers after "kind file mapping"
                nums.args.erase(nums.args.begin(), nums.args.begin() + std::min<std::size_t>(3, nums.args.size()));
                bool c = numbers("Échelle UV", nums, 0, 1, 0.005, 0.0001, 1e9);
                if (kind == "normalmap")
                    c |= numbers("Force", nums, 1, 1, 0.01, 0, 10);
                if (c) {
                    for (std::size_t k = 0; k < nums.args.size(); ++k)
                        l.args[3 + k] = nums.args[k];
                    l.markEdited();
                    rebuild();
                }
            }
            if (changed) {
                for (std::size_t k = 0; k < numeric.args.size(); ++k)
                    l.args[1 + k] = numeric.args[k];
                l.markEdited();
                rebuild();
            }
            ImGui::PopID();
            if (remove) {
                ensureSnapshot();
                node.prefix.erase(node.prefix.begin() + long(i));
                rebuild();
                endGesture();
            }
        }

        void addPrefixMenu(Node &node, const char *command, const char *button,
            std::initializer_list<const char *> kinds)
        {
            if (ImGui::Button(button))
                ImGui::OpenPopup(command);
            if (ImGui::BeginPopup(command)) {
                for (const char *k : kinds)
                    if (ImGui::MenuItem(k)) {
                        ensureSnapshot();
                        Line l;
                        l.command = command;
                        l.args = std::string(command) == "animate" && std::string(k) == "morph" ? defaultMorphArgs(node)
                            : defaultPrefixArgs(command, k);
                        node.prefix.push_back(l);
                        rebuild();
                        endGesture();
                    }
                ImGui::EndPopup();
            }
        }

        void inspector()
        {
            Node *node = selectedNode();
            if (!validation.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.45f, 0.4f, 1.0f));
                ImGui::TextWrapped("Le raytracer refuse la scène actuelle :\n%s", validation.c_str());
                ImGui::PopStyleColor();
                ImGui::Separator();
            }
            if (!node) {
                ImGui::TextWrapped("Sélectionnez un objet (dans la liste ou par un clic dans la vue).");
                return;
            }
            ImGui::Text("%s", node->label().c_str());
            ImGui::TextDisabled("%s, ligne %d", std::filesystem::path(node->sourceFile).filename().string().c_str(),
                node->head.lineNumber);
            bool readOnly = node->readOnly;
            if (readOnly)
                ImGui::TextColored(ImVec4(1, 0.8f, 0.4f, 1), "Objet d'un fichier importé : modifiez l'include ou ce fichier.");
            ImGui::Separator();
            ImGui::BeginDisabled(readOnly);
            ImGui::PushItemWidth(-px(130));
            headFields(*node);
            node = selectedNode(); // headFields may rebuild: re-resolve
            if (node && node->kind != NodeKind::Setting && node->kind != NodeKind::Light) {
                ImGui::Separator();
                ImGui::TextUnformatted("Transformations et matériaux");
                for (std::size_t i = 0; node && i < node->prefix.size(); ++i) {
                    prefixLine(*node, i);
                    node = selectedNode();
                }
                if (node) {
                    addPrefixMenu(*node, "transform", "+ Transformation", {"rotate", "translate", "scale", "shear", "matrix"});
                    ImGui::SameLine();
                    addPrefixMenu(*node, "material", "+ Matériau",
                        {"reflection", "refraction", "phong", "chessboard", "perlin", "texture", "normalmap"});
                    ImGui::SameLine();
                    if (node->kind == NodeKind::Primitive)
                        addPrefixMenu(*node, "animate", "+ Animation", {"rotate", "translate", "oscillate", "swing", "pulse", "morph"});
                    else
                        addPrefixMenu(*node, "animate", "+ Animation", {"rotate", "translate", "oscillate", "swing", "pulse"});
                }
                if (node && animTime != 0.0 && selectionAnimated())
                    ImGui::TextDisabled("Objet animé : gizmo disponible à t = 0 (bouton Stop).");
                if (gizmo.visible && !gizmo.canRotateScale && !gizmo.why.empty())
                    ImGui::TextDisabled("Gizmo rotation / échelle indisponible : %s", gizmo.why.c_str());
            }
            ImGui::PopItemWidth();
            ImGui::EndDisabled();
            if (node) {
                ImGui::Separator();
                ImGui::TextDisabled("Texte enregistré :");
                for (const Line &p : node->prefix)
                    ImGui::TextWrapped("%s", p.text().c_str());
                ImGui::TextWrapped("%s", node->head.text().c_str());
            }
        }

        // ---------------- Animation ----------------

        void setPlaying(bool play)
        {
            if (play == playing || (play && !anim.animated))
                return;
            playing = play;
            lastTick = now();
            if (play && !loopAnimation && animTime >= anim.duration)
                animTime = 0.0;
            rebuild(); // full-resolution meshes again when the playback stops
        }

        void setAnimTime(double t, bool scrubbing = false)
        {
            animTime = std::clamp(t, 0.0, anim.duration);
            scrubPreview = scrubbing;
            rebuild();
            scrubPreview = false;
            renderPending = autoRender;
            lastEditTime = now();
        }

        // One playback step: called once per displayed frame while playing.
        void advanceAnimation()
        {
            if (!playing)
                return;
            double t = now();
            double dt = std::min(t - lastTick, 0.25) * ANIMATION_SPEEDS[speedChoice];
            lastTick = t;
            animTime += dt;
            if (animTime >= anim.duration) {
                if (loopAnimation) {
                    animTime = std::fmod(animTime, anim.duration);
                } else {
                    animTime = anim.duration;
                    playing = false;
                    rebuild(); // end of the playback: full-resolution meshes
                    return;
                }
            }
            // Rigid movements: only the matrices change (the GPU moves the objects)
            animateSceneView(doc, view, animTime);
            viewport.moved();
            if (anim.morphs)
                updateMorphs();
        }

        // Swaps in the deformed meshes computed in the background and starts the next ones.
        void updateMorphs()
        {
            if (morphJob.valid()) {
                if (morphJob.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
                    return;
                SceneView part = morphJob.get();
                bool replaced = false;
                for (DrawItem &item : part.items)
                    for (std::size_t i = 0; i < view.items.size(); ++i)
                        if (view.items[i].path == item.path && view.items[i].morphing) {
                            view.items[i] = std::move(item);
                            viewport.reupload(i);
                            replaced = true;
                            break;
                        }
                if (replaced) {
                    animateSceneView(doc, view, animTime); // the new items at the current time
                    ++morphSwaps;
                }
            }
            Document snapshot = doc;
            double t = animTime;
            morphCache.implicitMeshes.clear(); // one mesh per time: nothing worth keeping
            morphJob = std::async(std::launch::async, [this, snapshot = std::move(snapshot), t]() {
                return buildSceneView(snapshot, morphCache, t, true, true);
            });
        }

        // True if the node or one of its ancestors moves with the time: the gizmo, which edits
        // the rest pose, is then only shown at t = 0.
        bool selectionAnimated() const
        {
            if (!selected)
                return false;
            for (std::size_t depth = 1; depth <= selected->size(); ++depth) {
                const Node *n = findNode(doc, NodePath(selected->begin(), selected->begin() + long(depth)));
                if (n)
                    for (const Line &l : n->prefix)
                        if (l.command == "animate")
                            return true;
            }
            return false;
        }

        float timelineHeight() const
        {
            return ImGui::GetFrameHeight() + ImGui::GetStyle().WindowPadding.y * 2.0f;
        }

        void timeline()
        {
            if (!anim.animated)
                return;
            float height = timelineHeight();
            ImGui::SetNextWindowPos(ImVec2(vx + px(8), vy + vh - height - px(8)));
            ImGui::SetNextWindowSize(ImVec2(std::max(px(100), vw - px(16)), height));
            ImGui::SetNextWindowBgAlpha(0.7f);
            ImGui::Begin("timeline", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove
                | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing);
            if (ImGui::Button(playing ? "Pause" : "Lecture", ImVec2(px(80), 0)))
                setPlaying(!playing);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Espace : lecture / pause");
            ImGui::SameLine();
            if (ImGui::Button("Stop")) {
                playing = false;
                setAnimTime(0.0);
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Revient à t = 0 (position de repos, celle que le gizmo modifie)");
            ImGui::SameLine();
            char label[64];
            std::snprintf(label, sizeof(label), "%.2f / %.2f s", animTime, anim.duration);
            float speedWidth = px(80), loopWidth = ImGui::CalcTextSize("Boucle").x + ImGui::GetFrameHeight() + px(16);
            ImGui::SetNextItemWidth(std::max(px(60), ImGui::GetContentRegionAvail().x - speedWidth - loopWidth
                - ImGui::GetStyle().ItemSpacing.x * 2));
            float t = float(animTime);
            if (ImGui::SliderFloat("##time", &t, 0.0f, float(anim.duration), label)) {
                playing = false;
                setAnimTime(t, true);
            }
            if (ImGui::IsItemDeactivated() && anim.morphs)
                rebuild(); // full-resolution meshes once the slider is released
            ImGui::SameLine();
            ImGui::SetNextItemWidth(speedWidth);
            if (ImGui::BeginCombo("##speed", ANIMATION_SPEED_LABELS[speedChoice])) {
                for (int i = 0; i < ANIMATION_SPEED_COUNT; ++i)
                    if (ImGui::Selectable(ANIMATION_SPEED_LABELS[i], i == speedChoice))
                        speedChoice = i;
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Vitesse de lecture");
            ImGui::SameLine();
            ImGui::Checkbox("Boucle", &loopAnimation);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip(anim.defined ? "Durée : ligne animation: de la scène"
                    : "Durée par défaut (4 s) : ajoutez une ligne « animation: DURÉE FPS » pour la changer");
            ImGui::End();
        }

        // ---------------- Render tab ----------------

        void startRender()
        {
            if (doc.path.empty())
                return;
            RenderRequest req;
            req.sceneText = doc.serialize();
            req.scenePath = doc.path;
            req.useViewCamera = renderCamera == 1 || !view.camera.valid;
            camera.basis(req.eye, req.right, req.up, req.forward);
            req.fov = camera.fov;
            req.resolutionScale = renderScale;
            req.threads = unsigned(renderThreads);
            req.time = animTime;
            std::string error;
            if (renderer.start(req, error)) {
                renderMessage.clear();
                renderVersion = ~0ull;
            } else {
                renderMessage = "Rendu impossible :\n" + error;
            }
            renderPending = false;
        }

        void updateRenderTexture()
        {
            int w = 0, h = 0;
            if (!renderer.copyIfChanged(renderPixels, w, h, renderVersion) || renderPixels.empty())
                return;
            renderWidth = w;
            renderHeight = h;
            if (!renderTexture)
                glGenTextures(1, &renderTexture);
            glBindTexture(GL_TEXTURE_2D, renderTexture);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGB, GL_UNSIGNED_BYTE, renderPixels.data());
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }

        void exportRender()
        {
            RenderStatus st = renderer.status();
            if (!st.finished || renderPixels.empty())
                return;
            std::ofstream out(exportPath, std::ios::binary);
            if (!out.is_open()) {
                renderMessage = std::string("Impossible d'écrire ") + exportPath;
                return;
            }
            out << "P6\n" << renderWidth << " " << renderHeight << "\n255\n";
            out.write(reinterpret_cast<const char *>(renderPixels.data()), std::streamsize(renderPixels.size()));
            renderMessage = std::string("Image exportée : ") + exportPath;
        }

        void renderTab()
        {
            unsigned hw = std::max(1u, std::thread::hardware_concurrency());
            ImGui::TextWrapped("Le raytracer tourne sur le CPU, seulement quand vous le demandez.");
            ImGui::RadioButton("Caméra du fichier", &renderCamera, 0);
            ImGui::SameLine();
            ImGui::RadioButton("Vue actuelle", &renderCamera, 1);
            int percent = int(std::lround(renderScale * 100));
            if (ImGui::SliderInt("Résolution", &percent, 10, 100, "%d %%"))
                renderScale = percent / 100.0f;
            ImGui::SameLine();
            ImGui::TextDisabled("(%d x %d)", int(std::lround((view.camera.valid ? view.camera.width : 1920) * renderScale)),
                int(std::lround((view.camera.valid ? view.camera.height : 1080) * renderScale)));
            ImGui::SliderInt("Threads", &renderThreads, 1, int(hw));
            ImGui::Checkbox("Rendu automatique 1,5 s après une modification", &autoRender);
            ImGui::Checkbox("Pause quand la fenêtre n'est pas active", &pauseWhenUnfocused);
            RenderStatus st = renderer.status();
            if (ImGui::Button(st.running ? "Relancer (F5)" : "Rendre (F5)"))
                startRender();
            ImGui::SameLine();
            ImGui::BeginDisabled(!st.running);
            if (ImGui::Button("Arrêter"))
                renderer.cancel();
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::Checkbox("Afficher dans la vue", &showRender);
            char overlay[128];
            if (st.passCount > 0)
                std::snprintf(overlay, sizeof(overlay), "passe %d/%d - %.1f s%s", st.pass, st.passCount, st.seconds,
                    st.paused && st.running ? " (en pause)" : st.finished ? " - terminé" : "");
            else
                std::snprintf(overlay, sizeof(overlay), "aucun rendu");
            ImGui::ProgressBar(float(st.progress), ImVec2(-1, 0), overlay);
            if (!renderMessage.empty())
                ImGui::TextWrapped("%s", renderMessage.c_str());
            if (renderTexture && renderWidth > 0) {
                float w = ImGui::GetContentRegionAvail().x;
                ImGui::Image(ImTextureID(static_cast<std::intptr_t>(renderTexture)), ImVec2(w, w * renderHeight / renderWidth));
            }
            ImGui::InputText("##export", exportPath, sizeof(exportPath));
            ImGui::SameLine();
            ImGui::BeginDisabled(!st.finished);
            if (ImGui::Button("Exporter (PPM)"))
                exportRender();
            ImGui::EndDisabled();
        }

        void rightPanel(float width, float height)
        {
            ImGui::SetNextWindowPos(ImVec2(width - rightWidth(), 0));
            ImGui::SetNextWindowSize(ImVec2(rightWidth(), height - statusHeight()));
            ImGui::Begin("Propriétés", nullptr, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse
                | ImGuiWindowFlags_NoTitleBar);
            if (ImGui::BeginTabBar("tabs")) {
                if (ImGui::BeginTabItem("Inspecteur")) {
                    inspector();
                    ImGui::EndTabItem();
                }
                if (ImGui::BeginTabItem("Rendu", nullptr, forceRenderTab ? ImGuiTabItemFlags_SetSelected : 0)) {
                    renderTab();
                    ImGui::EndTabItem();
                }
                forceRenderTab = false;
                ImGui::EndTabBar();
            }
            ImGui::End();
        }

        float statusHeight() const
        {
            return ImGui::GetFrameHeight() + ImGui::GetStyle().WindowPadding.y * 2.0f;
        }

        void statusBar(float width, float height)
        {
            ImGui::SetNextWindowPos(ImVec2(0, height - statusHeight()));
            ImGui::SetNextWindowSize(ImVec2(width, statusHeight()));
            ImGui::Begin("status", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
            float comboWidth = px(150);
            float modeWidth = px(170);
            float right = width - comboWidth - modeWidth - ImGui::CalcTextSize("Interface").x - ImGui::CalcTextSize("Vue").x - px(100);
            const Viewport::Stats &st = viewport.stats();
            char lighting[192] = "";
            if (viewport.quality())
                std::snprintf(lighting, sizeof(lighting), "  |  MSAA %dx, ombres : %d lumière(s)%s, reflets : %d%s",
                    st.samples, st.shadowedLights, playing ? " (reflets figés pendant la lecture)"
                        : st.lightingPending ? " (après le déplacement)" : "",
                    st.envObjects + st.planarReflectors, st.lightsOverCap ? "  |  plus de 8 lumières d'un type : les suivantes sont ignorées" : "");
            ImGui::AlignTextToFramePadding();
            ImGui::Text("GPU : %s (%s)  |  %d / %d objets dessinés, %zu triangles  |  image : %.1f ms%s%s%s", gpuName.c_str(),
                dedicatedGpu ? "dédié" : "intégré", st.drawn, st.total, view.triangleCount, lastFrameMs, lighting,
                dirty ? "  |  modifié (Ctrl+S)" : "", validation.empty() ? "" : "  |  scène invalide");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Les objets hors du champ de la caméra ne sont pas dessinés.");
            ImGui::SameLine(std::max(ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + px(20), right));
            ImGui::TextUnformatted("Vue");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(modeWidth);
            if (ImGui::BeginCombo("##gpumode", gpuModeLabel(gpuModeChoice).c_str())) {
                for (int i = 0; i < 3; ++i)
                    if (ImGui::Selectable(gpuModeLabel(i).c_str(), i == gpuModeChoice)) {
                        gpuModeChoice = i;
                        saveSettings();
                    }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Économe : pas d'ombres ni de reflets, idéal sur batterie / GPU intégré.\n"
                    "Qualité : anticrénelage MSAA 4x, ombres de toutes les lumières (jusqu'à %d par type)\n"
                    "atténuées par les objets transparents, reflets miroir des plans et reflets des objets.\n"
                    "Les ombres ne sont recalculées que quand la scène change.\n"
                    "Auto : Qualité sur un GPU dédié, Économe sinon.\n"
                    "Mémoire des ombres et reflets : %.0f Mo.",
                    Viewport::MAX_LIGHTS, st.textureMB);
            ImGui::SameLine();
            ImGui::TextUnformatted("Interface");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(comboWidth);
            if (ImGui::BeginCombo("##uiscale", scaleLabel(scaleChoice).c_str())) {
                for (int i = 0; i < SCALE_PRESET_COUNT; ++i)
                    if (ImGui::Selectable(scaleLabel(i).c_str(), i == scaleChoice))
                        setScaleChoice(i);
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Taille de l'interface (Ctrl + / Ctrl - / Ctrl 0). F1 : masquer l'interface.");
            ImGui::End();
        }

        void confirmPopup()
        {
            if (confirm != Confirm::None && !ImGui::IsPopupOpen("Modifications non enregistrées"))
                ImGui::OpenPopup("Modifications non enregistrées");
            if (ImGui::BeginPopupModal("Modifications non enregistrées", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
                ImGui::Text("La scène a été modifiée. Enregistrer avant de continuer ?");
                auto proceed = [&]() {
                    if (confirm == Confirm::Quit)
                        glfwSetWindowShouldClose(window, GLFW_TRUE);
                    else
                        pendingOpen = confirmTarget;
                    confirm = Confirm::None;
                    ImGui::CloseCurrentPopup();
                };
                if (ImGui::Button("Enregistrer")) {
                    if (save())
                        proceed();
                }
                ImGui::SameLine();
                if (ImGui::Button("Ne pas enregistrer")) {
                    dirty = false;
                    proceed();
                }
                ImGui::SameLine();
                if (ImGui::Button("Annuler")) {
                    confirm = Confirm::None;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
        }

        // ---------------- Viewport: projection, gizmo, picking ----------------

        bool toScreen(const double p[3], ImVec2 &out) const
        {
            double eye[3], r[3], u[3], f[3];
            camera.basis(eye, r, u, f);
            double d[3] = {p[0] - eye[0], p[1] - eye[1], p[2] - eye[2]};
            double z = dot3(d, f);
            if (z < 0.05)
                return false;
            double focal = 1.0 / std::tan(camera.fov * PI / 360.0);
            double aspect = vw / vh;
            double nx = dot3(d, r) / z * focal / aspect, ny = dot3(d, u) / z * focal;
            out = ImVec2(float(vx + (nx * 0.5 + 0.5) * vw), float(vy + (0.5 - ny * 0.5) * vh));
            return true;
        }

        void mouseRay(const ImVec2 &m, double origin[3], double direction[3]) const
        {
            double ndcX = (m.x - vx) / vw * 2.0 - 1.0, ndcY = 1.0 - (m.y - vy) / vh * 2.0;
            camera.ray(ndcX, ndcY, vw / vh, origin, direction);
        }

        // Parameter along the line (p, a) of the point closest to the mouse ray.
        double closestOnAxis(const double p[3], const double a[3], const ImVec2 &m) const
        {
            double o[3], d[3];
            mouseRay(m, o, d);
            double w0[3] = {p[0] - o[0], p[1] - o[1], p[2] - o[2]};
            double b = dot3(a, d), dd = dot3(a, w0), e = dot3(d, w0);
            double denom = 1.0 - b * b;
            if (std::abs(denom) < 1e-9)
                return 0.0;
            return (b * e - dd) / denom;
        }

        bool planeHit(const double p[3], const double n[3], const ImVec2 &m, double out[3]) const
        {
            double o[3], d[3];
            mouseRay(m, o, d);
            double denom = dot3(d, n);
            if (std::abs(denom) < 1e-9)
                return false;
            double w[3] = {p[0] - o[0], p[1] - o[1], p[2] - o[2]};
            double t = dot3(w, n) / denom;
            if (t < 0)
                return false;
            for (int i = 0; i < 3; ++i)
                out[i] = o[i] + d[i] * t;
            return true;
        }

        void updateGizmoFrame()
        {
            gizmo.visible = false;
            Node *node = selectedNode();
            if (!node || node->readOnly || showRender)
                return;
            if (animTime != 0.0 && selectionAnimated())
                return; // drawn elsewhere by the animation: the gizmo edits the rest pose (t = 0)
            Point3D pivot;
            if (node->kind == NodeKind::Light && node->type() == "point") {
                std::vector<double> v;
                if (!lineNumbers(node->head, v) || v.size() < 3)
                    return;
                pivot = Point3D(v[0], v[1], v[2]);
                for (int i = 0; i < 3; ++i)
                    for (int j = 0; j < 3; ++j)
                        gizmo.axes[i][j] = i == j;
                gizmo.canRotateScale = false;
                gizmo.why = "une lumière ponctuelle n'a pas d'orientation";
            } else if (node->kind == NodeKind::Primitive || node->kind == NodeKind::Obj || node->kind == NodeKind::Group
                || node->kind == NodeKind::Include) {
                Point3D local;
                if (!nodePivot(*node, local))
                    return;
                Matrix4 m = parentMatrix(doc, *selected) * nodeMatrix(*node);
                pivot = m.transformPoint(local);
                Matrix4 r;
                Vector3D s;
                gizmo.why.clear();
                gizmo.canRotateScale = getRotationScale(doc, *selected, r, s, gizmo.why);
                for (int axis = 0; axis < 3; ++axis) {
                    double len = 0;
                    for (int k = 0; k < 3; ++k) {
                        double value = gizmo.mode == Gizmo::Scale ? m.m[k][axis] : (k == axis ? 1.0 : 0.0);
                        gizmo.axes[axis][k] = value;
                        len += value * value;
                    }
                    len = std::sqrt(len);
                    for (int k = 0; k < 3; ++k)
                        gizmo.axes[axis][k] = len > 1e-12 ? gizmo.axes[axis][k] / len : (k == axis);
                }
            } else {
                return;
            }
            gizmo.pivot[0] = pivot.x;
            gizmo.pivot[1] = pivot.y;
            gizmo.pivot[2] = pivot.z;
            double eye[3], r[3], u[3], f[3];
            camera.basis(eye, r, u, f);
            double d[3] = {pivot.x - eye[0], pivot.y - eye[1], pivot.z - eye[2]};
            gizmo.length = std::sqrt(dot3(d, d)) * 0.16;
            ImVec2 dummy;
            gizmo.visible = toScreen(gizmo.pivot, dummy);
        }

        static float segmentDistance(const ImVec2 &p, const ImVec2 &a, const ImVec2 &b)
        {
            ImVec2 ab(b.x - a.x, b.y - a.y), ap(p.x - a.x, p.y - a.y);
            float len2 = ab.x * ab.x + ab.y * ab.y;
            float t = len2 > 0 ? std::clamp((ap.x * ab.x + ap.y * ab.y) / len2, 0.0f, 1.0f) : 0.0f;
            float dx = a.x + ab.x * t - p.x, dy = a.y + ab.y * t - p.y;
            return std::sqrt(dx * dx + dy * dy);
        }

        // Screen points of the gizmo handles; returns false if not drawable.
        void ringPoints(int axis, std::vector<ImVec2> &pts) const
        {
            double u[3], w[3];
            const double *a = gizmo.axes[axis];
            double ref[3] = {std::abs(a[1]) < 0.9 ? 0.0 : 1.0, std::abs(a[1]) < 0.9 ? 1.0 : 0.0, 0.0};
            u[0] = a[1] * ref[2] - a[2] * ref[1];
            u[1] = a[2] * ref[0] - a[0] * ref[2];
            u[2] = a[0] * ref[1] - a[1] * ref[0];
            double ul = std::sqrt(dot3(u, u));
            for (double &x : u)
                x /= ul;
            w[0] = a[1] * u[2] - a[2] * u[1];
            w[1] = a[2] * u[0] - a[0] * u[2];
            w[2] = a[0] * u[1] - a[1] * u[0];
            pts.clear();
            for (int i = 0; i <= 64; ++i) {
                double t = 2 * PI * i / 64;
                double p[3];
                for (int k = 0; k < 3; ++k)
                    p[k] = gizmo.pivot[k] + (u[k] * std::cos(t) + w[k] * std::sin(t)) * gizmo.length;
                ImVec2 s;
                if (toScreen(p, s))
                    pts.push_back(s);
            }
        }

        int gizmoHover(const ImVec2 &m) const
        {
            ImVec2 c;
            if (!toScreen(gizmo.pivot, c))
                return -1;
            if (gizmo.mode != Gizmo::Rotate && std::abs(m.x - c.x) < 9 && std::abs(m.y - c.y) < 9)
                return 3;
            if (gizmo.mode != Gizmo::Move && !gizmo.canRotateScale)
                return -1;
            int best = -1;
            float bestDist = 8.0f;
            for (int axis = 0; axis < 3; ++axis) {
                if (gizmo.mode == Gizmo::Rotate) {
                    std::vector<ImVec2> pts;
                    ringPoints(axis, pts);
                    for (std::size_t i = 1; i < pts.size(); ++i) {
                        float d = segmentDistance(m, pts[i - 1], pts[i]);
                        if (d < bestDist) {
                            bestDist = d;
                            best = axis;
                        }
                    }
                } else {
                    double end[3];
                    for (int k = 0; k < 3; ++k)
                        end[k] = gizmo.pivot[k] + gizmo.axes[axis][k] * gizmo.length;
                    ImVec2 e;
                    if (!toScreen(end, e))
                        continue;
                    float d = segmentDistance(m, c, e);
                    if (d < bestDist) {
                        bestDist = d;
                        best = axis;
                    }
                }
            }
            return best;
        }

        void drawGizmo()
        {
            if (!gizmo.visible)
                return;
            ImDrawList *dl = ImGui::GetBackgroundDrawList();
            dl->PushClipRect(ImVec2(vx, vy), ImVec2(vx + vw, vy + vh), true);
            ImVec2 c;
            toScreen(gizmo.pivot, c);
            const ImU32 colors[3] = {IM_COL32(230, 70, 70, 255), IM_COL32(90, 200, 90, 255), IM_COL32(80, 130, 240, 255)};
            const ImU32 highlight = IM_COL32(255, 220, 60, 255);
            int hot = gizmo.active >= 0 ? gizmo.active : gizmo.hover;
            bool axesEnabled = gizmo.mode == Gizmo::Move || gizmo.canRotateScale;
            for (int axis = 0; axis < 3 && axesEnabled; ++axis) {
                ImU32 col = hot == axis ? highlight : colors[axis];
                if (gizmo.mode == Gizmo::Rotate) {
                    std::vector<ImVec2> pts;
                    ringPoints(axis, pts);
                    if (pts.size() > 1)
                        dl->AddPolyline(pts.data(), int(pts.size()), col, 0, hot == axis ? 3.5f : 2.0f);
                    continue;
                }
                double end[3];
                for (int k = 0; k < 3; ++k)
                    end[k] = gizmo.pivot[k] + gizmo.axes[axis][k] * gizmo.length;
                ImVec2 e;
                if (!toScreen(end, e))
                    continue;
                dl->AddLine(c, e, col, hot == axis ? 3.5f : 2.5f);
                if (gizmo.mode == Gizmo::Move) {
                    ImVec2 dir(e.x - c.x, e.y - c.y);
                    float l = std::sqrt(dir.x * dir.x + dir.y * dir.y);
                    if (l > 1) {
                        dir.x /= l;
                        dir.y /= l;
                        ImVec2 n(-dir.y, dir.x);
                        dl->AddTriangleFilled(ImVec2(e.x + dir.x * 12, e.y + dir.y * 12), ImVec2(e.x + n.x * 6, e.y + n.y * 6),
                            ImVec2(e.x - n.x * 6, e.y - n.y * 6), col);
                    }
                } else {
                    dl->AddRectFilled(ImVec2(e.x - 6, e.y - 6), ImVec2(e.x + 6, e.y + 6), col);
                }
            }
            if (gizmo.mode != Gizmo::Rotate && (gizmo.mode == Gizmo::Move || gizmo.canRotateScale))
                dl->AddRect(ImVec2(c.x - 7, c.y - 7), ImVec2(c.x + 7, c.y + 7), hot == 3 ? highlight : IM_COL32(240, 240, 240, 230), 0, 0, 2.0f);
            dl->PopClipRect();
        }

        void beginGizmoDrag(const ImVec2 &m)
        {
            gizmo.active = gizmo.hover;
            gizmo.startDoc = doc;
            // The drag is measured against the frame at the start: the live pivot moves with the
            // object, and measuring against it made the object jump back every other frame.
            for (int i = 0; i < 3; ++i) {
                gizmo.startPivot[i] = gizmo.pivot[i];
                for (int k = 0; k < 3; ++k)
                    gizmo.startAxes[i][k] = gizmo.axes[i][k];
            }
            gizmo.path = *selected;
            if (gizmo.canRotateScale) {
                std::string why;
                getRotationScale(doc, *selected, gizmo.startRotation, gizmo.startScale, why);
            }
            double eye[3], r[3], u[3], f[3];
            camera.basis(eye, r, u, f);
            if (gizmo.mode == Gizmo::Move) {
                if (gizmo.active == 3)
                    planeHit(gizmo.startPivot, f, m, gizmo.startPoint);
                else
                    gizmo.startParam = closestOnAxis(gizmo.startPivot, gizmo.startAxes[gizmo.active], m);
            } else if (gizmo.mode == Gizmo::Rotate) {
                planeHit(gizmo.startPivot, gizmo.startAxes[gizmo.active], m, gizmo.startPoint);
            } else {
                if (gizmo.active == 3) {
                    ImVec2 c;
                    toScreen(gizmo.startPivot, c);
                    gizmo.startMouseDistance = std::max(4.0f, std::sqrt((m.x - c.x) * (m.x - c.x) + (m.y - c.y) * (m.y - c.y)));
                } else {
                    gizmo.startParam = closestOnAxis(gizmo.startPivot, gizmo.startAxes[gizmo.active], m);
                }
            }
        }

        // Applied to a copy of the document taken at the start of the drag (no drift).
        void updateGizmoDrag(const ImVec2 &m, bool snap)
        {
            doc = gizmo.startDoc;
            int a = gizmo.active;
            double eye[3], r[3], u[3], f[3];
            camera.basis(eye, r, u, f);
            if (gizmo.mode == Gizmo::Move) {
                Vector3D delta;
                if (a == 3) {
                    double p[3];
                    if (!planeHit(gizmo.startPivot, f, m, p))
                        return;
                    delta = Vector3D(p[0] - gizmo.startPoint[0], p[1] - gizmo.startPoint[1], p[2] - gizmo.startPoint[2]);
                } else {
                    double s = closestOnAxis(gizmo.startPivot, gizmo.startAxes[a], m) - gizmo.startParam;
                    if (snap)
                        s = std::round(s * 10.0) / 10.0;
                    delta = Vector3D(gizmo.startAxes[a][0] * s, gizmo.startAxes[a][1] * s, gizmo.startAxes[a][2] * s);
                }
                translateNode(doc, gizmo.path, delta);
            } else if (gizmo.mode == Gizmo::Rotate) {
                double p[3];
                if (!planeHit(gizmo.startPivot, gizmo.startAxes[a], m, p))
                    return;
                double v0[3], v1[3];
                for (int k = 0; k < 3; ++k) {
                    v0[k] = gizmo.startPoint[k] - gizmo.startPivot[k];
                    v1[k] = p[k] - gizmo.startPivot[k];
                }
                double c[3] = {v0[1] * v1[2] - v0[2] * v1[1], v0[2] * v1[0] - v0[0] * v1[2], v0[0] * v1[1] - v0[1] * v1[0]};
                double angle = std::atan2(dot3(gizmo.startAxes[a], c), dot3(v0, v1));
                if (snap)
                    angle = std::round(angle / (PI / 12)) * (PI / 12);
                Matrix4 world = axisRotation(Vector3D(gizmo.startAxes[a][0], gizmo.startAxes[a][1], gizmo.startAxes[a][2]), angle);
                // World rotation expressed in the parent's space (parent = rotation x uniform scale)
                Matrix4 parent = linearOnly(parentMatrix(doc, gizmo.path));
                Matrix4 local = parent.inverseAffine() * world * parent;
                if (Node *n = findNode(doc, gizmo.path))
                    setRotationScale(*n, local * gizmo.startRotation, gizmo.startScale);
            } else {
                Vector3D s = gizmo.startScale;
                if (a == 3) {
                    ImVec2 c;
                    toScreen(gizmo.startPivot, c);
                    double factor = std::sqrt((m.x - c.x) * (m.x - c.x) + (m.y - c.y) * (m.y - c.y)) / gizmo.startMouseDistance;
                    if (snap)
                        factor = std::max(0.1, std::round(factor * 10.0) / 10.0);
                    factor = std::max(0.01, factor);
                    s = s * factor;
                } else {
                    double current = closestOnAxis(gizmo.startPivot, gizmo.startAxes[a], m);
                    double factor = std::abs(gizmo.startParam) > 1e-6 ? current / gizmo.startParam : 1.0;
                    if (snap)
                        factor = std::round(factor * 10.0) / 10.0;
                    if (std::abs(factor) < 0.01)
                        factor = factor < 0 ? -0.01 : 0.01;
                    (a == 0 ? s.x : a == 1 ? s.y : s.z) *= factor;
                }
                if (Node *n = findNode(doc, gizmo.path))
                    setRotationScale(*n, gizmo.startRotation, s);
            }
            rebuild();
        }

        void endGizmoDrag()
        {
            if (gizmo.startDoc.serialize() != doc.serialize()) {
                undoStack.push_back(gizmo.startDoc);
                redoStack.clear();
                edited();
            }
            gizmo.active = -1;
        }

        void frameSelection()
        {
            RayTracer::AABB box;
            for (const DrawItem &it : view.items)
                if (selected && isPrefix(*selected, it.path) && !it.unbounded)
                    box.expand(it.bounds);
            camera.frame(selected && box.min.x <= box.max.x ? box : view.bounds);
        }

        void viewportToolbar()
        {
            ImGui::SetNextWindowPos(ImVec2(vx + px(8), vy + px(8)));
            // Never wider than the 3D view, whatever the interface scale
            ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(std::max(px(100), vw - px(16)), vh));
            ImGui::SetNextWindowBgAlpha(0.6f);
            ImGui::Begin("toolbar", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize
                | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing);
            float maxRight = vx + vw - px(16);
            // Puts the next widget on the same line only if it still fits in the view.
            auto sameLineIfFits = [&](const char *label, bool checkbox) {
                float w = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2
                    + (checkbox ? ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x : 0.0f);
                if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + w <= maxRight)
                    ImGui::SameLine();
            };
            const char *names[3] = {"Déplacer (W)", "Tourner (E)", "Échelle (R)"};
            for (int i = 0; i < 3; ++i) {
                if (i)
                    sameLineIfFits(names[i], false);
                bool on = gizmo.mode == i;
                if (on)
                    ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyle().Colors[ImGuiCol_ButtonActive]);
                if (ImGui::Button(names[i]))
                    gizmo.mode = Gizmo::Mode(i);
                if (on)
                    ImGui::PopStyleColor();
            }
            sameLineIfFits("Rendu raytracé", true);
            ImGui::Checkbox("Rendu raytracé", &showRender);
            sameLineIfFits("Masquer (F1)", false);
            if (ImGui::Button("Masquer (F1)"))
                uiHidden = true;
            sameLineIfFits("(?)", false);
            ImGui::TextDisabled("(?)");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Clic : sélectionner\nGlisser : orbiter\nClic droit ou Maj + glisser : déplacer la vue\n"
                    "Molette : zoom\nF : cadrer la sélection\nC : caméra du fichier\nW / E / R : déplacer / tourner / échelle\n"
                    "Ctrl pendant un glissement : pas fixe\nEspace : lecture / pause de l'animation\nF1 : masquer l'interface\nCtrl + / Ctrl - / Ctrl 0 : taille de l'interface");
            if (camera.exactScene)
                ImGui::TextColored(ImVec4(1, 0.85f, 0.5f, 1), "Vue : caméra du fichier");
            ImGui::End();
        }

        void handleViewportInput()
        {
            ImGuiIO &io = ImGui::GetIO();
            ImVec2 m = io.MousePos;
            bool inside = m.x >= vx && m.x < vx + vw && m.y >= vy && m.y < vy + vh;
            bool free = !io.WantCaptureMouse;
            if (gizmo.active < 0)
                gizmo.hover = gizmo.visible && inside && free ? gizmoHover(m) : -1;

            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && inside && free) {
                pressInViewport = true;
                pressPos = m;
                dragged = false;
                pressOnGizmo = gizmo.hover >= 0;
                if (pressOnGizmo)
                    beginGizmoDrag(m);
            }
            if (pressInViewport && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                if (std::abs(m.x - pressPos.x) + std::abs(m.y - pressPos.y) > 4)
                    dragged = true;
                if (pressOnGizmo && gizmo.active >= 0) {
                    if (dragged)
                        updateGizmoDrag(m, io.KeyCtrl);
                } else if (io.KeyShift) {
                    camera.pan(io.MouseDelta.x, io.MouseDelta.y);
                } else if (dragged) {
                    camera.orbit(io.MouseDelta.x, io.MouseDelta.y);
                }
            }
            if (pressInViewport && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                if (pressOnGizmo && gizmo.active >= 0) {
                    endGizmoDrag();
                } else if (!dragged) {
                    double o[3], d[3];
                    mouseRay(m, o, d);
                    selected = pick(view, o, d);
                }
                pressInViewport = false;
                pressOnGizmo = false;
            }
            if (inside && free) {
                if (ImGui::IsMouseDown(ImGuiMouseButton_Right) || ImGui::IsMouseDown(ImGuiMouseButton_Middle))
                    camera.pan(io.MouseDelta.x, io.MouseDelta.y);
                if (io.MouseWheel != 0.0f)
                    camera.zoom(io.MouseWheel);
            }
            if (!io.WantTextInput) {
                if (ImGui::IsKeyPressed(ImGuiKey_W) && !io.KeyCtrl)
                    gizmo.mode = Gizmo::Move;
                if (ImGui::IsKeyPressed(ImGuiKey_E) && !io.KeyCtrl)
                    gizmo.mode = Gizmo::Rotate;
                if (ImGui::IsKeyPressed(ImGuiKey_R) && !io.KeyCtrl)
                    gizmo.mode = Gizmo::Scale;
                if (ImGui::IsKeyPressed(ImGuiKey_F))
                    frameSelection();
                if (ImGui::IsKeyPressed(ImGuiKey_C) && !io.KeyCtrl)
                    resetCamera();
                if (ImGui::IsKeyPressed(ImGuiKey_Delete))
                    deleteSelected();
                if (ImGui::IsKeyPressed(ImGuiKey_F5))
                    startRender();
                if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D))
                    duplicateSelected();
                if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S))
                    save();
                if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z))
                    io.KeyShift ? redo() : undo();
                if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y))
                    redo();
                if (ImGui::IsKeyPressed(ImGuiKey_Escape))
                    selected.reset();
                if (ImGui::IsKeyPressed(ImGuiKey_F1))
                    uiHidden = !uiHidden;
                if (ImGui::IsKeyPressed(ImGuiKey_Space, false) && anim.animated)
                    setPlaying(!playing);
                if (io.KeyCtrl && (ImGui::IsKeyPressed(ImGuiKey_Equal) || ImGui::IsKeyPressed(ImGuiKey_KeypadAdd)))
                    setScaleChoice(scaleChoice == 0 ? std::min(SCALE_PRESET_COUNT - 1, 2) : scaleChoice + 1);
                if (io.KeyCtrl && (ImGui::IsKeyPressed(ImGuiKey_Minus) || ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract)))
                    setScaleChoice(std::max(1, scaleChoice == 0 ? 1 : scaleChoice - 1));
                if (io.KeyCtrl && (ImGui::IsKeyPressed(ImGuiKey_0) || ImGui::IsKeyPressed(ImGuiKey_Keypad0)))
                    setScaleChoice(0);
            }
        }

        void drawRenderInViewport()
        {
            if (!showRender || !renderTexture || renderWidth <= 0)
                return;
            ImDrawList *dl = ImGui::GetBackgroundDrawList();
            dl->AddRectFilled(ImVec2(vx, vy), ImVec2(vx + vw, vy + vh), IM_COL32(15, 15, 18, 255));
            float scale = std::min(vw / renderWidth, vh / renderHeight);
            float w = renderWidth * scale, h = renderHeight * scale;
            ImVec2 a(vx + (vw - w) / 2, vy + (vh - h) / 2);
            dl->AddImage(ImTextureID(static_cast<std::intptr_t>(renderTexture)), a, ImVec2(a.x + w, a.y + h));
        }

        // One complete frame (UI + 3D) into the currently bound framebuffer.
        void frame(int fbWidth, int fbHeight)
        {
            auto start = std::chrono::steady_clock::now();
            advanceAnimation();
            updateRenderTexture();
            applyUiScale();
            ImGui_ImplOpenGL3_NewFrame();
            ImGui_ImplGlfw_NewFrame();
            ImGui::NewFrame();
            ImGuiIO &io = ImGui::GetIO();
            float w = io.DisplaySize.x, h = io.DisplaySize.y;
            if (uiHidden) {
                vx = 0;
                vy = 0;
                vw = std::max(1.0f, w);
                vh = std::max(1.0f, h);
            } else {
                vx = leftWidth();
                vy = 0;
                vw = std::max(1.0f, w - leftWidth() - rightWidth());
                vh = std::max(1.0f, h - statusHeight());
            }
            updateGizmoFrame();
            if (!uiHidden) {
                leftPanel(h);
                rightPanel(w, h);
                statusBar(w, h);
                viewportToolbar();
                timeline();
            } else {
                ImGui::GetForegroundDrawList()->AddText(ImVec2(px(10), h - ImGui::GetFontSize() - px(8)),
                    IM_COL32(255, 255, 255, 110), "F1 : afficher l'interface");
            }
            confirmPopup();
            handleViewportInput();
            updateGizmoFrame();
            drawRenderInViewport();
            drawGizmo();
            // While something is being dragged, shadows / reflections keep their previous state
            bool interacting = gizmo.active >= 0 || ImGui::IsAnyItemActive();
            ImGui::Render();

            glViewport(0, 0, fbWidth, fbHeight);
            glClearColor(0.1f, 0.1f, 0.12f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            float sx = w > 0 ? fbWidth / w : 1.0f, sy = h > 0 ? fbHeight / h : 1.0f;
            viewport.setQuality(qualityWanted());
            if (!showRender || !renderTexture)
                viewport.render(int(vx * sx), int((h - vy - vh) * sy), int(vw * sx), int(vh * sy), camera, selected,
                    interacting, playing);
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

    void loadFont(float size)
    {
        ImGuiIO &io = ImGui::GetIO();
        const char *candidates[] = {"C:/Windows/Fonts/segoeui.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"};
        for (const char *path : candidates)
            if (std::filesystem::exists(path) && io.Fonts->AddFontFromFileTTF(path, size, nullptr,
                    io.Fonts->GetGlyphRangesDefault())) // Latin-1: accented French letters
                return;
        ImFontConfig config;
        config.SizePixels = size;
        io.Fonts->AddFontDefault(&config);
    }
}

int main(int argc, char **argv)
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
        else if (a == "--bench-anim" && i + 1 < argc)
            benchAnim = std::atoi(argv[++i]);
        else if (a == "--bench-orbit" && i + 1 < argc)
            benchOrbit = std::atoi(argv[++i]);
        else if (a == "-h" || a == "--help") {
            std::cout << "USAGE: raytracer_editor [scene.cfg]\n";
            return 0;
        } else if (a.size() > 1 && a[0] == '-') {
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
