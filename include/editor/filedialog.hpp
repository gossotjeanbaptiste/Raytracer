#pragma once

#include <string>

struct GLFWwindow;

enum class FileDialogResult {
    Picked,     // a file was chosen
    Cancelled,  // the user closed the dialog
    Unavailable // no dialog on this system (Linux without zenity / kdialog)
};

// Native "open a scene" dialog (Windows: system dialog, Linux: zenity or kdialog).
// Blocks until it is closed. The chosen path is relative to the working directory when the
// file is inside it, absolute otherwise, in UTF-8.
FileDialogResult openSceneDialog(GLFWwindow *parent, const std::string &currentPath, std::string &chosen);
// Same for "save as" (asks before overwriting); adds ".cfg" when the name has no extension.
FileDialogResult saveSceneDialog(GLFWwindow *parent, const std::string &currentPath, std::string &chosen);
// "Export the video": MP4 or animated GIF; adds ".mp4" when the name has no extension.
FileDialogResult saveVideoDialog(GLFWwindow *parent, const std::string &suggestedPath, std::string &chosen);
