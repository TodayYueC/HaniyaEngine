// G01: an SDL3 window, input translation and a Vulkan swapchain that presents, survives a resize
// and a minimise, and leaves the validation layer silent. Needs a desktop session.
#include <haniya/gpu/Gpu.hpp>
#include <haniya/platform/Window.hpp>

#include <SDL3/SDL.h>

#include <array>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace haniya;
using haniya::base::codeName;
using haniya::base::ErrorCode;

#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while(false)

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
}

int main(int argc, char** argv) try {
    bool requireValidation = argc > 1 && std::string(argv[1]) == "--require-validation";
    ok(platform::initialize());
    ok(platform::initialize());  // idempotent
    CHECK(!platform::vulkanInstanceExtensions().empty());
    CHECK(std::get<base::Error>(platform::Window::create({"bad", 0, 10})).code == ErrorCode::OutOfRange);
    auto window = value(platform::Window::create({"HaniyaEngine G01", 320, 240, true, false}));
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

    gpu::InstanceOptions options;
    options.validation = true;
    options.presentation = true;
    auto instance = value(gpu::Instance::create(options));
    if (requireValidation)
        CHECK(instance->validating());
    auto device = value(instance->createDevice());
    std::cout << "presenting on " << device->adapter().name << "\n";
    {
        // A non-presenting instance refuses to build a swapchain.
        auto plain = value(gpu::Instance::create({}));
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

    swapchain.reset();
    device.reset();
    auto diagnostics = instance->diagnostics();
    for (auto& m : diagnostics.messages)
        std::cout << m << "\n";
    CHECK(diagnostics.errors == 0 && diagnostics.warnings == 0);
    instance.reset();
    window.reset();
    platform::shutdown();
    std::cout << "presented " << presented + after + 31 << " frames; validation " << (requireValidation ? "clean" : "not required") << "\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "FAIL: " << e.what() << "\n";
    return 1;
}
