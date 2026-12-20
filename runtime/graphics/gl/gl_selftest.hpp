#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "gl_host.hpp"

// Whether the host's OpenGL draws at all, in a context of its own: a black screen with a game that presents regularly
// is either the game's own drawing, the driver under OpenGL or the way to the screen, and a game's log does not tell
// which. A clear, a drawn color, a texture, a 16-bit table through sampler objects, and a frame drawn into a texture
// and copied from there, as games that bring Direct3D 9 to OpenGL do it. Used by gl_context.cpp and tests/test_gl_frames.
namespace machlator::gfx::gl {

struct SelfTest {
    bool ok = false;
    std::string text;  // one line: each step and, where it went wrong, what was read instead
};

// Leaves the thread without a current context: the caller makes its own current again.
inline SelfTest run_self_test(const Egl* e) {
    SelfTest out;
    EGLConfig cfg = choose_config(e, false, 0, 0, 0);
    const EGLint ctx_attrs[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 1, EGL_CONTEXT_OPENGL_PROFILE_MASK,
                                EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
    const EGLint pb_attrs[] = {EGL_WIDTH, 64, EGL_HEIGHT, 64, EGL_NONE};
    e->BindAPI(EGL_OPENGL_API);
    EGLContext ctx = cfg ? e->CreateContext(e->dpy, cfg, nullptr, ctx_attrs) : nullptr;
    EGLSurface surface = ctx ? e->CreatePbufferSurface(e->dpy, cfg, pb_attrs) : nullptr;
    if (!surface || !e->MakeCurrent(e->dpy, surface, surface, ctx)) {
        out.text = "no 4.1 core context to test with";
        if (surface) e->DestroySurface(e->dpy, surface);
        if (ctx) e->DestroyContext(e->dpy, ctx);
        return out;
    }
    const auto get = [e]<typename F>(F& f, const char* name) { f = reinterpret_cast<F>(e->GetProcAddress(name)); };
    GLuint (*create_shader)(GLenum);
    void (*shader_source)(GLuint, GLsizei, const char* const*, const GLint*);
    void (*compile_shader)(GLuint);
    void (*shader_iv)(GLuint, GLenum, GLint*);
    void (*shader_log)(GLuint, GLsizei, GLsizei*, char*);
    GLuint (*create_program)();
    void (*attach)(GLuint, GLuint);
    void (*bind_attrib)(GLuint, GLuint, const char*);
    void (*link)(GLuint);
    void (*use)(GLuint);
    GLint (*uniform_location)(GLuint, const char*);
    void (*uniform1i)(GLint, GLint);
    void (*gen_vertex_arrays)(GLsizei, GLuint*);
    void (*bind_vertex_array)(GLuint);
    void (*gen_buffers)(GLsizei, GLuint*);
    void (*buffer_data)(GLenum, intptr_t, const void*, GLenum);
    void* (*map_buffer_range)(GLenum, intptr_t, intptr_t, GLbitfield);
    GLboolean (*unmap_buffer)(GLenum);
    void (*enable_attrib)(GLuint);
    void (*attrib_pointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
    void (*draw_arrays)(GLenum, GLint, GLsizei);
    void (*tex_image)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*);
    void (*tex_sub_image)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void*);
    void (*gen_samplers)(GLsizei, GLuint*);
    void (*bind_sampler)(GLuint, GLuint);
    void (*sampler_i)(GLuint, GLenum, GLint);
    void (*viewport)(GLint, GLint, GLsizei, GLsizei);
    get(create_shader, "glCreateShader");
    get(shader_source, "glShaderSource");
    get(compile_shader, "glCompileShader");
    get(shader_iv, "glGetShaderiv");
    get(shader_log, "glGetShaderInfoLog");
    get(create_program, "glCreateProgram");
    get(attach, "glAttachShader");
    get(bind_attrib, "glBindAttribLocation");
    get(link, "glLinkProgram");
    get(use, "glUseProgram");
    get(uniform_location, "glGetUniformLocation");
    get(uniform1i, "glUniform1i");
    get(gen_vertex_arrays, "glGenVertexArrays");
    get(bind_vertex_array, "glBindVertexArray");
    get(gen_buffers, "glGenBuffers");
    get(buffer_data, "glBufferData");
    get(map_buffer_range, "glMapBufferRange");
    get(unmap_buffer, "glUnmapBuffer");
    get(enable_attrib, "glEnableVertexAttribArray");
    get(attrib_pointer, "glVertexAttribPointer");
    get(draw_arrays, "glDrawArrays");
    get(tex_image, "glTexImage2D");
    get(tex_sub_image, "glTexSubImage2D");
    get(gen_samplers, "glGenSamplers");
    get(bind_sampler, "glBindSampler");
    get(sampler_i, "glSamplerParameteri");
    get(viewport, "glViewport");

    constexpr GLenum kArrayBuffer = 0x8892, kTriangles = 4, kFloat = 0x1406, kFragment = 0x8B30, kVertex = 0x8B31;
    constexpr GLenum kMin = 0x2801, kMag = 0x2800, kRgba16 = 0x805B, kUshort = 0x1403;
    out.ok = true;
    const auto step = [&](const char* what, uint8_t r, uint8_t g, uint8_t b) {
        uint8_t px[4] = {};
        e->ReadPixels(32, 32, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
        const GLenum err = e->GlGetError();
        const auto near = [](int x, int y) { return x - y <= 3 && y - x <= 3; };
        const bool good = near(px[0], r) && near(px[1], g) && near(px[2], b) && err == 0;
        char line[128];
        if (good) {
            std::snprintf(line, sizeof(line), "%s ok", what);
        } else {
            std::snprintf(line, sizeof(line), "%s WRONG (%u %u %u for %u %u %u, GL error 0x%x)", what, px[0], px[1], px[2],
                          r, g, b, err);
        }
        out.ok &= good;
        out.text += (out.text.empty() ? "" : ", ") + std::string(line);
    };
    const auto program = [&](const char* fragment) {
        static constexpr char kVs[] = "#version 150\nin vec3 pos;\nin vec2 tc;\nout vec2 uv;\n"
                                      "void main() { gl_Position = vec4(pos, 1.0); uv = tc; }\n";
        const GLuint p = create_program();
        const char* src[2] = {kVs, fragment};
        for (int i = 0; i < 2; ++i) {
            const GLuint s = create_shader(i == 0 ? kVertex : kFragment);
            shader_source(s, 1, &src[i], nullptr);
            compile_shader(s);
            GLint done = 0;
            shader_iv(s, 0x8B81 /* GL_COMPILE_STATUS */, &done);
            if (!done) {
                char log[200] = "";
                shader_log(s, sizeof(log), nullptr, log);
                out.ok = false;
                out.text += std::string(" [a shader does not compile: ") + log + "]";
            }
            attach(p, s);
        }
        bind_attrib(p, 0, "pos");
        bind_attrib(p, 1, "tc");
        link(p);
        use(p);
        return p;
    };

    name_only_buffer(e);
    viewport(0, 0, 64, 64);
    const float gray[4] = {0.2f, 0.4f, 0.6f, 1.0f};
    e->ClearBufferfv(GL_COLOR, 0, gray);
    step("clear", 51, 102, 153);

    GLuint va = 0, vb = 0;
    gen_vertex_arrays(1, &va);
    bind_vertex_array(va);
    gen_buffers(1, &vb);
    e->BindBuffer(kArrayBuffer, vb);
    buffer_data(kArrayBuffer, 4080, nullptr, 0x88E0 /* GL_STREAM_DRAW */);
    constexpr float kQuad[] = {-1, -1, 0, 0, 0, 1,  -1, 0, 1, 0, -1, 1, 0, 0, 1,
                               1,  -1, 0, 1, 0, 1,  1,  0, 1, 1, -1, 1, 0, 0, 1};
    if (void* at = map_buffer_range(kArrayBuffer, 0, sizeof(kQuad), 0x26 /* write, invalidate the range, unsynchronized */)) {
        std::memcpy(at, kQuad, sizeof(kQuad));
        unmap_buffer(kArrayBuffer);
    }
    enable_attrib(0);
    attrib_pointer(0, 3, kFloat, 0, 20, nullptr);
    enable_attrib(1);
    attrib_pointer(1, 2, kFloat, 0, 20, reinterpret_cast<const void*>(uintptr_t{12}));
    program("#version 150\nout vec4 c;\nvoid main() { c = vec4(1.0, 0.5, 0.25, 1.0); }\n");
    draw_arrays(kTriangles, 0, 6);
    step("a drawn color", 255, 128, 64);

    GLuint tex[3] = {};
    e->GenTextures(3, tex);
    uint8_t picture[8 * 8 * 4];
    for (size_t i = 0; i < sizeof(picture); i += 4) {
        picture[i] = 192;
        picture[i + 1] = 128;
        picture[i + 2] = 64;
        picture[i + 3] = 255;
    }
    const auto make_texture = [&](GLuint name, GLenum format, GLsizei w, GLsizei h, GLenum type) {
        e->BindTexture(GL_TEXTURE_2D, name);
        e->TexParameteri(GL_TEXTURE_2D, kMin, static_cast<GLint>(GL_NEAREST));
        e->TexParameteri(GL_TEXTURE_2D, kMag, static_cast<GLint>(GL_NEAREST));
        tex_image(GL_TEXTURE_2D, 0, static_cast<GLint>(format), w, h, 0, GL_RGBA, type, nullptr);
    };
    e->ActiveTexture(GL_TEXTURE0);
    make_texture(tex[0], GL_RGBA8, 8, 8, GL_UNSIGNED_BYTE);
    tex_sub_image(GL_TEXTURE_2D, 0, 0, 0, 8, 8, GL_RGBA, GL_UNSIGNED_BYTE, picture);
    const GLuint copy =
        program("#version 150\nuniform sampler2D s;\nin vec2 uv;\nout vec4 c;\nvoid main() { c = texture(s, uv); }\n");
    uniform1i(uniform_location(copy, "s"), 0);
    draw_arrays(kTriangles, 0, 6);
    step("a texture", 192, 128, 64);

    // A table that turns the picture's colors around: x -> 1 - x.
    uint16_t table[256][4];
    for (uint32_t i = 0; i < 256; ++i) {
        table[i][0] = table[i][1] = table[i][2] = static_cast<uint16_t>((255 - i) * 257);
        table[i][3] = 0xffff;
    }
    e->ActiveTexture(GL_TEXTURE0 + 1);
    make_texture(tex[1], kRgba16, 256, 1, kUshort);
    tex_sub_image(GL_TEXTURE_2D, 0, 0, 0, 256, 1, GL_RGBA, kUshort, table);
    GLuint samplers[2] = {};
    gen_samplers(2, samplers);
    for (GLuint i = 0; i < 2; ++i) {
        sampler_i(samplers[i], kMin, static_cast<GLint>(GL_NEAREST));
        sampler_i(samplers[i], kMag, static_cast<GLint>(GL_NEAREST));
        bind_sampler(i, samplers[i]);
    }
    const GLuint ramp = program(
        "#version 150\nuniform sampler2D s;\nuniform sampler2D t;\nin vec2 uv;\nout vec4 c;\n"
        "void main() { vec4 v = texture(s, uv); c = vec4(texture(t, vec2(v.r, 0.5)).r, texture(t, vec2(v.g, 0.5)).g, "
        "texture(t, vec2(v.b, 0.5)).b, 1.0); }\n");
    uniform1i(uniform_location(ramp, "s"), 0);
    uniform1i(uniform_location(ramp, "t"), 1);
    draw_arrays(kTriangles, 0, 6);
    step("a 16-bit table", 63, 127, 191);

    // A frame drawn into a texture, then that texture onto the window's framebuffer.
    e->ActiveTexture(GL_TEXTURE0);
    make_texture(tex[2], GL_RGBA8, 64, 64, GL_UNSIGNED_BYTE);
    GLuint fb = 0;
    e->GenFramebuffers(1, &fb);
    e->BindFramebuffer(GL_FRAMEBUFFER, fb);
    e->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[2], 0);
    e->BindTexture(GL_TEXTURE_2D, tex[0]);
    use(copy);
    draw_arrays(kTriangles, 0, 6);
    step("into a texture", 192, 128, 64);
    e->BindFramebuffer(GL_FRAMEBUFFER, 0);
    e->BindTexture(GL_TEXTURE_2D, tex[2]);
    e->ClearBufferfv(GL_COLOR, 0, gray);
    draw_arrays(kTriangles, 0, 6);
    step("and from there", 192, 128, 64);

    e->MakeCurrent(e->dpy, nullptr, nullptr, nullptr);
    e->DestroySurface(e->dpy, surface);
    e->DestroyContext(e->dpy, ctx);
    return out;
}

}  // namespace machlator::gfx::gl
