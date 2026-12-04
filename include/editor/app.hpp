// Editor application state (App) shared by the src/editor/app_*.cpp files:
// each file implements one part of the interface (scene list, inspector, gizmo...).
#pragma once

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
#include <atomic>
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

namespace Editor {

const float LEFT_PANEL_WIDTH = 300.0f;   // at 100 % interface scale
const float RIGHT_PANEL_WIDTH = 390.0f;
const float BASE_FONT_SIZE = 17.0f;
// Interface scale presets (like a game's "GUI scale"); 0 = automatic
const float SCALE_PRESETS[] = {0.0f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f, 2.5f, 3.0f};
const int SCALE_PRESET_COUNT = 8;
const double PI = M_PI;

double now();

bool isDedicatedGpu(const std::string &vendor, const std::string &renderer);

double dot3(const double a[3], const double b[3]);

Math::Matrix4 axisRotation(const Math::Vector3D &a, double angle);

Math::Matrix4 linearOnly(Math::Matrix4 m);

std::string pathToString(const NodePath &p);

NodePath pathFromString(const std::string &s);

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
    Math::Matrix4 startRotation;
    Math::Vector3D startScale;
};

enum class Confirm { None, New, Open, Reload, Quit };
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
    bool saveAsRequested = false; // "Enregistrer sous...": same
    bool pendingNew = false;      // "Nouveau" confirmed
    Confirm afterSaveAs = Confirm::None; // action waiting for the "save as" of a new scene
    std::string afterSaveAsTarget;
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
    int renderDevice = 1;             // raytracing (render tab, video export): 0 CPU, 1 GPU, 2 both at once
    bool renderFixedAA = false;       // the render tab's antialiasing replaces the scene's
    int renderAAMode = 0;             // 0 N x N, 1 adaptive
    int renderAASamples = 2;
    int renderAADepth = 2;
    int renderAAThreshold = 16;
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
    // Video export (MP4 / GIF through ffmpeg), in the background. The counters are declared
    // before the job, which writes them, so that they are destroyed after it.
    std::atomic<int> videoDone{0};
    std::atomic<int> videoTotal{0};
    std::atomic<bool> videoCancel{false};
    std::string videoFile;
    std::string videoDevice;           // processor that rendered the video (written by the job)
    std::future<std::string> videoJob; // error message, empty on success
    bool scrubPreview = false;        // the time slider is being dragged

    int lastFbWidth = 0, lastFbHeight = 0; // framebuffer size of the previous frame

    // Viewport interaction
    float vx = 0, vy = 0, vw = 1, vh = 1;
    Gizmo gizmo;
    bool pressInViewport = false;
    bool pressOnGizmo = false;
    ImVec2 pressPos;
    bool dragged = false;

    // ---------------- Interface scale ----------------

    float autoScale() const;

    float targetScale() const;

    float px(float value) const;

    // Side panels grow with the interface scale but keep at least ~45 % of the window for the view.
    float leftWidth() const;

    float rightWidth() const;

    // Rebuilds the font atlas and the style when the scale changes (between two frames).
    void applyUiScale();

    void setScaleChoice(int choice);

    static const char *gpuModeKey(int choice);

    // How the raytracer renders (render tab, video export): processor(s), antialiasing
    RayTracer::RenderSettings renderOptions() const;
    void loadSettings();

    // Rewrites every setting (so changing one never erases the others).
    void saveSettings() const;

    // Auto = qualité on a dedicated GPU, économe otherwise; both can be forced.
    bool qualityWanted() const;

    std::string gpuModeLabel(int choice) const;

    std::string scaleLabel(int choice) const;

    // ---------------- Document changes ----------------

    void rebuild();

    void validate();

    void edited();

    // Snapshot taken before the first modification of a gesture (drag, typing, click).
    void ensureSnapshot();

    void endGesture();

    // After a widget: start / end the gesture around it.
    void trackItem();

    void undo();

    void redo();

    void updateTitle();

    // ---------------- Files ----------------

    void resetCamera();

    // Gives the viewport the size of the screen showing the window (see Viewport::reserveSize).
    void reserveScreenSize();

    bool open(const std::string &path);

    bool save();

    void requestOpen(const std::string &path, Confirm kind);

    // ---------------- New scene, save as ----------------

    // Replaces the edited document (open, reload, new scene).
    void adopt(Document &&loaded, const std::string &status);
    void requestNew();
    void newScene();
    // Saves, or asks for a file name when the scene was never saved.
    void requestSave();
    bool saveAs(const std::string &target);
    // Carries out an action confirmed in the "unsaved changes" popup.
    void proceed(Confirm kind, const std::string &target);
    // File dialogs and pending opens, run by the main loop between two frames; true if something happened.
    bool handleFileRequests();

    Node *selectedNode();

    // ---------------- Scene tree (left panel) ----------------

    void tree(const std::vector<Node> &nodes, const NodePath &parent);

    void addMenu();

    void duplicateSelected();

    void deleteSelected();

    void leftPanel(float height);

    // ---------------- Inspector ----------------

    // Number editor bound to arguments [offset, offset + count) of a line.
    bool numbers(const char *label, Line &line, std::size_t offset, int count, double speed, double min, double max,
        bool integer = false);


    bool color(const char *label, Line &line, std::size_t offset);

    // Text argument (file path, host): applied when the field loses focus.
    void textArg(const char *label, Line &line, std::size_t index);

    void headFields(Node &node);

    void prefixLine(Node &node, std::size_t i);

    void addPrefixMenu(Node &node, const char *command, const char *button);


    void inspector();

    // ---------------- Animation ----------------

    void setPlaying(bool play);

    void setAnimTime(double t, bool scrubbing = false);

    // One playback step: called once per displayed frame while playing.
    void advanceAnimation();

    // Swaps in the deformed meshes computed in the background and starts the next ones.
    void updateMorphs();

    // True if the node or one of its ancestors moves with the time: the gizmo, which edits
    // the rest pose, is then only shown at t = 0.
    bool selectionAnimated() const;

    float timelineHeight() const;

    void timeline();
    void animationTiming();

    // ---------------- Video export (app_video.cpp) ----------------

    // Asks for the file (.mp4 / .gif) and starts the export of the whole animation.
    void exportVideo();
    bool exportingVideo() const { return videoJob.valid(); }
    // Called every frame: reports the end of the export in the status bar.
    void pollVideoExport();
    // Stops the export after the current frame (the partial file is removed).
    void cancelVideoExport() { videoCancel = true; }
    // The export button of the timeline, or its progress and cancel button.
    void videoExportControls();

    // ---------------- Render tab ----------------

    void startRender();

    void updateRenderTexture();

    void exportRender();

    void renderTab();

    void rightPanel(float width, float height);

    float statusHeight() const;

    void statusBar(float width, float height);

    void confirmPopup();

    // ---------------- Viewport: projection, gizmo, picking ----------------

    bool toScreen(const double p[3], ImVec2 &out) const;

    void mouseRay(const ImVec2 &m, double origin[3], double direction[3]) const;

    // Parameter along the line (p, a) of the point closest to the mouse ray.
    double closestOnAxis(const double p[3], const double a[3], const ImVec2 &m) const;

    bool planeHit(const double p[3], const double n[3], const ImVec2 &m, double out[3]) const;

    void updateGizmoFrame();

    static float segmentDistance(const ImVec2 &p, const ImVec2 &a, const ImVec2 &b);

    // Screen points of the gizmo handles; returns false if not drawable.
    void ringPoints(int axis, std::vector<ImVec2> &pts) const;

    int gizmoHover(const ImVec2 &m) const;

    void drawGizmo();

    void beginGizmoDrag(const ImVec2 &m);

    // Applied to a copy of the document taken at the start of the drag (no drift).
    void updateGizmoDrag(const ImVec2 &m, bool snap);

    void endGizmoDrag();

    void frameSelection();

    void viewportToolbar();

    void handleViewportInput();

    void drawRenderInViewport();

    // One complete frame (UI + 3D) into the currently bound framebuffer.
    void frame(int fbWidth, int fbHeight);
};

} // namespace Editor
