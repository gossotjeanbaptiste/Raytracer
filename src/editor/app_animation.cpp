// Editor: animation playback (timeline, time, background re-meshing of deformations).
#include "editor/app.hpp"

using Math::Matrix4;
using Math::Point3D;
using Math::Vector3D;

namespace Editor {

void App::setPlaying(bool play)
{
    if (play == playing || (play && !anim.animated))
        return;
    playing = play;
    lastTick = now();
    if (play && !loopAnimation && animTime >= anim.duration)
        animTime = 0.0;
    rebuild(); // full-resolution meshes again when the playback stops
}

void App::setAnimTime(double t, bool scrubbing)
{
    animTime = std::clamp(t, 0.0, anim.duration);
    scrubPreview = scrubbing;
    rebuild();
    scrubPreview = false;
    renderPending = autoRender;
    lastEditTime = now();
}

// One playback step: called once per displayed frame while playing.
void App::advanceAnimation()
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
void App::updateMorphs()
{
    if (morphJob.valid()) {
        if (morphJob.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return;
        SceneView part = morphJob.get();
        bool replaced = false;
        for (DrawItem &item : part.items)
            for (std::size_t i = 0; i < view.items.size(); ++i)
                if (view.items[i].path == item.path && view.items[i].part == item.part && view.items[i].morphing) {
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
bool App::selectionAnimated() const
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

// Duration and frames per second of the animation (the "animation:" line), used by the
// playback and the video export. Same limits as the raytracer's parser.
void App::animationTiming()
{
    double duration = anim.duration, fps = anim.fps;
    const double minDuration = 0.1, maxDuration = 3600.0, minFps = 1.0, maxFps = 240.0;
    ImGui::SetNextItemWidth(px(70));
    bool changed = ImGui::DragScalar("##duration", ImGuiDataType_Double, &duration, 0.1f, &minDuration, &maxDuration,
        "%.4g s", ImGuiSliderFlags_AlwaysClamp);
    trackItem();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Durée de l'animation et de la vidéo exportée (secondes)");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(px(70));
    changed |= ImGui::DragScalar("##fps", ImGuiDataType_Double, &fps, 0.2f, &minFps, &maxFps, "%.0f fps",
        ImGuiSliderFlags_AlwaysClamp);
    trackItem();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Images par seconde de la vidéo exportée");
    if (changed && !doc.path.empty()) {
        ensureSnapshot();
        if (setAnimationTiming(doc, duration, std::round(fps)))
            rebuild();
        setAnimTime(animTime); // stays inside a shorter duration
    }
}

float App::timelineHeight() const
{
    return ImGui::GetFrameHeight() + ImGui::GetStyle().WindowPadding.y * 2.0f;
}

void App::timeline()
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
    float timingWidth = px(70) * 2 + ImGui::GetStyle().ItemSpacing.x * 2;
    float speedWidth = px(80), loopWidth = ImGui::CalcTextSize("Boucle").x + ImGui::GetFrameHeight() + px(16);
    float exportWidth = ImGui::CalcTextSize("Annuler l'export 000 / 000").x + ImGui::GetStyle().FramePadding.x * 2;
    ImGui::SetNextItemWidth(std::max(px(60), ImGui::GetContentRegionAvail().x - timingWidth - speedWidth - loopWidth
        - exportWidth - ImGui::GetStyle().ItemSpacing.x * 3));
    float t = float(animTime);
    if (ImGui::SliderFloat("##time", &t, 0.0f, float(anim.duration), label)) {
        playing = false;
        setAnimTime(t, true);
    }
    if (ImGui::IsItemDeactivated() && anim.morphs)
        rebuild(); // full-resolution meshes once the slider is released
    ImGui::SameLine();
    animationTiming();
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
        ImGui::SetTooltip("Recommence au début à la fin de la durée");
    ImGui::SameLine();
    videoExportControls();
    ImGui::End();
}

} // namespace Editor
