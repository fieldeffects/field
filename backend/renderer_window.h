/**
 * @file field/backend/renderer_window.h
 * @brief Platform-agnostic window handle for the renderer backends.
 *
 * The renderer backends (vulkan_backend.h, opengl_backend.h) used to take a
 * GLFWwindow* directly. To let field work with SDL3 (or other windowing
 * libraries) as well, they now take a RendererWindow: an opaque handle plus
 * the platform it belongs to. The backend dispatches the platform-specific
 * bits (Vulkan instance extensions + surface creation, GL proc loading +
 * swap) on the platform tag.
 *
 * Compile-time support is selected with preprocessor defines — define any of:
 *   FIELD_PLATFORM_GLFW   — enable the GLFW path   (needs GLFW/glfw3.h)
 *   FIELD_PLATFORM_SDL3   — enable the SDL3 path    (needs SDL3/SDL.h)
 * If neither is defined, GLFW is assumed (keeps the original field_glfw.h
 * host working unchanged).
 *
 * Usage:
 *   renderer_init(&ctx, RENDERER_WINDOW_SDL3(sdl_window), w, h);   // SDL3 host
 *   renderer_init(&ctx, RENDERER_WINDOW_GLFW(glfw_window), w, h);  // GLFW host
 */
#pragma once

#include <stdint.h>

#if !defined(FIELD_PLATFORM_GLFW) && !defined(FIELD_PLATFORM_SDL3)
    #define FIELD_PLATFORM_GLFW 1
#endif

#if defined(FIELD_PLATFORM_GLFW)
    #define GLFW_INCLUDE_NONE
    #include <GLFW/glfw3.h>
#endif
#if defined(FIELD_PLATFORM_SDL3)
    #include <SDL3/SDL.h>
    #include <SDL3/SDL_vulkan.h>
#endif

/** @brief Which windowing library a RendererWindow handle belongs to. */
typedef enum {
    RENDERER_PLATFORM_NONE = 0,
    RENDERER_PLATFORM_GLFW,
    RENDERER_PLATFORM_SDL3,
} RendererPlatform;

/** @brief Opaque window handle + platform tag (not owned by the renderer). */
typedef struct RendererWindow {
    void*            handle;    ///< GLFWwindow* or SDL_Window*
    RendererPlatform platform;
} RendererWindow;

#define RENDERER_WINDOW_GLFW(w)  ((RendererWindow){ (void*)(w), RENDERER_PLATFORM_GLFW })
#define RENDERER_WINDOW_SDL3(w)  ((RendererWindow){ (void*)(w), RENDERER_PLATFORM_SDL3 })
