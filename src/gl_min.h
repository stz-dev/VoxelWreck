// Tiny OpenGL 3.3 function loader (no external dependencies)
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <GL/gl.h>
#include <cstddef>

typedef char GLchar;
typedef ptrdiff_t GLsizeiptr_t;

#ifndef GL_ARRAY_BUFFER
#define GL_ARRAY_BUFFER 0x8892
#endif
#ifndef GL_STATIC_DRAW
#define GL_STATIC_DRAW 0x88E4
#endif
#ifndef GL_DYNAMIC_DRAW
#define GL_DYNAMIC_DRAW 0x88E8
#endif
#ifndef GL_STREAM_DRAW
#define GL_STREAM_DRAW 0x88E0
#endif
#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER 0x8B30
#endif
#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER 0x8B31
#endif
#ifndef GL_COMPILE_STATUS
#define GL_COMPILE_STATUS 0x8B81
#endif
#ifndef GL_LINK_STATUS
#define GL_LINK_STATUS 0x8B82
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0 0x84C0
#endif
#ifndef GL_DEPTH_COMPONENT24
#define GL_DEPTH_COMPONENT24 0x81A6
#endif
#ifndef GL_TEXTURE_COMPARE_MODE
#define GL_TEXTURE_COMPARE_MODE 0x884C
#endif
#ifndef GL_TEXTURE_COMPARE_FUNC
#define GL_TEXTURE_COMPARE_FUNC 0x884D
#endif
#ifndef GL_COMPARE_REF_TO_TEXTURE
#define GL_COMPARE_REF_TO_TEXTURE 0x884E
#endif
#ifndef GL_CLAMP_TO_BORDER
#define GL_CLAMP_TO_BORDER 0x812D
#endif
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER 0x8D40
#endif
#ifndef GL_DEPTH_ATTACHMENT
#define GL_DEPTH_ATTACHMENT 0x8D00
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#endif

#ifndef GL_TEXTURE_3D
#define GL_TEXTURE_3D 0x806F
#endif
#ifndef GL_TEXTURE_WRAP_R
#define GL_TEXTURE_WRAP_R 0x8072
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_RG
#define GL_RG 0x8227
#endif
#ifndef GL_RG8
#define GL_RG8 0x822B
#endif
#ifndef GL_TEXTURE1
#define GL_TEXTURE1 0x84C1
#endif

#ifndef GL_RGBA16F
#define GL_RGBA16F 0x881A
#endif
#ifndef GL_HALF_FLOAT
#define GL_HALF_FLOAT 0x140B
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_COLOR_ATTACHMENT1 0x8CE1
#endif
#ifndef GL_READ_FRAMEBUFFER
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#endif
#ifndef GL_R8
#define GL_R8 0x8229
#endif
#ifndef GL_TEXTURE2
#define GL_TEXTURE2 0x84C2
#define GL_TEXTURE3 0x84C3
#define GL_TEXTURE4 0x84C4
#define GL_TEXTURE5 0x84C5
#define GL_TEXTURE6 0x84C6
#define GL_TEXTURE7 0x84C7
#endif
#ifndef GL_TEXTURE_MAX_LEVEL
#define GL_TEXTURE_MAX_LEVEL 0x813D
#endif
#ifndef GL_DEPTH_COMPONENT32F
#define GL_DEPTH_COMPONENT32F 0x8CAC
#endif

#ifndef GL_TIMESTAMP
#define GL_TIMESTAMP 0x8E28
#endif
#ifndef GL_QUERY_RESULT
#define GL_QUERY_RESULT 0x8866
#define GL_QUERY_RESULT_AVAILABLE 0x8867
#endif
typedef unsigned long long GLuint64_t;

#define GL_FUNC_LIST                                                                                     \
    X(void, glGenVertexArrays, (GLsizei, GLuint*))                                                      \
    X(void, glBindVertexArray, (GLuint))                                                                \
    X(void, glDeleteVertexArrays, (GLsizei, const GLuint*))                                             \
    X(void, glGenBuffers, (GLsizei, GLuint*))                                                           \
    X(void, glBindBuffer, (GLenum, GLuint))                                                             \
    X(void, glBufferData, (GLenum, GLsizeiptr_t, const void*, GLenum))                                  \
    X(void, glDeleteBuffers, (GLsizei, const GLuint*))                                                  \
    X(void, glVertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void*))            \
    X(void, glEnableVertexAttribArray, (GLuint))                                                        \
    X(GLuint, glCreateShader, (GLenum))                                                                 \
    X(void, glShaderSource, (GLuint, GLsizei, const GLchar* const*, const GLint*))                      \
    X(void, glCompileShader, (GLuint))                                                                  \
    X(void, glGetShaderiv, (GLuint, GLenum, GLint*))                                                    \
    X(void, glGetShaderInfoLog, (GLuint, GLsizei, GLsizei*, GLchar*))                                   \
    X(GLuint, glCreateProgram, (void))                                                                  \
    X(void, glAttachShader, (GLuint, GLuint))                                                           \
    X(void, glLinkProgram, (GLuint))                                                                    \
    X(void, glGetProgramiv, (GLuint, GLenum, GLint*))                                                   \
    X(void, glGetProgramInfoLog, (GLuint, GLsizei, GLsizei*, GLchar*))                                  \
    X(void, glUseProgram, (GLuint))                                                                     \
    X(GLint, glGetUniformLocation, (GLuint, const GLchar*))                                             \
    X(void, glUniformMatrix4fv, (GLint, GLsizei, GLboolean, const GLfloat*))                            \
    X(void, glUniform2f, (GLint, GLfloat, GLfloat))                                                   \
    X(void, glUniform3f, (GLint, GLfloat, GLfloat, GLfloat))                                            \
    X(void, glUniform3i, (GLint, GLint, GLint, GLint))                                                  \
    X(void, glDisableVertexAttribArray, (GLuint))                                                       \
    X(void, glVertexAttrib1f, (GLuint, GLfloat))                                                        \
    X(void, glVertexAttrib3f, (GLuint, GLfloat, GLfloat, GLfloat))                                      \
    X(void, glBufferSubData, (GLenum, GLsizeiptr_t, GLsizeiptr_t, const void*))                         \
    X(void, glCopyBufferSubData, (GLenum, GLenum, GLsizeiptr_t, GLsizeiptr_t, GLsizeiptr_t))           \
    X(void, glMultiDrawElementsBaseVertex, (GLenum, const GLsizei*, GLenum, const void* const*, GLsizei, const GLint*)) \
    X(void, glUniform1f, (GLint, GLfloat))                                                              \
    X(void, glUniform1i, (GLint, GLint))                                                                \
    X(void, glActiveTexture, (GLenum))                                                                  \
    X(void, glGenFramebuffers, (GLsizei, GLuint*))                                                      \
    X(void, glBindFramebuffer, (GLenum, GLuint))                                                        \
    X(void, glFramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint))                            \
    X(GLenum, glCheckFramebufferStatus, (GLenum))                                                     \
    X(void, glVertexAttribDivisor, (GLuint, GLuint))                                                   \
    X(void, glDrawArraysInstanced, (GLenum, GLint, GLsizei, GLsizei))                                 \
    X(void, glTexImage3D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*)) \
    X(void, glTexSubImage3D, (GLenum, GLint, GLint, GLint, GLint, GLsizei, GLsizei, GLsizei, GLenum, GLenum, const void*)) \
    X(void, glGenerateMipmap, (GLenum))                                                                 \
    X(void, glUniform4fv, (GLint, GLsizei, const GLfloat*))                                             \
    X(void, glUniform3fv, (GLint, GLsizei, const GLfloat*))                                             \
    X(void, glDrawBuffers, (GLsizei, const GLenum*))                                                    \
    X(void, glBlitFramebuffer, (GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum)) \
    X(void, glGenSamplers, (GLsizei, GLuint*))                                                          \
    X(void, glSamplerParameteri, (GLuint, GLenum, GLint))                                               \
    X(void, glBindSampler, (GLuint, GLuint))                                                            \
    X(void, glEnablei, (GLenum, GLuint))                                                                \
    X(void, glDisablei, (GLenum, GLuint))                                                               \
    X(void, glColorMaski, (GLuint, GLboolean, GLboolean, GLboolean, GLboolean))                         \
    X(void, glFramebufferTextureLayer, (GLenum, GLenum, GLuint, GLint, GLint))                         \
    X(void, glFramebufferTexture, (GLenum, GLenum, GLuint, GLint))                                      \
    X(void, glDeleteFramebuffers, (GLsizei, const GLuint*))                                             \
    X(void, glGenQueries, (GLsizei, GLuint*))                                                           \
    X(void, glQueryCounter, (GLuint, GLenum))                                                           \
    X(void, glGetQueryObjectiv, (GLuint, GLenum, GLint*))                                               \
    X(void, glGetQueryObjectui64v, (GLuint, GLenum, GLuint64_t*))                                      \
    X(void, glBeginQuery, (GLenum, GLuint))                                                             \
    X(void, glEndQuery, (GLenum))

#define X(ret, name, args) typedef ret(APIENTRY* PFN_##name) args; inline PFN_##name p_##name = nullptr;
GL_FUNC_LIST
#undef X

#define glGenVertexArrays p_glGenVertexArrays
#define glBindVertexArray p_glBindVertexArray
#define glDeleteVertexArrays p_glDeleteVertexArrays
#define glGenBuffers p_glGenBuffers
#define glBindBuffer p_glBindBuffer
#define glBufferData p_glBufferData
#define glDeleteBuffers p_glDeleteBuffers
#define glVertexAttribPointer p_glVertexAttribPointer
#define glEnableVertexAttribArray p_glEnableVertexAttribArray
#define glCreateShader p_glCreateShader
#define glShaderSource p_glShaderSource
#define glCompileShader p_glCompileShader
#define glGetShaderiv p_glGetShaderiv
#define glGetShaderInfoLog p_glGetShaderInfoLog
#define glCreateProgram p_glCreateProgram
#define glAttachShader p_glAttachShader
#define glLinkProgram p_glLinkProgram
#define glGetProgramiv p_glGetProgramiv
#define glGetProgramInfoLog p_glGetProgramInfoLog
#define glUseProgram p_glUseProgram
#define glGetUniformLocation p_glGetUniformLocation
#define glUniformMatrix4fv p_glUniformMatrix4fv
#define glUniform2f p_glUniform2f
#define glUniform3f p_glUniform3f
#define glUniform3i p_glUniform3i
#define glDisableVertexAttribArray p_glDisableVertexAttribArray
#define glVertexAttrib1f p_glVertexAttrib1f
#define glVertexAttrib3f p_glVertexAttrib3f
#define glBufferSubData p_glBufferSubData
#define glCopyBufferSubData p_glCopyBufferSubData
#ifndef GL_COPY_READ_BUFFER
#define GL_COPY_READ_BUFFER 0x8F36
#define GL_COPY_WRITE_BUFFER 0x8F37
#endif
#define glMultiDrawElementsBaseVertex p_glMultiDrawElementsBaseVertex
#define glUniform1f p_glUniform1f
#define glUniform1i p_glUniform1i
#define glActiveTexture p_glActiveTexture
#define glGenFramebuffers p_glGenFramebuffers
#define glBindFramebuffer p_glBindFramebuffer
#define glFramebufferTexture2D p_glFramebufferTexture2D
#define glCheckFramebufferStatus p_glCheckFramebufferStatus
#define glVertexAttribDivisor p_glVertexAttribDivisor
#define glDrawArraysInstanced p_glDrawArraysInstanced
#define glTexImage3D p_glTexImage3D
#define glTexSubImage3D p_glTexSubImage3D
#define glGenerateMipmap p_glGenerateMipmap
#define glUniform4fv p_glUniform4fv
#define glUniform3fv p_glUniform3fv
#define glDrawBuffers p_glDrawBuffers
#define glBlitFramebuffer p_glBlitFramebuffer
#define glGenSamplers p_glGenSamplers
#define glSamplerParameteri p_glSamplerParameteri
#define glBindSampler p_glBindSampler
#define glEnablei p_glEnablei
#define glDisablei p_glDisablei
#define glColorMaski p_glColorMaski
#define glFramebufferTextureLayer p_glFramebufferTextureLayer
#define glFramebufferTexture p_glFramebufferTexture
#ifndef GL_ELEMENT_ARRAY_BUFFER
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#endif
#ifndef GL_GEOMETRY_SHADER
#define GL_GEOMETRY_SHADER 0x8DD9
#endif
#define glDeleteFramebuffers p_glDeleteFramebuffers
#define glGenQueries p_glGenQueries
#define glQueryCounter p_glQueryCounter
#define glGetQueryObjectiv p_glGetQueryObjectiv
#define glGetQueryObjectui64v p_glGetQueryObjectui64v
#define glBeginQuery p_glBeginQuery
#define glEndQuery p_glEndQuery
#ifndef GL_TEXTURE_BASE_LEVEL
#define GL_TEXTURE_BASE_LEVEL 0x813C
#endif
#ifndef GL_FRAMEBUFFER_BINDING
#define GL_FRAMEBUFFER_BINDING 0x8CA6
#endif
#ifndef GL_ANY_SAMPLES_PASSED
#define GL_ANY_SAMPLES_PASSED 0x8C2F
#endif

inline void* glGetProc(const char* name) {
    void* p = (void*)wglGetProcAddress(name);
    if (p == nullptr || p == (void*)1 || p == (void*)2 || p == (void*)3 || p == (void*)-1) {
        static HMODULE mod = LoadLibraryA("opengl32.dll");
        p = (void*)GetProcAddress(mod, name);
    }
    return p;
}

// Returns name of first missing function, or nullptr if all loaded.
inline const char* glLoadFunctions() {
#define X(ret, name, args)                              \
    p_##name = (PFN_##name)glGetProc(#name);            \
    if (!p_##name) return #name;
    GL_FUNC_LIST
#undef X
    return nullptr;
}
