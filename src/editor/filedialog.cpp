#include "editor/filedialog.hpp"
#include <filesystem>
#include <system_error>

#ifdef _WIN32
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <windows.h>
    #include <commdlg.h>
    #define GLFW_EXPOSE_NATIVE_WIN32
    #include <GLFW/glfw3.h>
    #include <GLFW/glfw3native.h>
    #include <cwchar>
#else
    #include <cstdio>
    #include <sys/wait.h>
#endif

namespace {

// Shorter path for the text field: relative to the working directory when the file is inside it
std::string displayPath(const std::filesystem::path &file)
{
    std::error_code ec;
    std::filesystem::path cwd = std::filesystem::current_path(ec);
    if (!ec) {
        std::filesystem::path rel = std::filesystem::relative(file, cwd, ec);
        if (!ec && !rel.empty() && rel.native()[0] != '.')
            return rel.u8string();
    }
    return file.u8string();
}

// A dialog that saves always produces a file with an extension
std::string withExtension(std::string path, const char *extension)
{
    if (std::filesystem::u8path(path).extension().empty())
        path += extension;
    return path;
}

} // namespace

#ifdef _WIN32

namespace {

struct DialogKind {
    const wchar_t *title;
    const wchar_t *filter;     // pairs "label\0pattern\0", ended by "\0"
    const wchar_t *extension;  // added when the name has none
};

const DialogKind OPEN_SCENE = {L"Ouvrir une scène", L"Scènes (*.cfg)\0*.cfg\0Tous les fichiers\0*.*\0", L"cfg"};
const DialogKind SAVE_SCENE = {L"Enregistrer la scène", L"Scènes (*.cfg)\0*.cfg\0Tous les fichiers\0*.*\0", L"cfg"};
const DialogKind SAVE_VIDEO = {L"Exporter la vidéo", L"Vidéo MP4 (*.mp4)\0*.mp4\0GIF animé (*.gif)\0*.gif\0", L"mp4"};

// Shared by the open and save dialogs of Windows.
FileDialogResult runDialog(GLFWwindow *parent, const std::string &currentPath, bool save, const DialogKind &kind,
    std::string &chosen)
{
    wchar_t file[4096] = L"";
    std::wstring initialDir;
    if (!currentPath.empty()) {
        std::error_code ec;
        std::filesystem::path current = std::filesystem::absolute(std::filesystem::u8path(currentPath), ec);
        if (!ec && std::filesystem::is_directory(current.parent_path(), ec))
            initialDir = current.parent_path().wstring();
        if (save) // proposes the current file name
            std::wcsncpy(file, current.filename().wstring().c_str(), sizeof(file) / sizeof(file[0]) - 1);
    }
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = parent ? glfwGetWin32Window(parent) : nullptr;
    ofn.lpstrFilter = kind.filter;
    ofn.lpstrFile = file;
    ofn.nMaxFile = DWORD(sizeof(file) / sizeof(file[0]));
    ofn.lpstrInitialDir = initialDir.empty() ? nullptr : initialDir.c_str();
    ofn.lpstrDefExt = kind.extension;
    // NOCHANGEDIR: relative paths of the scenes (textures, .obj, include:) keep their meaning
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    ofn.lpstrTitle = kind.title;
    if (save) {
        ofn.Flags |= OFN_OVERWRITEPROMPT;
        if (!GetSaveFileNameW(&ofn))
            return FileDialogResult::Cancelled;
    } else {
        ofn.Flags |= OFN_FILEMUSTEXIST;
        if (!GetOpenFileNameW(&ofn))
            return FileDialogResult::Cancelled;
    }
    chosen = displayPath(std::filesystem::path(file));
    return FileDialogResult::Picked;
}

} // namespace

FileDialogResult openSceneDialog(GLFWwindow *parent, const std::string &currentPath, std::string &chosen)
{
    return runDialog(parent, currentPath, false, OPEN_SCENE, chosen);
}

FileDialogResult saveSceneDialog(GLFWwindow *parent, const std::string &currentPath, std::string &chosen)
{
    FileDialogResult result = runDialog(parent, currentPath, true, SAVE_SCENE, chosen);
    if (result == FileDialogResult::Picked)
        chosen = withExtension(chosen, ".cfg");
    return result;
}

FileDialogResult saveVideoDialog(GLFWwindow *parent, const std::string &suggestedPath, std::string &chosen)
{
    FileDialogResult result = runDialog(parent, suggestedPath, true, SAVE_VIDEO, chosen);
    if (result == FileDialogResult::Picked)
        chosen = withExtension(chosen, ".mp4");
    return result;
}

#else

namespace {

// Runs a dialog command; false when the program is missing, empty result when cancelled
bool runCommand(const char *command, std::string &out, bool &found)
{
    FILE *pipe = popen(command, "r");
    if (!pipe)
        return false;
    char buffer[4096];
    out.clear();
    while (std::fgets(buffer, sizeof(buffer), pipe))
        out += buffer;
    int status = pclose(pipe);
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r'))
        out.pop_back();
    // the shell answers 127 when the program does not exist
    found = !(WIFEXITED(status) && WEXITSTATUS(status) == 127);
    return true;
}

// First available program among zenity and kdialog
FileDialogResult runDialogs(const char *const commands[2], std::string &chosen)
{
    for (int i = 0; i < 2; ++i) {
        std::string out;
        bool found = false;
        if (!runCommand(commands[i], out, found) || !found)
            continue;
        if (out.empty())
            return FileDialogResult::Cancelled;
        chosen = displayPath(std::filesystem::u8path(out));
        return FileDialogResult::Picked;
    }
    return FileDialogResult::Unavailable;
}

} // namespace

FileDialogResult openSceneDialog(GLFWwindow *, const std::string &, std::string &chosen)
{
    const char *const commands[2] = {
        "zenity --file-selection --title='Ouvrir une scène' --file-filter='Scènes (*.cfg) | *.cfg' "
        "--file-filter='Tous les fichiers | *' 2>/dev/null",
        "kdialog --title 'Ouvrir une scène' --getopenfilename . 'Scènes (*.cfg)' 2>/dev/null",
    };
    return runDialogs(commands, chosen);
}

FileDialogResult saveSceneDialog(GLFWwindow *, const std::string &, std::string &chosen)
{
    const char *const commands[2] = {
        "zenity --file-selection --save --confirm-overwrite --title='Enregistrer la scène' "
        "--file-filter='Scènes (*.cfg) | *.cfg' 2>/dev/null",
        "kdialog --title 'Enregistrer la scène' --getsavefilename . 'Scènes (*.cfg)' 2>/dev/null",
    };
    FileDialogResult result = runDialogs(commands, chosen);
    if (result == FileDialogResult::Picked)
        chosen = withExtension(chosen, ".cfg");
    return result;
}

FileDialogResult saveVideoDialog(GLFWwindow *, const std::string &, std::string &chosen)
{
    const char *const commands[2] = {
        "zenity --file-selection --save --confirm-overwrite --title='Exporter la vidéo' "
        "--file-filter='Vidéo MP4 (*.mp4) | *.mp4' --file-filter='GIF animé (*.gif) | *.gif' 2>/dev/null",
        "kdialog --title 'Exporter la vidéo' --getsavefilename . 'Vidéo MP4 (*.mp4)\nGIF animé (*.gif)' 2>/dev/null",
    };
    FileDialogResult result = runDialogs(commands, chosen);
    if (result == FileDialogResult::Picked)
        chosen = withExtension(chosen, ".mp4");
    return result;
}

#endif
