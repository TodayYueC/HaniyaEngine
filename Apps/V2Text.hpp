#pragma once
// Shared haniya_text bridge for v2 player and windowless observation.
#include <haniya/base/Paths.hpp>
#include <haniya/runtime/Session.hpp>
#include <haniya/text/Labels.hpp>
#include <algorithm>
#include <filesystem>
#include <map>
#include <memory>

namespace haniya {

class V2TextBridge {
public:
    V2TextBridge(const std::filesystem::path& defaultFontPath, const std::filesystem::path& fallbackScFont = {})
        : defaultFontPath_(defaultFontPath), fallbackScFont_(fallbackScFont) {}

    runtime::HostCallbacks callbacks(const runtime::ProjectManifest& manifest) const {
        auto state = std::make_shared<State>(defaultFontPath_, fallbackScFont_, manifest);
        runtime::HostCallbacks cb;
        cb.installExtra = [state](world::World& world, render::Resources& resources) -> world::Status {
            if (auto err = text::install(world)) return err;
            return state->ensureLoaded(resources);
        };
        cb.measureText = [state](std::string_view utf8, const script::TextStyle& style) -> base::Result<script::TextMetrics> {
            auto font = state->fontNamed(style.font, "measureText");
            if (auto* err = std::get_if<base::Error>(&font)) return *err;
            auto layout = state->library->layout(utf8, std::get<text::FontId>(font), styleOf(style));
            if (auto* err = std::get_if<base::Error>(&layout)) return *err;
            return metricsOf(std::get<text::Layout>(layout));
        };
        cb.textOutline = [state](std::string_view utf8, const script::TextStyle& style) -> base::Result<script::TextOutline> {
            auto font = state->fontNamed(style.font, "CanvasTexture.text");
            if (auto* err = std::get_if<base::Error>(&font)) return *err;
            auto outline = state->library->outline(utf8, std::get<text::FontId>(font), styleOf(style));
            if (auto* err = std::get_if<base::Error>(&outline)) return *err;
            auto& o = std::get<text::Outline>(outline);
            const auto metrics = metricsOf(o);
            return script::TextOutline{std::move(o.commands), metrics};
        };
        cb.prepareFont = [state](const std::string& name, const content::FontAsset& font) -> base::Result<std::function<void()>> {
            auto loaded = state->library->load(font.bytes, name, font.face);
            if (auto* err = std::get_if<base::Error>(&loaded)) return *err;
            const auto id = std::get<text::FontId>(loaded);
            return std::function<void()>([state, name, id] { state->use(name, id); });
        };
        cb.setLabel = [state](world::StepContext& ctx, world::Target target, const script::LabelDesc& desc) -> world::Status {
            auto font = state->fontNamed(desc.font, "setLabel");
            if (auto* err = std::get_if<base::Error>(&font)) return *err;
            text::Label label;
            label.text = desc.text;
            label.size = desc.size;
            label.align = desc.align == 1 ? text::Align::Center : desc.align == 2 ? text::Align::Right : text::Align::Left;
            label.lineHeight = desc.lineHeight;
            label.maxWidth = desc.maxWidth;
            label.baseline = text::Baseline(desc.baseline);
            label.color = desc.color;
            label.font = std::get<text::FontId>(font);
            label.layers = desc.layers;
            label.pickable = desc.pickable;
            if (auto err = text::validate(label)) return err;
            if (const auto* h = std::get_if<world::EntityHandle>(&target)) {
                if (ctx.view().has<text::Label>(*h)) {
                    state->pendingUpdates[*h] = std::move(label);
                    return {};
                }
                ctx.commands().add<text::Label>(target, std::move(label));
                return {};
            }
            const auto& p = std::get<world::Pending>(target);
            const PendingKey pk{p.group, p.index};
            if (auto it = state->pendingNew.find(pk); it != state->pendingNew.end()) {
                *it->second = std::move(label);
                return {};
            }
            const auto typeOpt = ctx.view().typeNamed("core.Label");
            if (!typeOpt) return base::Error{base::ErrorCode::MissingComponent, "core.Label", "core.Label not registered"};
            auto shared = std::make_shared<text::Label>(std::move(label));
            state->pendingNew[pk] = shared;
            ctx.commands().addPayload(target, *typeOpt, std::make_shared<SharedLabelPayload>(std::move(shared)));
            return {};
        };
        cb.updateLabels = [state](world::World& world) -> world::Status {
            state->pendingNew.clear();
            for (auto& [handle, label] : state->pendingUpdates) {
                if (auto* existing = world.find<text::Label>(handle)) *existing = std::move(label);
            }
            state->pendingUpdates.clear();
            if (!state->labels) return {};
            return state->labels->update(world);
        };
        return cb;
    }

private:
    static text::Style styleOf(const script::TextStyle& s) {
        return {s.size, s.align == 1 ? text::Align::Center : s.align == 2 ? text::Align::Right : text::Align::Left, s.lineHeight, s.maxWidth, text::Baseline(s.baseline)};
    }
    template<class T> static script::TextMetrics metricsOf(const T& t) {
        return {t.right - t.left, t.top - t.bottom, t.left, t.right, t.bottom, t.top, t.lines, t.missing};
    }

    using PendingKey = std::pair<std::uint64_t, std::uint32_t>;

    struct SharedLabelPayload final : world::detail::Payload {
        std::shared_ptr<text::Label> label;
        explicit SharedLabelPayload(std::shared_ptr<text::Label> l) : label(std::move(l)) {}
        world::Status apply(world::World& world, world::EntityHandle handle) override {
            return world.add<text::Label>(handle, *label);
        }
    };

    struct HandleLess {
        bool operator()(world::EntityHandle a, world::EntityHandle b) const noexcept {
            if (a.slot != b.slot) return a.slot < b.slot;
            return a.generation < b.generation;
        }
    };

    struct State {
        std::filesystem::path defaultFontPath;
        std::filesystem::path fallbackScFont;
        runtime::ProjectManifest manifest;
        // library MUST be declared before labels so labels is destroyed first.
        std::unique_ptr<text::Library> library;
        std::unique_ptr<text::Labels> labels;
        std::map<std::string, text::FontId, std::less<>> fonts;
        std::vector<text::FontId> order;  // The default font first; each falls back to the others.
        std::map<world::EntityHandle, text::Label, HandleLess> pendingUpdates;
        std::map<PendingKey, std::shared_ptr<text::Label>> pendingNew;

        State(std::filesystem::path defFont, std::filesystem::path fbFont, runtime::ProjectManifest m)
            : defaultFontPath(std::move(defFont)), fallbackScFont(std::move(fbFont)), manifest(std::move(m)) {}

        base::Result<text::FontId> fontNamed(const std::string& name, const char* user) const {
            const auto it = fonts.find(name.empty() ? "default" : name);
            if (it != fonts.end()) return it->second;
            std::string known;
            for (const auto& [key, id] : fonts) known += (known.empty() ? "" : ", ") + key;
            return base::Error{base::ErrorCode::MissingInput, std::string(user) + ".font",
                               known.empty() ? "no font is loaded; add one to \"fonts\" in project.haniya"
                                             : "no font named '" + name + "'; project.haniya and asset.font have " + known};
        }

        // Makes a loaded font available, in place of an earlier one with its name.
        void use(const std::string& name, text::FontId id) {
            if (const auto old = fonts.find(name); old != fonts.end()) std::replace(order.begin(), order.end(), old->second, id);
            else order.push_back(id);
            fonts[name] = id;
            (void)chain();  // Only known fonts are in it.
        }

        world::Status chain() {
            for (const auto font : order) {
                std::vector<text::FontId> others;
                for (const auto other : order)
                    if (other != font) others.push_back(other);
                if (auto err = library->fallbacks(font, std::move(others))) return err;
            }
            return {};
        }

        world::Status ensureLoaded(render::Resources& resources) {
            auto libRes = text::Library::create(1024, 16384);
            if (auto* err = std::get_if<base::Error>(&libRes)) return *err;
            library = std::get<std::unique_ptr<text::Library>>(std::move(libRes));

            std::error_code ec;
            const auto load = [&](const std::filesystem::path& file, const std::string& name) -> world::Status {
                auto res = library->loadFile(base::pathText(file));
                if (auto* err = std::get_if<base::Error>(&res)) return *err;
                order.push_back(std::get<text::FontId>(res));
                if (!name.empty()) fonts[name] = order.back();
                return {};
            };
            const auto project = [&](const std::string& name, const std::string& file) -> world::Status {
                const auto full = manifest.root / std::filesystem::path(std::u8string(file.begin(), file.end()));
                if (!std::filesystem::is_regular_file(full, ec))
                    return base::Error{base::ErrorCode::MissingInput, "fonts." + name, "configured font not found: " + file};
                return load(full, name);
            };
            if (const auto it = manifest.fonts.find("default"); it != manifest.fonts.end()) {
                if (auto err = project("default", it->second)) return err;
            } else if (!defaultFontPath.empty() && std::filesystem::is_regular_file(defaultFontPath, ec)) {
                if (auto err = load(defaultFontPath, "default")) return err;
            }
            for (const auto& [name, file] : manifest.fonts)
                if (name != "default")
                    if (auto err = project(name, file)) return err;
            if (!fallbackScFont.empty() && std::filesystem::is_regular_file(fallbackScFont, ec))
                if (auto err = load(fallbackScFont, {})) return err;
            if (auto err = chain()) return err;
            auto labRes = text::Labels::create(*library, resources);
            if (auto* err = std::get_if<base::Error>(&labRes)) return *err;
            labels = std::get<std::unique_ptr<text::Labels>>(std::move(labRes));
            return {};
        }
    };

    std::filesystem::path defaultFontPath_;
    std::filesystem::path fallbackScFont_;
};

}  // namespace haniya
