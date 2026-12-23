#include "Gamepads.hpp"

#include <SDL3/SDL.h>
#if HANIYA_RENDER_VULKAN
#include <SDL3/SDL_vulkan.h>
#endif

#include <algorithm>
#include <cmath>
#include <iterator>
#include <deque>
#include <map>
#include <utility>

namespace haniya::platform {
namespace {
constexpr SDL_InitFlags subsystems = SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_GAMEPAD;
bool started = false;
std::optional<std::string> loadedVulkan;
// Events read from SDL but addressed to another window wait here until that window polls.
struct Inbox {
    std::deque<Event> events;
    Window::NativeEventHook hook = nullptr;
    void* user = nullptr;
};
std::map<SDL_WindowID, Inbox>& pending() {
    static std::map<SDL_WindowID, Inbox> queue;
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
    case SDL_EVENT_WINDOW_MINIMIZED:
    case SDL_EVENT_WINDOW_RESTORED:
        return std::pair{e.window.windowID, Event{MinimizeEvent{e.type == SDL_EVENT_WINDOW_MINIMIZED}}};
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
        if (auto* window = SDL_GetWindowFromID(e.window.windowID))
            return std::pair{e.window.windowID, Event{DisplayScaleEvent{SDL_GetWindowDisplayScale(window)}}};
        return std::nullopt;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        return std::pair{e.key.windowID, Event{KeyEvent{static_cast<Key>(e.key.scancode),
                                                        static_cast<std::uint16_t>(e.key.scancode),
                                                        e.key.down, e.key.repeat}}};
    case SDL_EVENT_TEXT_INPUT: return std::pair{e.text.windowID, Event{TextEvent{e.text.text ? e.text.text : ""}}};
    case SDL_EVENT_TEXT_EDITING:
        return std::pair{e.edit.windowID, Event{CompositionEvent{e.edit.text ? e.edit.text : "", std::uint32_t(std::max(e.edit.start, 0)),
                                                                 std::uint32_t(std::max(e.edit.length, 0))}}};
    case SDL_EVENT_WINDOW_DISPLAY_CHANGED: return std::pair{e.window.windowID, Event{DisplaysEvent{}}};
    case SDL_EVENT_MOUSE_MOTION:
        return std::pair{e.motion.windowID, Event{MouseMoveEvent{e.motion.x, e.motion.y, e.motion.xrel, e.motion.yrel}}};
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        return std::pair{e.button.windowID, Event{MouseButtonEvent{static_cast<MouseButton>(e.button.button),
                                                                   e.button.down, e.button.x, e.button.y}}};
    case SDL_EVENT_MOUSE_WHEEL: return std::pair{e.wheel.windowID, Event{WheelEvent{e.wheel.x, e.wheel.y}}};
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED: {
        // SDL reports fingers relative to the window; the mouse uses window units.
        int w = 0, h = 0;
        auto* window = SDL_GetWindowFromID(e.tfinger.windowID);
        if (!window || !SDL_GetWindowSize(window, &w, &h)) return std::nullopt;
        const auto phase = e.type == SDL_EVENT_FINGER_DOWN ? TouchPhase::Began
                         : e.type == SDL_EVENT_FINGER_MOTION ? TouchPhase::Moved : TouchPhase::Ended;
        return std::pair{e.tfinger.windowID, Event{TouchEvent{e.tfinger.fingerID, phase, e.tfinger.x * float(w), e.tfinger.y * float(h),
                                                              e.tfinger.dx * float(w), e.tfinger.dy * float(h), e.tfinger.pressure}}};
    }
    case SDL_EVENT_LOCALE_CHANGED: return std::pair{SDL_WindowID{0}, Event{LocaleEvent{}}};
    default:
        if (e.type >= SDL_EVENT_DISPLAY_FIRST && e.type <= SDL_EVENT_DISPLAY_LAST) return std::pair{SDL_WindowID{0}, Event{DisplaysEvent{}}};
        return std::nullopt;
    }
}

std::vector<SDL_DisplayID> displayIds() {
    int count = 0;
    std::vector<SDL_DisplayID> out;
    if (auto* list = SDL_GetDisplays(&count)) {
        out.assign(list, list + count);
        SDL_free(list);
    }
    const auto main = std::find(out.begin(), out.end(), SDL_GetPrimaryDisplay());
    if (main != out.end()) std::rotate(out.begin(), main, main + 1);
    return out;
}
}

std::string clipboard() {
    auto* text = SDL_GetClipboardText();
    std::string out = text ? text : "";
    SDL_free(text);
    return out;
}
std::optional<Error> setClipboard(const std::string& text) {
    if (SDL_SetClipboardText(text.c_str())) return std::nullopt;
    return failure("SDL_SetClipboardText");
}

std::string preferredLanguage() {
    std::string out;
    if (auto** list = SDL_GetPreferredLocales(nullptr)) {
        if (list[0] && list[0]->language) {
            out = list[0]->language;
            if (list[0]->country) out += std::string("-") + list[0]->country;
        }
        SDL_free(list);
    }
    return out;
}

std::vector<Display> displays() {
    std::vector<Display> out;
    for (const auto id : displayIds()) {
        SDL_Rect area{};
        const auto* mode = SDL_GetCurrentDisplayMode(id);
        if (!mode || !SDL_GetDisplayBounds(id, &area)) continue;  // Unplugged since it was listed.
        const char* name = SDL_GetDisplayName(id);
        out.push_back({name ? name : "", area.x, area.y, std::uint32_t(area.w), std::uint32_t(area.h), mode->refresh_rate,
                       std::max(SDL_GetDisplayContentScale(id), 0.0f)});
    }
    return out;
}

Result<std::string> dataFolder(const std::string& organization, const std::string& application) {
    auto* path = SDL_GetPrefPath(organization.c_str(), application.c_str());
    if (!path) return failure("SDL_GetPrefPath");
    std::string out = path;
    SDL_free(path);
    return out;
}

std::optional<Error> initialize(bool drawsComposition) {
    if (started)
        return std::nullopt;
    if (drawsComposition) SDL_SetHint(SDL_HINT_IME_IMPLEMENTED_UI, "composition");
    if (!SDL_InitSubSystem(subsystems))
        return failure("SDL_InitSubSystem");
    started = true;
    return std::nullopt;
}

std::optional<Error> loadVulkan(const std::string& loader) {
    if (!started)
        return Error{base::ErrorCode::InvalidValue, "platform", "platform::initialize was not called"};
#if HANIYA_RENDER_VULKAN
    if (loadedVulkan && *loadedVulkan != loader)
        return Error{base::ErrorCode::Conflict, "platform.loader", "a different Vulkan loader is already active"};
    if (!loadedVulkan) {
        if (!SDL_Vulkan_LoadLibrary(loader.empty() ? nullptr : loader.c_str()))
            return failure("Vulkan loader");
        loadedVulkan = loader;
    }
    return std::nullopt;
#else
    (void)loader;
    return Error{base::ErrorCode::Unsupported, "platform.loader", "Vulkan support is disabled"};
#endif
}

void shutdown() {
    if (!started)
        return;
    pending().clear();
    gamepads::close();
#if HANIYA_RENDER_VULKAN
    if (loadedVulkan) {
        SDL_Vulkan_UnloadLibrary();
        loadedVulkan.reset();
    }
#endif
    SDL_QuitSubSystem(subsystems);
    started = false;
}

std::vector<std::string> vulkanInstanceExtensions() {
    std::vector<std::string> names;
#if HANIYA_RENDER_VULKAN
    if (!loadedVulkan)
        return names;
    Uint32 count = 0;
    if (const char* const* list = SDL_Vulkan_GetInstanceExtensions(&count))
        for (Uint32 i = 0; i < count; ++i)
            names.emplace_back(list[i]);
#endif
    return names;
}

struct Window::Impl {
    SDL_Window* window = nullptr;
    SDL_WindowID id = 0;
    SDL_Cursor* cursor = nullptr;
};

Window::Window(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

Window::~Window() {
    if (impl_ && impl_->window) {
        pending().erase(impl_->id);
        SDL_DestroyWindow(impl_->window);
        SDL_DestroyCursor(impl_->cursor);
    }
}

Result<std::unique_ptr<Window>> Window::create(const WindowDesc& desc) {
    if (!started)
        return Error{base::ErrorCode::InvalidValue, "platform", "platform::initialize was not called"};
    if (desc.width == 0 || desc.height == 0 || desc.width > 16384 || desc.height > 16384)
        return Error{base::ErrorCode::OutOfRange, "window.size", "window size must be 1..16384 pixels, the largest SDL creates"};
    SDL_WindowFlags flags = SDL_WINDOW_HIGH_PIXEL_DENSITY;
    switch (desc.surface) {
    case WindowSurface::Plain: break;
    case WindowSurface::Vulkan:
        if (!loadedVulkan) {
            if (auto error = loadVulkan())
                return *error;
        }
        flags |= SDL_WINDOW_VULKAN;
        break;
    case WindowSurface::OpenGL:
        flags |= SDL_WINDOW_OPENGL;
        break;
    default:
        return Error{base::ErrorCode::InvalidValue, "window.surface", "unknown window surface"};
    }
    if (desc.resizable)
        flags |= SDL_WINDOW_RESIZABLE;
    if (desc.hidden)
        flags |= SDL_WINDOW_HIDDEN;
    if (desc.fullscreen)
        flags |= SDL_WINDOW_FULLSCREEN;
    SDL_Window* window = SDL_CreateWindow(desc.title.c_str(), static_cast<int>(desc.width), static_cast<int>(desc.height), flags);
    if (!window)
        return failure("SDL_CreateWindow");
    auto impl = std::make_unique<Impl>();
    impl->window = window;
    impl->id = SDL_GetWindowID(window);
    // Every live window has a queue, so a quit request reaches all of them.
    for (auto& event : gamepads::connected()) pending()[impl->id].events.push_back(std::move(event));
    pending().try_emplace(impl->id);
    return std::unique_ptr<Window>(new Window(std::move(impl)));
}

void Window::setNativeEventHook(NativeEventHook hook, void* user) {
    auto& inbox = pending().at(impl_->id);
    inbox.hook = hook;
    inbox.user = user;
}

std::vector<Event> Window::poll() {
    SDL_PumpEvents();
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        // Dispatch immediately: pointers in e (notably text input) cannot be queued.
        for (auto& [id, inbox] : pending()) {
            if (!inbox.hook)
                continue;
            auto* target = SDL_GetWindowFromEvent(&e);
            if (!target || SDL_GetWindowID(target) == id)
                inbox.hook(&e, inbox.user);
        }
        if (auto pad = gamepads::translate(e)) {
            for (auto& [id, queue] : pending())
                queue.events.push_back(*pad);
            continue;
        }
        auto item = translate(e);
        if (!item)
            continue;
        if (!item->first) {
            for (auto& [id, queue] : pending()) queue.events.push_back(item->second);
            continue;
        }
        if (auto it = pending().find(item->first); it != pending().end())
            it->second.events.push_back(std::move(item->second));
    }
    std::vector<Event> out;
    auto& mine = pending()[impl_->id].events;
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

std::uint32_t Window::logicalWidth() const {
    int w = 0, h = 0;
    SDL_GetWindowSize(impl_->window, &w, &h);
    return static_cast<std::uint32_t>(std::max(w, 0));
}

std::uint32_t Window::logicalHeight() const {
    int w = 0, h = 0;
    SDL_GetWindowSize(impl_->window, &w, &h);
    return static_cast<std::uint32_t>(std::max(h, 0));
}

float Window::displayScale() const {
    const float s = SDL_GetWindowDisplayScale(impl_->window);
    return s > 0.0f ? s : 1.0f;
}

void Window::setSize(std::uint32_t width, std::uint32_t height) {
    SDL_SetWindowSize(impl_->window, static_cast<int>(width), static_cast<int>(height));
}

bool Window::minimized() const { return (SDL_GetWindowFlags(impl_->window) & SDL_WINDOW_MINIMIZED) != 0; }

std::optional<Error> Window::setTextInput(bool enabled) {
    if (enabled ? SDL_StartTextInput(impl_->window) : SDL_StopTextInput(impl_->window))
        return std::nullopt;
    return failure(enabled ? "SDL_StartTextInput" : "SDL_StopTextInput");
}

std::optional<Error> Window::setTextField(const TextField& f) {
    const SDL_Rect area{int(std::lround(f.x)), int(std::lround(f.y)), int(std::lround(f.width)), int(std::lround(f.height))};
    if (SDL_SetTextInputArea(impl_->window, &area, int(std::lround(f.cursor)))) return std::nullopt;
    return failure("SDL_SetTextInputArea");
}

bool Window::textInput() const { return SDL_TextInputActive(impl_->window); }

std::uint32_t Window::display() const {
    const auto ids = displayIds();
    const auto at = std::find(ids.begin(), ids.end(), SDL_GetDisplayForWindow(impl_->window));
    return at == ids.end() ? 0 : std::uint32_t(at - ids.begin());
}

void Window::setTitle(const std::string& title) { SDL_SetWindowTitle(impl_->window, title.c_str()); }

std::optional<Error> Window::setFullscreen(bool enabled) {
    if (SDL_SetWindowFullscreen(impl_->window, enabled)) return std::nullopt;
    return failure("SDL_SetWindowFullscreen");
}
bool Window::fullscreen() const { return (SDL_GetWindowFlags(impl_->window) & SDL_WINDOW_FULLSCREEN) != 0; }

std::optional<Error> Window::setMouseLocked(bool enabled) {
    if (SDL_SetWindowRelativeMouseMode(impl_->window, enabled)) return std::nullopt;
    return failure("SDL_SetWindowRelativeMouseMode");
}
bool Window::mouseLocked() const {
    return SDL_GetWindowRelativeMouseMode(impl_->window) && (SDL_GetWindowFlags(impl_->window) & SDL_WINDOW_INPUT_FOCUS);
}

std::optional<Error> Window::setCursor(std::string_view style) {
    static constexpr std::pair<std::string_view, SDL_SystemCursor> styles[] = {
        {"default", SDL_SYSTEM_CURSOR_DEFAULT}, {"pointer", SDL_SYSTEM_CURSOR_POINTER}, {"text", SDL_SYSTEM_CURSOR_TEXT},
        {"crosshair", SDL_SYSTEM_CURSOR_CROSSHAIR}, {"move", SDL_SYSTEM_CURSOR_MOVE}, {"wait", SDL_SYSTEM_CURSOR_WAIT},
        {"progress", SDL_SYSTEM_CURSOR_PROGRESS}, {"notAllowed", SDL_SYSTEM_CURSOR_NOT_ALLOWED},
        {"resizeX", SDL_SYSTEM_CURSOR_EW_RESIZE}, {"resizeY", SDL_SYSTEM_CURSOR_NS_RESIZE},
        {"resizeNwse", SDL_SYSTEM_CURSOR_NWSE_RESIZE}, {"resizeNesw", SDL_SYSTEM_CURSOR_NESW_RESIZE}};
    if (style == "hidden") return SDL_HideCursor() ? std::nullopt : std::optional(failure("SDL_HideCursor"));
    for (const auto& [name, id] : styles) {
        if (name != style) continue;
        auto* cursor = SDL_CreateSystemCursor(id);
        if (!cursor) return Error{base::ErrorCode::Unsupported, "window.cursor", SDL_GetError()};
        if (!SDL_SetCursor(cursor) || !SDL_ShowCursor()) return failure("SDL_SetCursor");
        SDL_DestroyCursor(std::exchange(impl_->cursor, cursor));
        return std::nullopt;
    }
    return Error{base::ErrorCode::InvalidValue, "window.cursor", "unknown cursor style " + std::string(style)};
}

void* Window::native() const noexcept { return impl_->window; }
}
