// Editor application: interface scale, settings, document loading / saving, undo / redo.
#include "editor/app.hpp"

using Math::Matrix4;
using Math::Point3D;
using Math::Vector3D;

namespace Editor {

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

float App::autoScale() const
{
    float xs = 1.0f, ys = 1.0f;
    glfwGetWindowContentScale(window, &xs, &ys);
    float byHeight = 1.0f;
    if (const GLFWvidmode *mode = glfwGetVideoMode(glfwGetPrimaryMonitor()))
        byHeight = std::round(mode->height / 1080.0f * 4.0f) / 4.0f; // 1400 px -> 1.25
    return std::clamp(std::max(xs, byHeight), 1.0f, 3.0f);
}

float App::targetScale() const
{
    return scaleChoice == 0 ? autoScale() : SCALE_PRESETS[scaleChoice];
}

float App::px(float value) const
{
    return value * uiScale;
}

// Side panels grow with the interface scale but keep at least ~45 % of the window for the view.
float App::leftWidth() const
{
    return std::min(px(LEFT_PANEL_WIDTH), ImGui::GetIO().DisplaySize.x * 0.24f);
}

float App::rightWidth() const
{
    return std::min(px(RIGHT_PANEL_WIDTH), ImGui::GetIO().DisplaySize.x * 0.31f);
}

// Rebuilds the font atlas and the style when the scale changes (between two frames).
void App::applyUiScale()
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

void App::setScaleChoice(int choice)
{
    scaleChoice = std::clamp(choice, 0, SCALE_PRESET_COUNT - 1);
    saveSettings();
}

const char *App::gpuModeKey(int choice)
{
    return choice == 1 ? "economy" : choice == 2 ? "quality" : "auto";
}

void App::loadSettings()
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
        } else if (line.rfind("raytrace_device=", 0) == 0) {
            std::string value = line.substr(16);
            renderDevice = value == "cpu" ? 0 : value == "both" ? 2 : 1;
        }
    }
}

// Rewrites every setting (so changing one never erases the others).
void App::saveSettings() const
{
    if (settingsPath.empty())
        return;
    std::ofstream out(settingsPath);
    out << "ui_scale=" << (scaleChoice == 0 ? std::string("auto") : formatNumber(SCALE_PRESETS[scaleChoice])) << "\n";
    out << "gpu_mode=" << gpuModeKey(gpuModeChoice) << "\n";
    out << "raytrace_device=" << (renderDevice == 0 ? "cpu" : renderDevice == 2 ? "both" : "gpu") << "\n";
}

RayTracer::RenderSettings App::renderOptions() const
{
    RayTracer::RenderSettings options;
    options.useGpu = renderDevice != 0;
    options.hybrid = renderDevice == 2;
    options.hybridThreads = renderThreads;
    if (renderFixedAA) {
        options.fixedAntialiasing = true;
        options.adaptive = renderAAMode == 1;
        options.samplesPerAxis = renderAASamples;
        options.adaptiveDepth = renderAADepth;
        options.adaptiveThreshold = renderAAThreshold;
    }
    return options;
}

// Auto = qualité on a dedicated GPU, économe otherwise; both can be forced.
bool App::qualityWanted() const
{
    return gpuModeChoice == 2 || (gpuModeChoice == 0 && dedicatedGpu);
}

std::string App::gpuModeLabel(int choice) const
{
    if (choice == 1)
        return "Économe";
    if (choice == 2)
        return "Qualité";
    return std::string("Auto (") + (dedicatedGpu ? "Qualité" : "Économe") + ")";
}

std::string App::scaleLabel(int choice) const
{
    if (choice == 0)
        return "Auto (" + std::to_string(int(std::lround(autoScale() * 100))) + " %)";
    return std::to_string(int(std::lround(SCALE_PRESETS[choice] * 100))) + " %";
}

void App::rebuild()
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

void App::validate()
{
    std::string error;
    validation = validateSceneText(doc.serialize(), doc.path, error) ? std::string() : error;
}

void App::edited()
{
    dirty = true;
    validate();
    lastEditTime = now();
    renderPending = autoRender;
    updateTitle();
}

// Snapshot taken before the first modification of a gesture (drag, typing, click).
void App::ensureSnapshot()
{
    if (!gesture)
        gesture = doc;
}

void App::endGesture()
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
void App::trackItem()
{
    if (ImGui::IsItemActivated())
        ensureSnapshot();
    if (ImGui::IsItemDeactivated())
        endGesture();
}

void App::undo()
{
    if (undoStack.empty())
        return;
    redoStack.push_back(doc);
    doc = std::move(undoStack.back());
    undoStack.pop_back();
    rebuild();
    edited();
}

void App::redo()
{
    if (redoStack.empty())
        return;
    undoStack.push_back(doc);
    doc = std::move(redoStack.back());
    redoStack.pop_back();
    rebuild();
    edited();
}

void App::updateTitle()
{
    std::string name = doc.untitled ? std::string("(nouvelle scène)") : doc.path;
    std::string title = "Raytracer - éditeur - " + (doc.path.empty() ? std::string("(aucune scène)") : name);
    if (dirty)
        title += " *";
    glfwSetWindowTitle(window, title.c_str());
}

void App::resetCamera()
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

void App::reserveScreenSize()
{
    int wx, wy, ww, wh, fw, fh;
    glfwGetWindowPos(window, &wx, &wy);
    glfwGetWindowSize(window, &ww, &wh);
    glfwGetFramebufferSize(window, &fw, &fh);
    if (ww <= 0 || wh <= 0)
        return; // minimised
    // Screen containing the centre of the window (else the first one)
    int count = 0;
    GLFWmonitor **monitors = glfwGetMonitors(&count);
    const GLFWvidmode *best = nullptr;
    for (int i = 0; i < count; ++i) {
        const GLFWvidmode *mode = glfwGetVideoMode(monitors[i]);
        int mx, my;
        glfwGetMonitorPos(monitors[i], &mx, &my);
        if (!mode)
            continue;
        if (!best)
            best = mode;
        int cx = wx + ww / 2, cy = wy + wh / 2;
        if (cx >= mx && cx < mx + mode->width && cy >= my && cy < my + mode->height) {
            best = mode;
            break;
        }
    }
    if (!best)
        return;
    // Screen coordinates -> framebuffer pixels (they differ on high-density screens on macOS)
    viewport.reserveSize(int(best->width * double(fw) / ww), int(best->height * double(fh) / wh));
}

bool App::open(const std::string &path)
{
    bool reloading = !doc.path.empty() && path == doc.path;
    Document loaded;
    std::string error;
    if (!Document::load(path, loaded, error)) {
        message = "Impossible d'ouvrir " + path + " :\n" + error;
        messageIsError = true;
        return false;
    }
    std::string status = std::string(reloading ? "Scène rechargée" : "Scène chargée");
    adopt(std::move(loaded), status);
    std::snprintf(pathBuffer, sizeof(pathBuffer), "%s", path.c_str());
    return true;
}

void App::adopt(Document &&loaded, const std::string &status)
{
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
    char clock[16] = "";
    std::time_t t = std::time(nullptr);
    std::strftime(clock, sizeof(clock), "%H:%M:%S", std::localtime(&t));
    message = status + " (" + clock + ") : " + std::to_string(view.items.size()) + " objets, " + std::to_string(view.triangleCount) + " triangles";
    for (const std::string &w : view.warnings)
        message += "\nAvertissement : " + w;
    messageIsError = false;
    showRender = false;
    renderPixels.clear();
    updateTitle();
}

bool App::save()
{
    if (doc.path.empty())
        return false;
    if (doc.untitled) {
        saveAsRequested = true; // never saved: a file name is needed first
        return false;
    }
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

void App::requestOpen(const std::string &path, Confirm kind)
{
    if (dirty) {
        confirm = kind;
        confirmTarget = path;
    } else {
        pendingOpen = path;
    }
}

void App::requestNew()
{
    if (dirty)
        confirm = Confirm::New;
    else
        pendingNew = true;
}

void App::newScene()
{
    // Relative paths (textures, .obj) are resolved from the working directory until the first save
    std::error_code ec;
    std::filesystem::path base = std::filesystem::current_path(ec) / "nouvelle_scene.cfg";
    adopt(Document::createNew(base.u8string()), "Nouvelle scène");
    pathBuffer[0] = '\0';
    message += "\nAjoutez des objets avec « Ajouter... », puis « Enregistrer » pour choisir le fichier.";
}

void App::requestSave()
{
    if (doc.untitled)
        saveAsRequested = true;
    else
        save();
}

// The nodes read from the old file now belong to the new one (relative paths follow it)
static void retarget(std::vector<Node> &nodes, const std::string &from, const std::string &to)
{
    for (Node &n : nodes) {
        if (n.readOnly)
            continue;
        if (n.sourceFile == from)
            n.sourceFile = to;
        retarget(n.children, from, to);
    }
}

bool App::saveAs(const std::string &target)
{
    std::string error;
    if (!doc.save(target, error)) {
        message = "Échec de l'enregistrement de " + target + " :\n" + error;
        messageIsError = true;
        return false;
    }
    retarget(doc.roots, doc.path, target);
    doc.path = target;
    doc.untitled = false;
    dirty = false;
    std::snprintf(pathBuffer, sizeof(pathBuffer), "%s", target.c_str());
    rebuild();
    validate();
    message = "Enregistré : " + target;
    messageIsError = false;
    updateTitle();
    return true;
}

void App::proceed(Confirm kind, const std::string &target)
{
    if (kind == Confirm::Quit)
        glfwSetWindowShouldClose(window, GLFW_TRUE);
    else if (kind == Confirm::New)
        pendingNew = true;
    else if (kind != Confirm::None)
        pendingOpen = target;
}

bool App::handleFileRequests()
{
    bool happened = false;
    if (browseRequested) {
        browseRequested = false;
        happened = true;
        std::string chosen;
        FileDialogResult result = openSceneDialog(window, doc.path, chosen);
        if (result == FileDialogResult::Picked) {
            requestOpen(chosen, Confirm::Open);
        } else if (result == FileDialogResult::Unavailable) {
            message = "Pas de fenêtre de choix de fichier (installer zenity ou kdialog) : "
                      "tapez le chemin du .cfg puis Entrée.";
            messageIsError = true;
        }
    }
    if (saveAsRequested) {
        saveAsRequested = false;
        happened = true;
        std::string chosen;
        FileDialogResult result = saveSceneDialog(window, doc.path, chosen);
        if (result == FileDialogResult::Unavailable && pathBuffer[0] != '\0') {
            chosen = pathBuffer; // no dialog: the name typed in the "Fichier" field
            result = FileDialogResult::Picked;
        }
        if (result == FileDialogResult::Picked && saveAs(chosen))
            proceed(afterSaveAs, afterSaveAsTarget);
        else if (result == FileDialogResult::Unavailable) {
            message = "Pas de fenêtre de choix de fichier (installer zenity ou kdialog) : "
                      "tapez le chemin du fichier dans le champ « Fichier », puis « Enregistrer sous... ».";
            messageIsError = true;
        }
        afterSaveAs = Confirm::None;
    }
    if (pendingNew) {
        pendingNew = false;
        happened = true;
        newScene();
    }
    if (!pendingOpen.empty()) {
        std::string path = pendingOpen;
        pendingOpen.clear();
        happened = true;
        open(path);
    }
    return happened;
}

Node *App::selectedNode()
{
    return selected ? findNode(doc, *selected) : nullptr;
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

} // namespace Editor
