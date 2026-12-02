// Raytracer: one program for the scene editor and the rendering without a window.
//   ./raytracer [SCENE_FILE]                    opens the editor
//   ./raytracer SCENE_FILE --output [FILE.ppm]  renders an image (see --help)
#include <cstring>
#include <iostream>
#include "cli.hpp"
#ifdef RAYTRACER_HAS_EDITOR
    #include "editor/editor.hpp"
#endif

static void printUsage(std::ostream &out)
{
#ifdef RAYTRACER_HAS_EDITOR
    printEditorUsage(out);
    out << "\n";
#endif
    printCliUsage(out);
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; ++i)
        if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
            printUsage(std::cout);
            return 0;
        }
    if (isCliRequest(argc, argv))
        return runCli(argc, argv);
#ifdef RAYTRACER_HAS_EDITOR
    return runEditor(argc, argv);
#else
    // Built without the editor: "./raytracer SCENE" renders output.ppm
    if (argc < 2) {
        printUsage(std::cerr);
        return 84;
    }
    return runCli(argc, argv);
#endif
}
