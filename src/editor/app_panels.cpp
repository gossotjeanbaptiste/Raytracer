// Editor: right panel (inspector / render tabs), progressive render, status bar, confirmations.
#include "editor/app.hpp"

using Math::Matrix4;
using Math::Point3D;
using Math::Vector3D;

namespace Editor {

void App::startRender()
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
    req.options = renderOptions();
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

void App::updateRenderTexture()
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

void App::exportRender()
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

void App::renderTab()
{
    unsigned hw = std::max(1u, std::thread::hardware_concurrency());
    ImGui::TextWrapped("Le raytracer tourne seulement quand vous le demandez.");
    if (ImGui::Combo("Calcul", &renderDevice, "Processeur\0Carte graphique\0Les deux en même temps\0"))
        saveSettings();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Rendu et export vidéo sur la carte graphique quand elle le permet (OpenGL 4.3),\n"
                          "sinon sur le processeur. \"Les deux\" partage l'image entre la carte graphique et\n"
                          "les threads du processeur. Même image, à l'arrondi près.");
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
    if (ImGui::IsItemHovered() && renderDevice != 0)
        ImGui::SetTooltip("Threads du processeur : en aide de la carte graphique (Les deux), ou sans elle");
    ImGui::Checkbox("Remplacer l'antialiasing de la scène", &renderFixedAA);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Pour le rendu et l'export vidéo : la ligne antialiasing: de la scène ne change pas");
    if (renderFixedAA) {
        ImGui::Combo("Antialiasing", &renderAAMode, "Suréchantillonnage N x N\0Adaptatif\0");
        if (renderAAMode == 0) {
            ImGui::SliderInt("N", &renderAASamples, 1, 16);
        } else {
            ImGui::SliderInt("Profondeur", &renderAADepth, 1, 6);
            ImGui::SliderInt("Seuil", &renderAAThreshold, 1, 255);
        }
    }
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
    if (!st.device.empty())
        ImGui::TextDisabled("Rendu sur : %s", st.device.c_str());
    if (!st.gpuError.empty())
        ImGui::TextWrapped("Carte graphique non utilisée : %s", st.gpuError.c_str());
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

void App::rightPanel(float width, float height)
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

float App::statusHeight() const
{
    return ImGui::GetFrameHeight() + ImGui::GetStyle().WindowPadding.y * 2.0f;
}

void App::statusBar(float width, float height)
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

void App::confirmPopup()
{
    if (confirm != Confirm::None && !ImGui::IsPopupOpen("Modifications non enregistrées"))
        ImGui::OpenPopup("Modifications non enregistrées");
    if (ImGui::BeginPopupModal("Modifications non enregistrées", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("La scène a été modifiée. Enregistrer avant de continuer ?");
        auto carryOn = [&]() {
            proceed(confirm, confirmTarget);
            confirm = Confirm::None;
            ImGui::CloseCurrentPopup();
        };
        if (ImGui::Button("Enregistrer")) {
            if (doc.untitled) {
                // A new scene needs a file name: the action waits for the "save as" dialog
                afterSaveAs = confirm;
                afterSaveAsTarget = confirmTarget;
                saveAsRequested = true;
                confirm = Confirm::None;
                ImGui::CloseCurrentPopup();
            } else if (save()) {
                carryOn();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Ne pas enregistrer")) {
            dirty = false;
            carryOn();
        }
        ImGui::SameLine();
        if (ImGui::Button("Annuler")) {
            confirm = Confirm::None;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

} // namespace Editor
