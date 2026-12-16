#include <haniya/platform/Window.hpp>

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <iterator>
#include <deque>
#include <map>

namespace haniya::platform {
namespace {
bool started = false;
// Events read from SDL but addressed to another window wait here until that window polls.
std::map<SDL_WindowID, std::deque<Event>>& pending() {
    static std::map<SDL_WindowID, std::deque<Event>> queue;
    return queue;
}

Error failure(std::string_view what) {
    return Error{base::ErrorCode::GpuUnavailable, "platform", std::string(what) + ": " + SDL_GetError()};
}

std::optional<std::pair<SDL_WindowID, Event>> translate(const SDL_Event& e) {
    switch (e.type) {
    case SDL_EVENT_QUIT: return std::pair{SDL_WindowID{0}, Event{QuitEvent{}}};
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED: return std::pair{e.window.windowID, Event{CloseEvent{}}};
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        return std::pair{e.window.windowID, Event{ResizeEvent{static_cast<std::uint32_t>(e.window.data1),
                                                              static_cast<std::uint32_t>(e.window.data2)}}};
    case SDL_EVENT_WINDOW_FOCUS_GAINED: return std::pair{e.window.windowID, Event{FocusEvent{true}}};
    case SDL_EVENT_WINDOW_FOCUS_LOST: return std::pair{e.window.windowID, Event{FocusEvent{false}}};
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        return std::pair{e.key.windowID, Event{KeyEvent{static_cast<Key>(e.key.scancode),
                                                        static_cast<std::uint16_t>(e.key.scancode),
                                                        e.key.down, e.key.repeat}}};
    case SDL_EVENT_TEXT_INPUT: return std::pair{e.text.windowID, Event{TextEvent{e.text.text ? e.text.text : ""}}};
    case SDL_EVENT_MOUSE_MOTION:
        return std::pair{e.motion.windowID, Event{MouseMoveEvent{e.motion.x, e.motion.y, e.motion.xrel, e.motion.yrel}}};
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        return std::pair{e.button.windowID, Event{MouseButtonEvent{static_cast<MouseButton>(e.button.button),
                                                                   e.button.down, e.button.x, e.button.y}}};
    case SDL_EVENT_MOUSE_WHEEL: return std::pair{e.wheel.windowID, Event{WheelEvent{e.wheel.x, e.wheel.y}}};
    default: return std::nullopt;
    }
}
}

std::optional<Error> initialize(const std::string& vulkanLoader) {
    if (started)
        return std::nullopt;
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_GAMEPAD))
        return failure("SDL_Init");
    if (!SDL_Vulkan_LoadLibrary(vulkanLoader.empty() ? nullptr : vulkanLoader.c_str())) {
        auto error = failure("Vulkan loader");
        SDL_Quit();
        return error;
    }
    started = true;
    return std::nullopt;
}

void shutdown() {
    if (!started)
        return;
    pending().clear();
    SDL_Vulkan_UnloadLibrary();
    SDL_Quit();
    started = false;
}

std::vector<std::string> vulkanInstanceExtensions() {
    std::vector<std::string> names;
    Uint32 count = 0;
    if (const char* const* list = SDL_Vulkan_GetInstanceExtensions(&count))
        for (Uint32 i = 0; i < count; ++i)
            names.emplace_back(list[i]);
    return names;
}

struct Window::Impl {
    SDL_Window* window = nullptr;
    SDL_WindowID id = 0;
};

Window::Window(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

Window::~Window() {
    if (impl_ && impl_->window) {
        pending().erase(impl_->id);
        SDL_DestroyWindow(impl_->window);
    }
}

Result<std::unique_ptr<Window>> Window::create(const WindowDesc& desc) {
    if (!started)
        return Error{base::ErrorCode::InvalidValue, "platform", "platform::initialize was not called"};
    if (desc.width == 0 || desc.height == 0 || desc.width > 16384 || desc.height > 16384)
        return Error{base::ErrorCode::OutOfRange, "window.size", "window size must be 1..16384 pixels"};
    SDL_WindowFlags flags = SDL_WINDOW_VULKAN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (desc.resizable)
        flags |= SDL_WINDOW_RESIZABLE;
    if (desc.hidden)
        flags |= SDL_WINDOW_HIDDEN;
    SDL_Window* window = SDL_CreateWindow(desc.title.c_str(), static_cast<int>(desc.width), static_cast<int>(desc.height), flags);
    if (!window)
        return failure("SDL_CreateWindow");
    auto impl = std::make_unique<Impl>();
    impl->window = window;
    impl->id = SDL_GetWindowID(window);
    pending()[impl->id];  // every live window has a queue, so a quit request reaches all of them
    return std::unique_ptr<Window>(new Window(std::move(impl)));
}

std::vector<Event> Window::poll() {
    SDL_PumpEvents();
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        auto item = translate(e);
        if (!item)
            continue;
        if (std::holds_alternative<QuitEvent>(item->second)) {
            for (auto& [id, queue] : pending())
                queue.push_back(QuitEvent{});
            continue;
        }
        pending()[item->first].push_back(std::move(item->second));
    }
    std::vector<Event> out;
    auto& mine = pending()[impl_->id];
    out.assign(std::make_move_iterator(mine.begin()), std::make_move_iterator(mine.end()));
    mine.clear();
    return out;
}

std::uint32_t Window::pixelWidth() const {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(impl_->window, &w, &h);
    return static_cast<std::uint32_t>(std::max(w, 0));
}

std::uint32_t Window::pixelHeight() const {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(impl_->window, &w, &h);
    return static_cast<std::uint32_t>(std::max(h, 0));
}

bool Window::minimized() const { return (SDL_GetWindowFlags(impl_->window) & SDL_WINDOW_MINIMIZED) != 0; }

void Window::setTitle(const std::string& title) { SDL_SetWindowTitle(impl_->window, title.c_str()); }

void* Window::native() const noexcept { return impl_->window; }
}
