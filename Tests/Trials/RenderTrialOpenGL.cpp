#include "RenderTrial.hpp"
#include "Graphics/FrameRenderer.hpp"
#include <raylib.h>
#include <external/glad.h>
#define GLFW_INCLUDE_NONE
#include <external/glfw/include/GLFW/glfw3.h>
#include <iostream>

namespace trial {
namespace gl = haniya::gfx;

struct Window {
    Window() {
        SetTraceLogLevel(LOG_WARNING);
        SetConfigFlags(FLAG_WINDOW_HIDDEN);
        InitWindow(64, 64, "G04");
        if (!IsWindowReady() || !glGetQueryObjectui64v)
            throw std::runtime_error("OpenGL timer unavailable");
        std::cout << glGetString(GL_RENDERER) << std::endl;
        std::cout << "driver=" << glGetString(GL_VERSION) << " vendor=" << glGetString(GL_VENDOR) << std::endl;
    }
    ~Window() { CloseWindow(); }
};
struct OpenGL final : Backend {
    Window window;
    gl::RaylibDevice objects;
    r::DeviceCache resources{objects};
    gl::Shaders shaders;
    gl::Renderer renderer{objects, resources, shaders};
    RenderTexture target = LoadRenderTexture(width, height);
    GLuint query{};
    gl::Options options;
    explicit OpenGL(bool matched) {
        if (matched) {
            using ClipControl = void (GLAD_API_PTR *)(GLenum, GLenum);
            auto clip = reinterpret_cast<ClipControl>(glfwGetProcAddress("glClipControl"));
            if (!clip || !glfwExtensionSupported("GL_ARB_clip_control"))
                throw std::runtime_error("matched GL requires ARB_clip_control");
            // The bundled 3.3 loader lacks ARB_clip_control. Resolve it only for
            // the matched workload. Normal runs keep the original GL convention.
            constexpr GLenum zeroToOne = 0x935F;
            clip(GL_UPPER_LEFT, zeroToOne);
            glDisable(GL_DITHER);
            glBindRenderbuffer(GL_RENDERBUFFER, target.depth.id);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT32F, width, height);
            glBindRenderbuffer(GL_RENDERBUFFER, 0);
            glBindFramebuffer(GL_FRAMEBUFFER, target.id);
            const auto status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            if (status != GL_FRAMEBUFFER_COMPLETE || glGetError() != GL_NO_ERROR)
                throw std::runtime_error("cannot configure matched GL depth");
            options.upperLeftZeroToOne = true;
        }
        glGenQueries(1, &query);
    }
    unsigned row(unsigned y) const { return options.upperLeftZeroToOne ? y : height - 1 - y; }
    ~OpenGL() override {
        glDeleteQueries(1, &query);
        UnloadRenderTexture(target);
    }
    r::DeviceCache &cache() override { return resources; }
    std::uint64_t bytes() override { return 0; }
    void writeStages(std::ostream &, int) override {}
    void draw(const r::Frame &frame, Sample &s) override {
        const auto a = Clock::now();
        glBeginQuery(GL_TIME_ELAPSED, query);
        auto stats = take(renderer.draw(frame, target, options));
        glEndQuery(GL_TIME_ELAPSED);
        const auto b = Clock::now();
        glFlush();
        const auto c = Clock::now();
        glFinish();
        const auto d = Clock::now();
        GLuint64 elapsed{};
        glGetQueryObjectui64v(query, GL_QUERY_RESULT, &elapsed);
        if (glGetError() != GL_NO_ERROR || !stats.fallbacks.empty())
            throw std::runtime_error("OpenGL draw failed");
        s.record = ms(b - a);
        s.submit = ms(c - b);
        s.wait = ms(d - c);
        s.gpu = double(elapsed) / 1e6;
        s.draws = stats.drawCalls;
        for (const auto &i : frame.items)
            s.triangles += i.count / 3;
    }
    void capture(std::ostream &out) override {
        Image image = LoadImageFromTexture(target.texture);
        if (!image.data)
            throw std::runtime_error("readback failed");
        for (unsigned y = 0; y < height; ++y)
            out.write(static_cast<const char *>(image.data) + row(y) * width * 4, width * 4);
        UnloadImage(image);
    }
    std::vector<std::uint32_t> captureIds(const r::Frame& frame) override {
        take(renderer.drawIds(frame,target,options));
        Image image = LoadImageFromTexture(target.texture);
        if (!image.data) throw std::runtime_error("ID readback failed");
        std::vector<std::uint32_t> ids(width*height);
        for (unsigned y = 0; y < height; ++y)
            for (unsigned x = 0; x < width; ++x) {
                const auto pixel = static_cast<Color*>(image.data)[row(y)*width+x];
                ids[y*width+x] = gl::Renderer::decode(pixel.r,pixel.g,pixel.b);
            }
        UnloadImage(image);
        return ids;
    }
};

std::unique_ptr<Backend> createOpenGL(bool matched) {
    return std::make_unique<OpenGL>(matched);
}
} // namespace trial
