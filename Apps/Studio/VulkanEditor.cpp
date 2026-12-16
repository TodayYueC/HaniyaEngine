#include "VulkanEditor.hpp"
#include "VulkanUi.hpp"
#include "Gizmo.hpp"
#include "Session.hpp"
#include "Apps/Command.hpp"
#include "Apps/ViewportSize.hpp"
#include "Apps/Png.hpp"
#include "Compatibility/V1/Presentation.hpp"
#include "Engine/Document.hpp"
#include "Tools/AssetManifest.hpp"
#include <haniya/platform/Window.hpp>
#include <haniya/renderer/Baked.hpp>
#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <deque>

namespace haniya::studio {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
constexpr int screenWidth = 1440, screenHeight = 900;

void check(render::Status status) {
    if (status) throw std::runtime_error(status->path + ": " + status->message);
}
template<class T> T get(base::Result<T> result) {
    if (auto* e = std::get_if<base::Error>(&result)) check(*e);
    return std::get<T>(std::move(result));
}
struct Platform {
    Platform() { check(platform::initialize()); }
    ~Platform() { platform::shutdown(); }
};

// Session owns authoring history. Play mode owns a separate fixed-step simulation.
struct Preview {
    std::uint64_t serial;
    Simulation game;
    v1::Presentation scene;
    renderer::GpuDevice objects;
    render::DeviceCache cache;
    renderer::Renderer renderer;
    std::shared_ptr<const render::Frame> snapshot;
    std::deque<std::pair<gpu::Ticket, std::uint64_t>> pending;

    Preview(Session& session, gpu::Device& device, renderer::Materials& shaders)
        : serial(session.serial()), game(session.scene()), scene(session.scene(),session.file()),
          objects(device), cache(objects), renderer(device,objects,cache,shaders) {}

    void record(gpu::Device& device, gpu::CommandList& list, gpu::TextureHandle color, gpu::TextureHandle ids,
                std::uint64_t number, const Scene* view) {
        while (!pending.empty() && device.done(pending.front().first)) {
            cache.complete(pending.front().second, scene.resources());
            pending.pop_front();
        }
        snapshot = view ? scene.editorFrame(*view,number) : scene.frame(game, number);
        check(cache.prepare(*snapshot));
        get(renderer.draw(*snapshot, list, color));
        get(renderer.drawIds(*snapshot, list, ids));
    }
    std::string pick(gpu::Device& device, gpu::TextureHandle ids, int x, int y) {
        if (!snapshot || x < 0 || y < 0 || x >= width || y >= height) return {};
        auto pixels = get(device.read(ids));
        std::uint32_t id;
        std::memcpy(&id, pixels.data() + (y * width + x) * 4, 4);
        const auto* item = snapshot->item(id);
        return item ? scene.entityId(item->entity) : std::string{};
    }
};

struct Editor {
    Platform platform;
    std::unique_ptr<platform::Window> window;
    std::unique_ptr<gpu::Instance> instance;
    std::unique_ptr<gpu::Device> device;
    std::unique_ptr<gpu::Swapchain> swap;
    std::unique_ptr<renderer::Materials> shaders;
    gpu::TextureHandle color, ids, shot;
    std::unique_ptr<VulkanUi> ui;
    std::unique_ptr<Session> document;
    std::unique_ptr<Preview> preview;
    std::string message;
    bool playing{}, demo{}, pro{}, closing{}, dirtyPrompt{};
    float zoom = 1;
    Vec3 editPosition{};
    std::string inspecting;
    Gizmo gizmo;
    std::optional<ImVec2> pressed;
    std::uint64_t serial{}, number{};
    char file[1024]{};

    explicit Editor(bool hidden) {
        window = get(platform::Window::create({"HaniyaEngine Studio", screenWidth, screenHeight,
                                              true, hidden, platform::WindowSurface::Vulkan}));
        instance = get(gpu::Instance::create({false,true}));
        device = get(instance->createDevice());
        swap = get(device->createSwapchain(*window));
        shaders = get(renderer::bakedMaterials());
        color = get(device->createTexture({width,height,gpu::Format::RGBA8Srgb,gpu::RenderTarget | gpu::Sampled,"game viewport"}));
        ids = get(device->createTexture({width,height,gpu::Format::R32Uint,gpu::RenderTarget | gpu::CopySource,"game selection"}));
        if (hidden)
            shot = get(device->createTexture({screenWidth,screenHeight,swap->format(),gpu::RenderTarget | gpu::CopySource,"studio shot"}));
        ui = std::make_unique<VulkanUi>(*window,*device,swap->format());
        ImGui::GetIO().IniFilename = nullptr;
        ImGui::StyleColorsDark();
        auto& style = ImGui::GetStyle();
        style.WindowPadding = {16,14};
        style.FramePadding = {9,6};
        style.ItemSpacing = {8,7};
        style.FrameRounding = 4;
        style.Colors[ImGuiCol_Button] = {.08f,.16f,.22f,1};
        style.Colors[ImGuiCol_Header] = {.05f,.28f,.29f,1};
    }
    ~Editor() {
        (void)device->waitIdle();
        ui.reset();
        preview.reset();
        for (auto t : {shot,ids,color}) if (t) device->destroy(t);
    }

    void open(const fs::path& path) {
        auto session = std::make_unique<Session>(path);
        session->prepareAssets = [path](const Scene& scene) { (void)inspectAssets(scene,path); };
        auto view = std::make_unique<Preview>(*session,*device,*shaders);
        document = std::move(session);
        preview = std::move(view);
        window->setTitle("HaniyaEngine Studio  /  " + path.filename().string());
        message = "Ready";
    }

    template<class F> void action(F&& perform) {
        try { perform(); }
        catch (const std::exception& error) { message = error.what(); }
    }

    void toolbar() {
        auto& session = *document;
        const auto& io = ImGui::GetIO();
        ImGui::TextColored({.25f,.92f,.74f,1}, "HANIYA  /  STUDIO");
        ImGui::SameLine();
        ImGui::TextDisabled("  %s%s",session.file().filename().string().c_str(),session.dirty() ? " *" : "");
        ImGui::SameLine(385);
        ImGui::BeginDisabled(playing || gizmo.active());
        auto shortcut = [&](ImGuiKey key) {
            return !playing && !gizmo.active() && io.KeyCtrl && !io.WantTextInput && ImGui::IsKeyPressed(key,false);
        };
        if (ImGui::Button("Save") || shortcut(ImGuiKey_S)) action([&] { session.save(); message = "Saved"; });
        ImGui::SameLine();
        if ((ImGui::Button("Undo") || shortcut(ImGuiKey_Z)) && session.canUndo()) action([&] { session.undo(); });
        ImGui::SameLine();
        if ((ImGui::Button("Redo") || shortcut(ImGuiKey_Y)) && session.canRedo()) action([&] { session.redo(); });
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button(playing ? "Stop" : "Play")) {
            gizmo.cancel();
            pressed.reset();
            playing = !playing;
            preview->game = Simulation(session.scene());
        }
        ImGui::SameLine();
        ImGui::Checkbox("Inspector",&pro);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(110);
        ImGui::SliderFloat("Zoom",&zoom,.25f,2.f,"%.2fx");
        ImGui::Separator();
    }

    void inspector() {
        auto& session = *document;
        ImGui::TextDisabled("INSPECTOR");
        ImGui::Separator();
        const auto* entity = session.selection();
        if (!entity) { ImGui::TextDisabled("No selection"); return; }
        ImGui::TextUnformatted(entity->id.c_str());
        ImGui::TextDisabled("%s",entity->kind.c_str());
        if (inspecting != session.selected() || serial != session.serial()) {
            inspecting = session.selected();
            serial = session.serial();
            editPosition = entity->position;
        }
        ImGui::BeginDisabled(playing || gizmo.active());
        if (ImGui::RadioButton("Move",gizmo.tool == Tool::Move)) gizmo.tool = Tool::Move;
        ImGui::SameLine();
        if (ImGui::RadioButton("Size",gizmo.tool == Tool::Resize)) gizmo.tool = Tool::Resize;
        ImGui::SameLine();
        if (ImGui::RadioButton("Rotate",gizmo.tool == Tool::Rotate)) gizmo.tool = Tool::Rotate;
        ImGui::TextUnformatted("Position");
        ImGui::SetNextItemWidth(-1);
        ImGui::DragFloat3("##position",editPosition.data(),entity->flat() ? 1.f : .05f);
        if (ImGui::IsItemDeactivatedAfterEdit())
            action([&] { session.change({{"position",editPosition}}); });
        if (ImGui::Button("Duplicate")) action([&] { session.duplicate(); });
        ImGui::SameLine();
        if (ImGui::Button("Delete")) action([&] { session.remove(); });
        ImGui::EndDisabled();
        if (preview->snapshot) {
            ImGui::Separator();
            ImGui::TextDisabled("Frame %llu", static_cast<unsigned long long>(preview->snapshot->key.frame));
            ImGui::TextDisabled("Tick %llu",static_cast<unsigned long long>(preview->game.ticks()));
            ImGui::TextDisabled("Items %zu",preview->snapshot->items.size());
        }
    }

    void viewport() {
        auto& s = *document;
        const auto room = ImGui::GetContentRegionAvail();
        const float scale = std::max(.01f,zoom * std::min(room.x/width,room.y/height));
        const ImVec2 size{width*scale,height*scale};
        ImGui::SetCursorPosX(ImGui::GetCursorPosX()+std::max(0.f,(room.x-size.x)*.5f));
        ImGui::SetCursorPosY(ImGui::GetCursorPosY()+std::max(0.f,(room.y-size.y)*.5f));
        ImGui::Image(ui->texture(color),size);
        if (playing || demo) return;
        const auto min = ImGui::GetItemRectMin(), p = ImGui::GetMousePos();
        const ImVec2 pixel{(p.x-min.x)/scale,(p.y-min.y)/scale};
        gizmo.displayScale = scale;
        if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(0)) {
            action([&] {
                if (pro && gizmo.begin(s,pixel)) return;
                s.select(preview->pick(*device,ids,int(pixel.x),int(pixel.y)));
                if (s.selection()) pressed = pixel;
            });
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Escape,false) || ImGui::IsMouseClicked(1)) {
            pressed.reset();
            gizmo.cancel();
        } else {
            if (pressed && ImGui::IsMouseDragging(0,3)) {
                gizmo.begin(s,*pressed,true);
                pressed.reset();
            }
            if (gizmo.active()) {
                gizmo.update(s,pixel,ImGui::GetIO().KeyCtrl);
                if (!ImGui::IsMouseDown(0)) action([&] { gizmo.finish(s); });
            }
            if (!ImGui::IsMouseDown(0)) pressed.reset();
        }
        if (pro) gizmo.draw(s,min,pixel);
    }

    void panels() {
        const auto& io = ImGui::GetIO();
        ImGui::SetNextWindowPos({0,0});
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::Begin("Studio",nullptr,ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
        if (!document) {
            ImGui::TextColored({.25f,.92f,.74f,1}, "HANIYA  /  PROJECTS");
            ImGui::TextUnformatted("Open a scene");
            ImGui::InputText("Scene path",file,sizeof file);
            if (ImGui::Button("Open")) action([&] { open(fs::u8path(file)); });
        } else {
            toolbar();
            const float h = std::max(60.f,ImGui::GetContentRegionAvail().y-36);
            const float left = std::clamp(io.DisplaySize.x*.16f,140.f,250.f);
            const float right = pro ? std::clamp(io.DisplaySize.x*.2f,200.f,320.f) : 0;
            ImGui::BeginChild("Objects",{left,h},ImGuiChildFlags_Borders);
            ImGui::TextDisabled("HIERARCHY  /  %zu",document->rows().size());
            ImGui::Separator();
            for (const auto& row : document->rows()) {
                const auto& entity = document->scene().entities[row.index];
                ImGui::SetCursorPosX(ImGui::GetCursorPosX()+float(row.depth)*12);
                if (ImGui::Selectable(entity.id.c_str(),entity.id == document->selected()))
                    document->select(entity.id);
            }
            ImGui::EndChild();
            ImGui::SameLine();
            ImGui::BeginChild("Game",{std::max(50.f,ImGui::GetContentRegionAvail().x-right-10),h},
                              ImGuiChildFlags_Borders,ImGuiWindowFlags_HorizontalScrollbar);
            viewport();
            ImGui::EndChild();
            if (pro) {
                ImGui::SameLine();
                ImGui::BeginChild("Inspector",{0,h},ImGuiChildFlags_Borders);
                inspector();
                ImGui::EndChild();
            }
        }
        ImGui::TextUnformatted(gizmo.active() ? gizmo.description().c_str() : message.c_str());
        if (dirtyPrompt) ImGui::OpenPopup("Unsaved changes");
        if (ImGui::BeginPopupModal("Unsaved changes",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
            if (ImGui::Button("Save and close")) action([&] { document->save(); closing = true; });
            ImGui::SameLine();
            if (ImGui::Button("Discard")) closing = true;
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) { dirtyPrompt = false; ImGui::CloseCurrentPopup(); }
            ImGui::EndPopup();
        }
        ImGui::End();
    }

    void run(const char* screenshot) {
        while (!closing) {
            for (const auto& e : window->poll()) {
                if (const auto* focus = std::get_if<platform::FocusEvent>(&e); focus && !focus->focused) {
                    gizmo.cancel();
                    pressed.reset();
                }
                if (std::holds_alternative<platform::CloseEvent>(e) || std::holds_alternative<platform::QuitEvent>(e)) {
                    dirtyPrompt = document && document->dirty();
                    closing = !dirtyPrompt;
                }
            }
            if (closing) break;
            const auto image = screenshot ? shot : get(swap->acquire());
            if (!image) { SDL_Delay(16); continue; }
            ui->begin();
            panels();
            auto list = device->commands();
            if (document) {
                if (document->serial() != preview->serial) {
                    check(device->waitIdle());
                    action([&] { preview = std::make_unique<Preview>(*document,*device,*shaders); });
                }
                if (playing) {
                    const auto* k = SDL_GetKeyboardState(nullptr);
                    preview->game.advance(ImGui::GetIO().DeltaTime, {float(k[SDL_SCANCODE_D]-k[SDL_SCANCODE_A]),
                                                                     float(k[SDL_SCANCODE_W]-k[SDL_SCANCODE_S])});
                }
                preview->record(*device,list,color,ids,++number,playing || demo ? nullptr : &gizmo.view(*document));
            }
            ui->draw(list,image);
            if (screenshot) {
                check(device->wait(get(device->submit(std::move(list)))));
                writePng(get(device->read(shot)),screenshot,screenWidth,screenHeight);
                break;
            }
            gpu::Ticket ticket;
            check(swap->present(std::move(list),&ticket));
            if (preview) preview->pending.emplace_back(ticket,number);
        }
    }
};
}

Json vulkanEditor(int argc, char** argv) {
    const std::string_view command = argv[1];
    const bool hub = command == "projects" || command == "projects-shot";
    const bool shot = command == "editor-shot" || command == "studio" || command == "projects-shot";
    const int start = (hub ? 2 : 3) + int(shot);
    if (argc < start || argc > start + 2) throw std::invalid_argument("wrong editor arguments");
    const char* image = shot ? argv[start-1] : nullptr;
    Editor editor(shot);
    if (!hub) {
        editor.open(fs::path(argv[2]));
        auto& session = *editor.document;
        const std::string_view option = argc > start ? argv[start] : "";
        if (option == "--demo" && argc == start + 2) {
            auto tapePath = session.file();
            auto tape = InputTape::load(session.scene(),tapePath.replace_extension(".replay.json"));
            const int tick = commandInteger(argv[start+1],int(tape.size())+1);
            tape.play(editor.preview->game,tick);
            editor.demo = true;
            editor.message = "Replay tick " + std::to_string(tick);
        } else if ((option == "--review" || option == "--before") && argc == start + 2) {
            const auto changes = option == "--review" ? session.rehearse(readDocument(argv[start+1])) :
                session.compareSnapshot(parseScene(readDocument(argv[start+1])));
            editor.message = "Review  /  " + std::to_string(changes.at("changes").size()) + " changes";
            editor.pro = true;
        } else if (option == "--simple" || option == "--pro") {
            editor.pro = option == "--pro";
            if (argc == start + 2) session.select(argv[start+1]);
        } else if (!option.empty()) {
            session.select(std::string(option));
            editor.pro = true;
            if (argc == start + 2) {
                const std::string_view tool = argv[start+1];
                if (tool == "size") editor.gizmo.tool = Tool::Resize;
                else if (tool == "rotate") editor.gizmo.tool = Tool::Rotate;
                else if (tool != "move") throw std::invalid_argument("invalid transform tool");
            }
        }
    }
    editor.run(image);
    if (image) return {{"image",image}};
    return editor.document ? serialize(editor.document->scene()) : Json{{"ok",true}};
}
}
