// G01: an SDL3 window, input translation and a Vulkan swapchain that presents, survives a resize
// and a minimise, and leaves the validation layer silent. Needs a desktop session.
#include "GpuSupport.hpp"

#include <haniya/gpu/Gpu.hpp>
#include <haniya/platform/Window.hpp>

#include <SDL3/SDL.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <array>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace haniya;
using haniya::base::codeName;
using haniya::base::ErrorCode;

namespace {
template<class T> T value(base::Result<T> result) {
    if (auto* error = std::get_if<base::Error>(&result))
        throw std::runtime_error(std::string(codeName(error->code)) + " " + error->path + ": " + error->message);
    return std::get<T>(std::move(result));
}
void ok(std::optional<base::Error> error) {
    if (error)
        throw std::runtime_error(std::string(codeName(error->code)) + " " + error->path + ": " + error->message);
}

// Clears the frame and presents it. Returns false when the window gave no image this frame.
bool frame(gpu::Device& device, gpu::Swapchain& swapchain, std::array<float, 4> colour) {
    auto image = value(swapchain.acquire());
    if (!image)
        return false;
    auto list = device.commands();
    list.beginPass({{{image, colour}}, std::nullopt});
    list.endPass();
    ok(swapchain.present(std::move(list)));
    return true;
}

double framesPerSecond(platform::Window& window, gpu::Device& device, gpu::Swapchain& swapchain) {
    window.poll();
    frame(device, swapchain, {0, 0, 0, 1});  // Rebuilds when the mode or size changed.
    const auto from = SDL_GetTicksNS();
    for (int i = 0; i < 60; ++i) {
        window.poll();
        CHECK(frame(device, swapchain, {0, i / 60.0f, 0, 1}));
    }
    return 60e9 / double(SDL_GetTicksNS() - from);
}

// Real fullscreen, both present modes, and back.
void displayModes(platform::Window& window, gpu::Device& device, gpu::Swapchain& swapchain) {
    for (const char* style : {"pointer", "resizeNwse", "text", "hidden", "default"}) ok(window.setCursor(style));
    std::cout << "windowed vsync " << framesPerSecond(window, device, swapchain) << " fps\n";
    auto* native = static_cast<SDL_Window*>(window.native());
    const auto width = window.pixelWidth();
    ok(window.setFullscreen(true));
    SDL_SyncWindow(native);
    for (int i = 0; i < 10; ++i) {
        window.poll();
        frame(device, swapchain, {0.1f, 0.1f, 0.3f, 1});
    }
    CHECK(window.fullscreen() && window.pixelWidth() > width && swapchain.width() == window.pixelWidth());
    std::cout << "fullscreen " << swapchain.width() << "x" << swapchain.height();
    for (const bool vsync : {false, true}) {
        swapchain.setVsync(vsync);
        std::cout << (vsync ? ", vsync " : ", free ") << framesPerSecond(window, device, swapchain) << " fps";
    }
    std::cout << "\n";
    ok(window.setFullscreen(false));
    SDL_SyncWindow(native);
    window.poll();
    CHECK(!window.fullscreen());
}

#ifdef _WIN32
// Input made by Windows itself rather than by SDL: the messages take the same way as from hardware.
// Moves the real pointer for a moment, so it only runs with --desktop.
void desktopInput(platform::Window& window) {
    auto* native = static_cast<SDL_Window*>(window.native());
    const auto hwnd = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(native), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    SDL_RaiseWindow(native);
    SDL_SyncWindow(native);
    window.poll();
    CHECK(GetForegroundWindow() == hwnd);
    ok(window.setMouseLocked(true));
    window.poll();
    CHECK(window.mouseLocked());
    float dx = 0, dy = 0;
    // Far more than the window is wide: a locked mouse has no edges.
    for (int i = 0; i < 50; ++i) {
        INPUT move{};
        move.type = INPUT_MOUSE;
        move.mi.dx = 40;
        move.mi.dy = -10;
        move.mi.dwFlags = MOUSEEVENTF_MOVE;
        CHECK(SendInput(1, &move, sizeof move) == 1);
        SDL_Delay(5);
        for (const auto& event : window.poll())
            if (const auto* m = std::get_if<platform::MouseMoveEvent>(&event)) { dx += m->dx; dy += m->dy; }
    }
    std::cout << "locked mouse moved " << dx << ", " << dy << " in a window " << window.logicalWidth() << " wide\n";
    CHECK(dx > float(window.logicalWidth()) && dy < 0);
    POINT at{};
    RECT box{};
    CHECK(GetCursorPos(&at) && GetWindowRect(hwnd, &box) && PtInRect(&box, at));
    ok(window.setMouseLocked(false));
    CHECK(!window.mouseLocked());

    CHECK(InitializeTouchInjection(2, TOUCH_FEEDBACK_NONE));
    POINTER_TOUCH_INFO finger{};
    finger.pointerInfo.pointerType = PT_TOUCH;
    finger.pointerInfo.ptPixelLocation = {(box.left + box.right) / 2, (box.top + box.bottom) / 2};
    bool began = false, moved = false, ended = false;
    const UINT32 phases[] = {POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT,
                             POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT, POINTER_FLAG_UP};
    for (const auto flags : phases) {
        finger.pointerInfo.pointerFlags = flags;
        if (flags & POINTER_FLAG_UPDATE) finger.pointerInfo.ptPixelLocation.x += 30;
        CHECK(InjectTouchInput(1, &finger));
        SDL_Delay(30);
        for (const auto& event : window.poll())
            if (const auto* t = std::get_if<platform::TouchEvent>(&event)) {
                began |= t->phase == platform::TouchPhase::Began && t->x > 0 && t->x < float(window.logicalWidth());
                moved |= t->phase == platform::TouchPhase::Moved && t->dx > 0;
                ended |= t->phase == platform::TouchPhase::Ended;
            }
    }
    std::cout << "injected touch: began " << began << ", moved " << moved << ", ended " << ended << "\n";
    CHECK(began && moved && ended);
}
#endif
}

int main(int argc, char** argv) try {
    bool requireValidation = false, desktop = false;
    for (int i = 1; i < argc; ++i) {
        requireValidation |= std::string(argv[i]) == "--require-validation";
        desktop |= std::string(argv[i]) == "--desktop";
    }
    ok(platform::initialize());
    CHECK(platform::vulkanInstanceExtensions().empty());
    ok(platform::loadVulkan(gputest::testLoader()));
    ok(platform::loadVulkan(gputest::testLoader()));  // idempotent
    CHECK(gputest::codeOf(platform::loadVulkan(gputest::testLoader() + ".different")) == ErrorCode::Conflict);
    CHECK(!platform::vulkanInstanceExtensions().empty());
    CHECK(std::get<base::Error>(platform::Window::create({"bad", 0, 10})).code == ErrorCode::OutOfRange);
    auto window = value(platform::Window::create({"HaniyaEngine G01", 320, 240, true, false, platform::WindowSurface::Vulkan}));
    auto flags = SDL_GetWindowFlags(static_cast<SDL_Window*>(window->native()));
    CHECK((flags & SDL_WINDOW_VULKAN) && !(flags & SDL_WINDOW_OPENGL));
    CHECK(window->pixelWidth() >= 320 && window->pixelHeight() >= 240);

    // Input: SDL events become engine events for the window they address.
    SDL_Event e{};
    e.type = SDL_EVENT_KEY_DOWN;
    e.key.windowID = SDL_GetWindowID(static_cast<SDL_Window*>(window->native()));
    e.key.scancode = SDL_SCANCODE_A;
    e.key.down = true;
    CHECK(SDL_PushEvent(&e));
    e = {};
    e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    e.button.windowID = SDL_GetWindowID(static_cast<SDL_Window*>(window->native()));
    e.button.button = SDL_BUTTON_RIGHT;
    e.button.down = true;
    e.button.x = 10;
    e.button.y = 20;
    CHECK(SDL_PushEvent(&e));
    e = {};
    e.type = SDL_EVENT_QUIT;
    CHECK(SDL_PushEvent(&e));
    bool key = false, button = false, quit = false;
    for (auto& event : window->poll()) {
        if (auto* k = std::get_if<platform::KeyEvent>(&event))
            key |= k->key == platform::Key::A && k->down && !k->repeat;
        if (auto* b = std::get_if<platform::MouseButtonEvent>(&event))
            button |= b->button == platform::MouseButton::Right && b->down && b->x == 10 && b->y == 20;
        quit |= std::holds_alternative<platform::QuitEvent>(event);
    }
    CHECK(key && button && quit);

    gpu::InstanceOptions options = gputest::testInstance(true, true);
    auto instance = value(gpu::Instance::create(options));
    if (requireValidation)
        CHECK(instance->validating());
    auto device = value(instance->createDevice());
    std::cout << "presenting on " << device->adapter().name << "\n";
    {
        auto ordinary = value(platform::Window::create({"plain", 64, 64, false, true}));
        CHECK(gputest::codeOf(device->createSwapchain(*ordinary)) == ErrorCode::InvalidValue);
    }
    {
        // A non-presenting instance refuses to build a swapchain.
        auto plain = value(gpu::Instance::create(gputest::testInstance(false)));
        auto offscreen = value(plain->createDevice());
        CHECK(std::get<base::Error>(offscreen->createSwapchain(*window)).code == ErrorCode::InvalidValue);
    }
    auto swapchain = value(device->createSwapchain(*window));
    std::cout << "swapchain " << swapchain->width() << "x" << swapchain->height() << " " << gpu::formatName(swapchain->format()) << "\n";
    CHECK(swapchain->width() == window->pixelWidth() && swapchain->height() == window->pixelHeight());

    int presented = 0;
    for (int i = 0; i < 30; ++i) {
        window->poll();
        presented += frame(*device, *swapchain, {i / 30.0f, 0.2f, 0.4f, 1});
    }
    CHECK(presented == 30);
    // A second acquire without present is refused, then the frame completes normally.
    auto image = value(swapchain->acquire());
    CHECK(image);
    CHECK(std::holds_alternative<base::Error>(swapchain->acquire()));
    auto list = device->commands();
    list.beginPass({{{image, std::array<float, 4>{0, 0, 0, 1}}}, std::nullopt});
    list.endPass();
    ok(swapchain->present(std::move(list)));
    // Swapchain images belong to the swapchain.
    CHECK(device->destroy(image).has_value());

    SDL_SetWindowSize(static_cast<SDL_Window*>(window->native()), 400, 300);
    SDL_SyncWindow(static_cast<SDL_Window*>(window->native()));
    bool resized = false;
    for (int i = 0; i < 30; ++i) {
        for (auto& event : window->poll())
            resized |= std::holds_alternative<platform::ResizeEvent>(event);
        frame(*device, *swapchain, {0.2f, 0.4f, i / 30.0f, 1});
    }
    std::cout << "after resize " << swapchain->width() << "x" << swapchain->height() << "\n";
    CHECK(resized);
    CHECK(swapchain->width() == window->pixelWidth() && swapchain->height() == window->pixelHeight());

    SDL_MinimizeWindow(static_cast<SDL_Window*>(window->native()));
    SDL_SyncWindow(static_cast<SDL_Window*>(window->native()));
    for (int i = 0; i < 5; ++i) {
        window->poll();
        frame(*device, *swapchain, {0, 0, 0, 1});  // minimised: no image, no error
    }
    SDL_RestoreWindow(static_cast<SDL_Window*>(window->native()));
    SDL_SyncWindow(static_cast<SDL_Window*>(window->native()));
    int after = 0;
    for (int i = 0; i < 20; ++i) {
        window->poll();
        after += frame(*device, *swapchain, {0.1f, 0.6f, 0.3f, 1});
    }
    CHECK(after > 0);

    displayModes(*window, *device, *swapchain);
#ifdef _WIN32
    if (desktop) desktopInput(*window);
#else
    (void)desktop;
#endif

    swapchain.reset();
    device.reset();
    gputest::requireClean(*instance);
    instance.reset();
    window.reset();
    platform::shutdown();
    CHECK(platform::vulkanInstanceExtensions().empty());
    std::cout << "presented " << presented + after + 31 << " frames; validation " << (requireValidation ? "clean" : "not required") << "\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "FAIL: " << e.what() << "\n";
    return 1;
}
