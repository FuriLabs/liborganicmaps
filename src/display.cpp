/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Bardia Moshiri <bardia@furilabs.com>
 */

#include "private/display.h"

#include "drape/gl_functions.hpp"
#include "drape/gl_includes.hpp"
#include "drape/oglcontext.hpp"

#include <EGL/egl.h>

namespace {
std::atomic<uint64_t> next_frame{1};

std::runtime_error
egl_error(const char *operation)
{
    char message[160];
    snprintf(message, sizeof message, "%s (EGL error 0x%04x)",
             operation, unsigned(eglGetError()));
    return std::runtime_error(message);
}

struct Frame {
    unsigned width, height;
    std::mutex lock;
    std::vector<uint8_t> pixels;
    uint64_t serial = 0;
    std::function<void(uint64_t)> ready;

    Frame(unsigned width, unsigned height)
        : width(width), height(height), pixels(width * height * 4)
    {
    }
};

class Context final : public dp::OGLContext {
    EGLDisplay display;
    EGLSurface surface;
    Frame *frame;

public:
    EGLContext context;

    Context(EGLDisplay display, EGLConfig config, EGLContext share, Frame *frame) : display(display), frame(frame)
    {
        const EGLint size[] = {EGL_WIDTH, frame ? int(frame->width) : 1,
                               EGL_HEIGHT, frame ? int(frame->height) : 1, EGL_NONE};
        surface = eglCreatePbufferSurface(display, config, size);
        if (surface == EGL_NO_SURFACE)
            throw egl_error("Cannot create EGL pbuffer");

        const EGLint context_options[] = {
            EGL_CONTEXT_CLIENT_VERSION, 3,
            EGL_NONE
        };

        context = eglCreateContext(display, config, share, context_options);
        if (context == EGL_NO_CONTEXT) {
            auto error = egl_error("Cannot create EGL context");
            eglDestroySurface(display, surface);
            throw error;
        }
    }

    ~Context() override
    {
        eglDestroyContext(display, context);
        eglDestroySurface(display, surface);
    }

    void MakeCurrent() override
    {
        eglBindAPI(EGL_OPENGL_ES_API);
        eglMakeCurrent(display, surface, surface, context);
    }

    void DoneCurrent() override
    {
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    }

    void SetFramebuffer(ref_ptr<dp::BaseFramebuffer> framebuffer) override
    {
        if (framebuffer)
            framebuffer->Bind();
        else
            GLFunctions::glBindFramebuffer(0);
    }

    void Present() override
    {
        if (!frame)
            return;

        std::lock_guard guard(frame->lock);
        glReadPixels(0, 0, frame->width, frame->height, GL_RGBA, GL_UNSIGNED_BYTE, frame->pixels.data());
        frame->serial = next_frame++;
        frame->ready(frame->serial);
    }
};

class Surface final : public DisplaySurface {
    Frame frame;
    std::unique_ptr<Context> draw, upload;

public:
    Surface(unsigned width, unsigned height, std::function<void(uint64_t)> ready) : frame(width, height)
    {
        frame.ready = std::move(ready);
        auto display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (display == EGL_NO_DISPLAY || !eglInitialize(display, nullptr, nullptr))
            throw egl_error("EGL initialization failed");

        auto previous = eglQueryAPI();
        if (!eglBindAPI(EGL_OPENGL_ES_API))
            throw egl_error("Cannot bind EGL rendering API");

        try {
            std::string failure = "No compatible EGL config for OpenGL ES";
            for (EGLint render_bit : {EGL_OPENGL_ES3_BIT, EGL_OPENGL_ES2_BIT}) {
                for (int depth : {24, 16}) {
                    for (int alpha : {8, 0}) {
                        const EGLint attrs[] = {
                            EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
                            EGL_RENDERABLE_TYPE, render_bit,
                            EGL_RED_SIZE, 8,
                            EGL_GREEN_SIZE, 8,
                            EGL_BLUE_SIZE, 8,
                            EGL_ALPHA_SIZE, alpha,
                            EGL_DEPTH_SIZE, depth,
                            EGL_STENCIL_SIZE, 8,
                            EGL_NONE
                        };

                        EGLint count = 0;
                        if (!eglChooseConfig(display, attrs, nullptr, 0, &count)) {
                            failure = egl_error("Cannot query EGL configs").what();
                            continue;
                        }

                        if (!count)
                            continue;

                        std::vector<EGLConfig> configs(count);
                        if (!eglChooseConfig(display, attrs, configs.data(), count, &count)) {
                            failure = egl_error("Cannot select EGL configs").what();
                            continue;
                        }

                        /*
                         * Try each matching config until both shared contexts
                         * can be created successfully.
                         */
                        for (EGLint i = 0; i < count; ++i) {
                            try {
                                auto next_draw = std::make_unique<Context>(display, configs[i], EGL_NO_CONTEXT, &frame);
                                auto next_upload = std::make_unique<Context>(display, configs[i], next_draw->context, nullptr);
                                draw = std::move(next_draw);
                                upload = std::move(next_upload);
                                break;
                            } catch (const std::runtime_error &e) {
                                failure = e.what();
                            }
                        }

                        if (draw)
                            break;
                    }

                    if (draw)
                        break;
                }

                if (draw)
                    break;
            }

            if (!draw)
                throw std::runtime_error(failure);
        } catch (...) {
            eglBindAPI(previous);
            throw;
        }

        eglBindAPI(previous);
    }

    dp::GraphicsContext *GetDrawContext() override
    {
        return draw.get();
    }

    dp::GraphicsContext *GetResourcesUploadContext() override
    {
        return upload.get();
    }

    bool IsDrawContextCreated() const override
    {
        return true;
    }

    bool IsUploadContextCreated() const override
    {
        return true;
    }

    bool read(void *pixels, size_t bytes, size_t stride, uint64_t &serial) override
    {
        size_t row = frame.width * 4;
        if (stride < row || bytes / stride < frame.height)
            throw std::invalid_argument("Invalid pixel buffer size or stride");

        std::lock_guard guard(frame.lock);
        if (!frame.serial || serial == frame.serial)
            return false;

        auto *out = static_cast<uint8_t *>(pixels);

        /* Convert bottom-up RGBA8 to top-down BGRA8. */
        for (unsigned y = 0; y < frame.height; ++y) {
            auto *destination = out + y * stride;
            const auto *source = frame.pixels.data() + (frame.height - 1 - y) * row;
            for (size_t x = 0; x < row; x += 4) {
                destination[x] = source[x + 2];
                destination[x + 1] = source[x + 1];
                destination[x + 2] = source[x];
                destination[x + 3] = source[x + 3];
            }
        }

        serial = frame.serial;
        return true;
    }
};
}

std::unique_ptr<DisplaySurface>
create_display(unsigned width, unsigned height, std::function<void(uint64_t)> ready)
{
    return std::make_unique<Surface>(width, height, std::move(ready));
}
