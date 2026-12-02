#pragma once

#include <ostream>

// Scene editor window (GLFW + Dear ImGui + OpenGL).
int runEditor(int argc, char **argv);
void printEditorUsage(std::ostream &out);
