// Editor: 3D view (toolbar, mouse and keyboard input) and the frame drawn each refresh.
#include "editor/app.hpp"

using Math::Matrix4;
using Math::Point3D;
using Math::Vector3D;

namespace Editor {

void App::viewportToolbar()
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

void App::handleViewportInput()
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
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S) && !doc.path.empty())
            io.KeyShift ? void(saveAsRequested = true) : requestSave();
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_N))
            requestNew();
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

void App::drawRenderInViewport()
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
void App::frame(int fbWidth, int fbHeight)
{
    auto start = std::chrono::steady_clock::now();
    if ((fbWidth != lastFbWidth || fbHeight != lastFbHeight) && lastFbWidth > 0) {
        // The window was resized (maximize...): reading one pixel of the window makes the driver
        // set up the resized window image now. Without it, the next frames can freeze for one to
        // three seconds on Intel graphics (measured with --bench-resize; glFinish does not help).
        unsigned char pixel[4];
        glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    }
    lastFbWidth = fbWidth;
    lastFbHeight = fbHeight;
    advanceAnimation();
    pollVideoExport();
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

} // namespace Editor
