#pragma once

// Minimal OpenGL 3.3 core loader: only the functions the editor uses.
// Every pointer is checked at startup so a missing function gives a clear error.
#include <cstddef>
#include <cstdint>
#include <string>

#if defined(_WIN32)
    #define EDITOR_GLAPI __stdcall
#else
    #define EDITOR_GLAPI
#endif

typedef unsigned int GLenum;
typedef unsigned int GLuint;
typedef int GLint;
typedef int GLsizei;
typedef unsigned char GLboolean;
typedef unsigned int GLbitfield;
typedef float GLfloat;
typedef char GLchar;
typedef unsigned char GLubyte;
typedef std::ptrdiff_t GLsizeiptr;

#define GL_FALSE 0
#define GL_TRUE 1
#define GL_TRIANGLES 0x0004
#define GL_LINES 0x0001
#define GL_DEPTH_TEST 0x0B71
#define GL_BLEND 0x0BE2
#define GL_CULL_FACE 0x0B44
#define GL_SCISSOR_TEST 0x0C11
#define GL_LESS 0x0201
#define GL_LEQUAL 0x0203
#define GL_SRC_ALPHA 0x0302
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_COLOR_BUFFER_BIT 0x00004000
#define GL_DEPTH_BUFFER_BIT 0x00000100
#define GL_FLOAT 0x1406
#define GL_UNSIGNED_BYTE 0x1401
#define GL_ARRAY_BUFFER 0x8892
#define GL_STATIC_DRAW 0x88E4
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_INFO_LOG_LENGTH 0x8B84
#define GL_VENDOR 0x1F00
#define GL_RENDERER 0x1F01
#define GL_VERSION 0x1F02
#define GL_TEXTURE_2D 0x0DE1
#define GL_RGBA 0x1908
#define GL_RGB 0x1907
#define GL_RGBA8 0x8058
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_LINEAR 0x2601
#define GL_FRAMEBUFFER 0x8D40
#define GL_RENDERBUFFER 0x8D41
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_DEPTH_ATTACHMENT 0x8D00
#define GL_DEPTH_COMPONENT24 0x81A6
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_PACK_ALIGNMENT 0x0D05
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_TEXTURE0 0x84C0
#define GL_TEXTURE1 0x84C1
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_REPEAT 0x2901
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_NEAREST 0x2600
#define GL_LINEAR_MIPMAP_LINEAR 0x2703
#define GL_NONE 0
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#define GL_DRAW_FRAMEBUFFER_BINDING 0x8CA6
#define GL_MAX_SAMPLES 0x8D57
#define GL_DEPTH_COMPONENT 0x1902
#define GL_UNSIGNED_INT 0x1405
#define GL_TEXTURE_COMPARE_MODE 0x884C
#define GL_TEXTURE_COMPARE_FUNC 0x884D
#define GL_COMPARE_REF_TO_TEXTURE 0x884E
#define GL_POLYGON_OFFSET_FILL 0x8037
#define GL_TEXTURE2 0x84C2
#define GL_TEXTURE3 0x84C3
#define GL_TEXTURE4 0x84C4
#define GL_TEXTURE5 0x84C5
#define GL_TEXTURE6 0x84C6
#define GL_TEXTURE7 0x84C7
#define GL_TEXTURE8 0x84C8
#define GL_TEXTURE9 0x84C9
#define GL_TEXTURE10 0x84CA
#define GL_TEXTURE_2D_ARRAY 0x8C1A
#define GL_R8 0x8229
#define GL_RED 0x1903
#define GL_CLIP_DISTANCE0 0x3000
#define GL_ZERO 0
#define GL_ONE 1
#define GL_SRC_COLOR 0x0300
#define GL_ALWAYS 0x0207
#define GL_COLOR_ATTACHMENT0_EXT 0x8CE0
#define GL_MAX_FRAGMENT_UNIFORM_COMPONENTS 0x8B49

// X(return type, name, parameters)
#define EDITOR_GL_FUNCTIONS(X) \
    X(const GLubyte *, glGetString, (GLenum name)) \
    X(void, glViewport, (GLint x, GLint y, GLsizei w, GLsizei h)) \
    X(void, glScissor, (GLint x, GLint y, GLsizei w, GLsizei h)) \
    X(void, glEnable, (GLenum cap)) \
    X(void, glDisable, (GLenum cap)) \
    X(void, glClear, (GLbitfield mask)) \
    X(void, glClearColor, (GLfloat r, GLfloat g, GLfloat b, GLfloat a)) \
    X(void, glDepthFunc, (GLenum func)) \
    X(void, glDepthMask, (GLboolean flag)) \
    X(void, glBlendFunc, (GLenum s, GLenum d)) \
    X(void, glGenVertexArrays, (GLsizei n, GLuint *arrays)) \
    X(void, glBindVertexArray, (GLuint array)) \
    X(void, glDeleteVertexArrays, (GLsizei n, const GLuint *arrays)) \
    X(void, glGenBuffers, (GLsizei n, GLuint *buffers)) \
    X(void, glBindBuffer, (GLenum target, GLuint buffer)) \
    X(void, glBufferData, (GLenum target, GLsizeiptr size, const void *data, GLenum usage)) \
    X(void, glDeleteBuffers, (GLsizei n, const GLuint *buffers)) \
    X(void, glVertexAttribPointer, (GLuint i, GLint size, GLenum type, GLboolean norm, GLsizei stride, const void *p)) \
    X(void, glEnableVertexAttribArray, (GLuint i)) \
    X(GLuint, glCreateShader, (GLenum type)) \
    X(void, glShaderSource, (GLuint s, GLsizei n, const GLchar *const *src, const GLint *len)) \
    X(void, glCompileShader, (GLuint s)) \
    X(void, glGetShaderiv, (GLuint s, GLenum p, GLint *v)) \
    X(void, glGetShaderInfoLog, (GLuint s, GLsizei max, GLsizei *len, GLchar *log)) \
    X(void, glDeleteShader, (GLuint s)) \
    X(GLuint, glCreateProgram, ()) \
    X(void, glAttachShader, (GLuint p, GLuint s)) \
    X(void, glLinkProgram, (GLuint p)) \
    X(void, glGetProgramiv, (GLuint p, GLenum n, GLint *v)) \
    X(void, glGetProgramInfoLog, (GLuint p, GLsizei max, GLsizei *len, GLchar *log)) \
    X(void, glUseProgram, (GLuint p)) \
    X(void, glDeleteProgram, (GLuint p)) \
    X(GLint, glGetUniformLocation, (GLuint p, const GLchar *name)) \
    X(void, glUniformMatrix4fv, (GLint loc, GLsizei n, GLboolean transpose, const GLfloat *v)) \
    X(void, glUniform3fv, (GLint loc, GLsizei n, const GLfloat *v)) \
    X(void, glUniform4fv, (GLint loc, GLsizei n, const GLfloat *v)) \
    X(void, glUniform1i, (GLint loc, GLint v)) \
    X(void, glUniform1f, (GLint loc, GLfloat v)) \
    X(void, glDrawArrays, (GLenum mode, GLint first, GLsizei count)) \
    X(void, glGenFramebuffers, (GLsizei n, GLuint *fb)) \
    X(void, glBindFramebuffer, (GLenum target, GLuint fb)) \
    X(void, glDeleteFramebuffers, (GLsizei n, const GLuint *fb)) \
    X(void, glFramebufferTexture2D, (GLenum t, GLenum att, GLenum tt, GLuint tex, GLint level)) \
    X(GLenum, glCheckFramebufferStatus, (GLenum target)) \
    X(void, glGenRenderbuffers, (GLsizei n, GLuint *rb)) \
    X(void, glBindRenderbuffer, (GLenum target, GLuint rb)) \
    X(void, glRenderbufferStorage, (GLenum target, GLenum fmt, GLsizei w, GLsizei h)) \
    X(void, glFramebufferRenderbuffer, (GLenum t, GLenum att, GLenum rbt, GLuint rb)) \
    X(void, glDeleteRenderbuffers, (GLsizei n, const GLuint *rb)) \
    X(void, glGenTextures, (GLsizei n, GLuint *tex)) \
    X(void, glBindTexture, (GLenum target, GLuint tex)) \
    X(void, glDeleteTextures, (GLsizei n, const GLuint *tex)) \
    X(void, glTexImage2D, (GLenum t, GLint lvl, GLint ifmt, GLsizei w, GLsizei h, GLint b, GLenum fmt, GLenum type, const void *d)) \
    X(void, glTexParameteri, (GLenum t, GLenum p, GLint v)) \
    X(void, glReadPixels, (GLint x, GLint y, GLsizei w, GLsizei h, GLenum fmt, GLenum type, void *d)) \
    X(void, glPixelStorei, (GLenum p, GLint v)) \
    X(void, glActiveTexture, (GLenum unit)) \
    X(void, glUniform1iv, (GLint loc, GLsizei n, const GLint *v)) \
    X(void, glUniformMatrix3fv, (GLint loc, GLsizei n, GLboolean transpose, const GLfloat *v)) \
    X(void, glGenerateMipmap, (GLenum target)) \
    X(void, glRenderbufferStorageMultisample, (GLenum t, GLsizei samples, GLenum fmt, GLsizei w, GLsizei h)) \
    X(void, glBlitFramebuffer, (GLint sx0, GLint sy0, GLint sx1, GLint sy1, GLint dx0, GLint dy0, GLint dx1, GLint dy1, GLbitfield mask, GLenum filter)) \
    X(void, glGetIntegerv, (GLenum name, GLint *data)) \
    X(void, glPolygonOffset, (GLfloat factor, GLfloat units)) \
    X(void, glDrawBuffer, (GLenum buf)) \
    X(void, glReadBuffer, (GLenum buf)) \
    X(void, glTexImage3D, (GLenum t, GLint lvl, GLint ifmt, GLsizei w, GLsizei h, GLsizei d, GLint b, GLenum fmt, GLenum type, const void *data)) \
    X(void, glFramebufferTextureLayer, (GLenum t, GLenum att, GLuint tex, GLint level, GLint layer)) \
    X(void, glUniform1fv, (GLint loc, GLsizei n, const GLfloat *v)) \
    X(void, glUniform2f, (GLint loc, GLfloat a, GLfloat b)) \
    X(void, glUniform4f, (GLint loc, GLfloat a, GLfloat b, GLfloat c, GLfloat d))

namespace Editor::GL {
    #define EDITOR_GL_DECLARE(ret, name, params) typedef ret(EDITOR_GLAPI *PFN_##name) params; extern PFN_##name name;
    EDITOR_GL_FUNCTIONS(EDITOR_GL_DECLARE)
    #undef EDITOR_GL_DECLARE

    // `getProc` is glfwGetProcAddress. Returns false and names the missing function on failure.
    bool load(void *(*getProc)(const char *), std::string &error);
}

using namespace Editor::GL;
