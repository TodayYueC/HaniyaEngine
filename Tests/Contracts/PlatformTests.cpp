// SDL-only contracts. No desktop, graphics loader or audio device required.
#include <haniya/platform/Window.hpp>

#include <SDL3/SDL.h>

#include <iostream>
#include <stdexcept>

using namespace haniya::platform;

namespace {
#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while (false)

void ok(std::optional<Error> error) {
    if (error)
        throw std::runtime_error(error->message);
}

std::unique_ptr<Window> plain(const char* title) {
    auto result = Window::create({title, 320, 240, true, true});
    if (auto* error = std::get_if<Error>(&result))
        throw std::runtime_error(error->message);
    auto window = std::get<std::unique_ptr<Window>>(std::move(result));
    auto flags = SDL_GetWindowFlags(static_cast<SDL_Window*>(window->native()));
    CHECK(!(flags & (SDL_WINDOW_VULKAN | SDL_WINDOW_OPENGL)));
    CHECK(flags & SDL_WINDOW_HIGH_PIXEL_DENSITY);
    CHECK(window->pixelWidth() == 320 && window->pixelHeight() == 240);
    return window;
}

void push(SDL_WindowID id, SDL_EventType type, int width = 0, int height = 0) {
    SDL_Event event{};
    event.type = type;
    event.window.windowID = id;
    event.window.data1 = width;
    event.window.data2 = height;
    CHECK(SDL_PushEvent(&event));
}

void windowEvents() {
    auto first = plain("first");
    auto second = plain("second");
    auto* native = static_cast<SDL_Window*>(second->native());
    auto a = SDL_GetWindowID(static_cast<SDL_Window*>(first->native()));
    auto b = SDL_GetWindowID(native);
    ok(second->setTextInput(true));
    CHECK(SDL_TextInputActive(native));
    first->poll();
    second->poll();

    push(b, SDL_EVENT_WINDOW_FOCUS_GAINED);
    SDL_Event text{};
    text.type = SDL_EVENT_TEXT_INPUT;
    text.text.windowID = b;
    text.text.text = "中文输入";
    CHECK(SDL_PushEvent(&text));
    push(a, SDL_EVENT_WINDOW_CLOSE_REQUESTED);
    // Logical size and drawable size differ on high-density displays.
    push(b, SDL_EVENT_WINDOW_RESIZED, 320, 240);
    push(b, SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED, 640, 480);
    push(b, SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED);
    push(b, SDL_EVENT_WINDOW_MINIMIZED);
    push(b, SDL_EVENT_WINDOW_RESTORED);
    push(b, SDL_EVENT_WINDOW_FOCUS_LOST);
    SDL_Event quit{};
    quit.type = SDL_EVENT_QUIT;
    CHECK(SDL_PushEvent(&quit));

    auto local = first->poll();
    CHECK(local.size() == 2);
    CHECK(std::holds_alternative<CloseEvent>(local[0]));
    CHECK(std::holds_alternative<QuitEvent>(local[1]));
    CHECK(first->poll().empty());
    auto routed = second->poll();
    CHECK(routed.size() == 8);
    CHECK(std::get<FocusEvent>(routed[0]).focused);
    CHECK(std::get<TextEvent>(routed[1]).utf8 == "中文输入");
    auto resize = std::get<ResizeEvent>(routed[2]);
    CHECK(resize.width == 640 && resize.height == 480);
    CHECK(std::get<DisplayScaleEvent>(routed[3]).scale == SDL_GetWindowDisplayScale(native));
    CHECK(std::get<MinimizeEvent>(routed[4]).minimized);
    CHECK(!std::get<MinimizeEvent>(routed[5]).minimized);
    CHECK(!std::get<FocusEvent>(routed[6]).focused);
    CHECK(std::holds_alternative<QuitEvent>(routed[7]));
    CHECK(second->poll().empty());
    ok(second->setTextInput(false));
    CHECK(!SDL_TextInputActive(native));
}
}

int main() try {
    CHECK(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    CHECK(std::holds_alternative<Error>(Window::create({})));
    // A separate SDL user must survive platform shutdown.
    CHECK(SDL_InitSubSystem(SDL_INIT_EVENTS));
    ok(initialize());
    ok(initialize());
    CHECK(!SDL_WasInit(SDL_INIT_AUDIO));
    CHECK(vulkanInstanceExtensions().empty());
    CHECK(loadVulkan("missing-haniya-vulkan-loader").has_value());
    CHECK(vulkanInstanceExtensions().empty());
    windowEvents();
    shutdown();
    shutdown();
    CHECK(!SDL_WasInit(SDL_INIT_VIDEO));
    CHECK(SDL_WasInit(SDL_INIT_EVENTS));
    CHECK(std::holds_alternative<Error>(Window::create({})));
    ok(initialize());
    plain("restarted");
    shutdown();
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    SDL_Quit();
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAIL: " << error.what() << "\n";
    shutdown();
    SDL_Quit();
    return 1;
}
