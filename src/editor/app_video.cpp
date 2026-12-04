// Editor: export of the animation as a video (MP4) or an animated GIF, through ffmpeg.
#include "editor/app.hpp"
#include "utility/video.hpp"

namespace Editor {

void App::exportVideo()
{
    if (exportingVideo())
        return;
    if (!validation.empty()) {
        message = "Export impossible : le raytracer refuse la scène actuelle.";
        messageIsError = true;
        return;
    }
    std::string error;
    if (!RayTracer::Video::ffmpegAvailable(error)) {
        message = "Export impossible : ffmpeg est introuvable.\n"
                  "Installez-le (Windows : winget install Gyan.FFmpeg, Linux : sudo apt install ffmpeg), "
                  "puis relancez l'éditeur, ou indiquez son chemin dans RAYTRACER_FFMPEG.";
        messageIsError = true;
        return;
    }
    // Suggested name: the scene's, as .mp4, next to it
    std::filesystem::path suggested = doc.path.empty() ? std::filesystem::u8path("animation.mp4")
                                                       : std::filesystem::u8path(doc.path).replace_extension(".mp4");
    std::string file;
    FileDialogResult result = saveVideoDialog(window, suggested.u8string(), file);
    if (result == FileDialogResult::Unavailable) {
        message = "Aucune boîte de dialogue disponible (installez zenity ou kdialog), "
                  "ou utilisez : ./raytracer SCENE.cfg --video FICHIER.mp4";
        messageIsError = true;
        return;
    }
    if (result != FileDialogResult::Picked)
        return;
    if (!RayTracer::Video::supportedFile(file, error)) {
        message = "Format non pris en charge : choisissez un fichier .mp4 ou .gif.";
        messageIsError = true;
        return;
    }
    videoFile = file;
    videoDone = 0;
    videoTotal = 0;
    videoCancel = false;
    // The scene as it is now (unsaved changes included); relative paths stay those of its file
    std::string text = doc.serialize();
    std::string path = doc.path.empty() ? "untitled.cfg" : doc.path;
    RayTracer::RenderSettings options = renderOptions(); // processors and antialiasing of the render tab
    videoDevice.clear();
    videoJob = std::async(std::launch::async, [this, text, path, file, options]() {
        std::string error;
        RayTracer::RenderReport report;
        bool ok = RayTracer::Video::exportAnimation(text, path, file, [this](int done, int total) {
            videoDone = done;
            videoTotal = total;
            glfwPostEmptyEvent(); // wakes the event loop to show the progress
            return !videoCancel.load();
        }, error, options, &report);
        // Read by pollVideoExport once the job is over
        videoDevice = report.gpu ? "GPU : " + report.device : report.device;
        glfwPostEmptyEvent();
        return ok ? std::string() : error;
    });
    message = "Export de la vidéo en cours : " + file;
    messageIsError = false;
}

void App::pollVideoExport()
{
    if (!videoJob.valid() || videoJob.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    std::string error = videoJob.get();
    if (error.empty()) {
        message = "Vidéo enregistrée : " + videoFile + " (" + std::to_string(videoTotal.load()) + " images, "
            + videoDevice + ")";
        messageIsError = false;
    } else if (videoCancel) {
        message = "Export de la vidéo annulé.";
        messageIsError = false;
    } else {
        message = "Échec de l'export de la vidéo : " + error;
        messageIsError = true;
    }
}

void App::videoExportControls()
{
    if (!exportingVideo()) {
        if (ImGui::Button("Exporter la vidéo..."))
            exportVideo();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Toute l'animation en vidéo MP4 ou en GIF animé, rendue par le raytracer (ffmpeg),\n"
                              "avec le calcul et l'antialiasing choisis dans l'onglet Rendu");
        return;
    }
    char label[64];
    std::snprintf(label, sizeof(label), "Annuler l'export %d / %d", videoDone.load(), videoTotal.load());
    if (ImGui::Button(label))
        cancelVideoExport();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", videoFile.c_str());
}

} // namespace Editor
