#pragma once
// Shared haniya_text bridge for v2 player and windowless observation.
#include <haniya/runtime/Session.hpp>
#include <haniya/text/Labels.hpp>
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
            if (!state->library || !state->hasFont)
                return base::Error{base::ErrorCode::MissingInput, "text", "no font loaded for measureText"};
            text::Style st;
            st.size = style.size;
            st.align = style.align == 1 ? text::Align::Center : style.align == 2 ? text::Align::Right : text::Align::Left;
            st.lineHeight = style.lineHeight;
            st.maxWidth = style.maxWidth;
            auto layout = state->library->layout(utf8, state->font, st);
            if (auto* err = std::get_if<base::Error>(&layout)) return *err;
            const auto& l = std::get<text::Layout>(layout);
            return script::TextMetrics{l.right - l.left, l.top - l.bottom, l.left, l.right, l.bottom, l.top, l.lines, l.missing};
        };
        cb.setLabel = [state](world::StepContext& ctx, world::Target target, const script::LabelDesc& desc) -> world::Status {
            if (!state->library || !state->hasFont)
                return base::Error{base::ErrorCode::MissingInput, "text", "no font loaded for setLabel"};
            text::Label label;
            label.text = desc.text;
            label.size = desc.size;
            label.align = desc.align == 1 ? text::Align::Center : desc.align == 2 ? text::Align::Right : text::Align::Left;
            label.lineHeight = desc.lineHeight;
            label.maxWidth = desc.maxWidth;
            label.color = desc.color;
            label.font = state->font;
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
        text::FontId font{};
        bool hasFont{false};
        std::map<world::EntityHandle, text::Label, HandleLess> pendingUpdates;
        std::map<PendingKey, std::shared_ptr<text::Label>> pendingNew;

        State(std::filesystem::path defFont, std::filesystem::path fbFont, runtime::ProjectManifest m)
            : defaultFontPath(std::move(defFont)), fallbackScFont(std::move(fbFont)), manifest(std::move(m)) {}

        world::Status ensureLoaded(render::Resources& resources) {
            auto libRes = text::Library::create(1024);
            if (auto* err = std::get_if<base::Error>(&libRes)) return *err;
            library = std::get<std::unique_ptr<text::Library>>(std::move(libRes));

            std::filesystem::path fontFile;
            std::error_code ec;
            if (auto it = manifest.fonts.find("default"); it != manifest.fonts.end()) {
                const auto candidate = manifest.root / it->second;
                if (!std::filesystem::is_regular_file(candidate, ec))
                    return base::Error{base::ErrorCode::MissingInput, "fonts.default",
                                       "configured default font not found: " + it->second};
                fontFile = candidate;
            } else if (!defaultFontPath.empty() && std::filesystem::is_regular_file(defaultFontPath, ec)) {
                fontFile = defaultFontPath;
            }

            if (!fontFile.empty()) {
                auto fRes = library->loadFile(fontFile.string());
                if (auto* err = std::get_if<base::Error>(&fRes)) return *err;
                font = std::get<text::FontId>(fRes);
                hasFont = true;
                if (!fallbackScFont.empty() && std::filesystem::is_regular_file(fallbackScFont, ec)) {
                    auto scRes = library->loadFile(fallbackScFont.string());
                    if (auto* scId = std::get_if<text::FontId>(&scRes)) (void)library->fallbacks(font, {*scId});
                }
            }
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
