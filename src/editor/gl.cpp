#include "editor/gl.hpp"

namespace Editor::GL {
    #define EDITOR_GL_DEFINE(ret, name, params) PFN_##name name = nullptr;
    EDITOR_GL_FUNCTIONS(EDITOR_GL_DEFINE)
    #undef EDITOR_GL_DEFINE

    bool load(void *(*getProc)(const char *), std::string &error)
    {
        #define EDITOR_GL_LOAD(ret, name, params) \
            name = reinterpret_cast<PFN_##name>(getProc(#name)); \
            if (name == nullptr) { error = "OpenGL function " #name " is not available"; return false; }
        EDITOR_GL_FUNCTIONS(EDITOR_GL_LOAD)
        #undef EDITOR_GL_LOAD
        return true;
    }
}
