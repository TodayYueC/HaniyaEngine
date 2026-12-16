#pragma once
#include "Browser.hpp"
#include "Annotation.hpp"
#include "Inspector.hpp"
#include "Gizmo.hpp"
#include "Layout.hpp"
#include "raylib.h"
#include <unordered_set>

namespace haniya::studio {
inline constexpr int canvasW = 1440, canvasH = 900;

struct ViewArea {
    ImVec2 origin{}, size{};
    bool hovered = false;
    Vector2 pixel(ImVec2 pointer) const;
    static ViewArea fit(ImVec2 start, ImVec2 available);
};

class Panels {
public:
    explicit Panels(const std::filesystem::path& file);
    Action draw(const Session& s, Texture2D scene, Gizmo& gizmo, bool play, bool paused,
                std::uint64_t tick, bool closing);
    void log(std::string message, bool error = false);
    void refresh() { refresh_ = true; }
    const Scene* preview = nullptr;
    Layout layout;
    ViewArea view;
    bool snap = false, handles = true, blocked = false, flat = false;
    std::string status;
    nlohmann::json proposal;
    Annotation annotation;
    nlohmann::json tasks = nlohmann::json::array();
    std::string codexPath, runningTask, dispatchError;
    void taskMenu();
    bool external() const { return reviewing() && proposal.value("external",false); }
    bool assetsOnly() const { return reviewing() && proposal.value("assetsOnly",false); }
    bool original = false;
    bool demo = false;
    std::size_t demoLength = 0;
    Texture2D beforeImage{};
    void compareAt(float position) { split_ = position; }
    void notify(std::string message, bool error = false);
    bool reviewing() const { return !proposal.empty(); }
private:
    struct Message { std::string text; bool error; };
    std::deque<Message> messages_;
    Browser browser_;
    Inspector inspector_;
    std::string name_, previous_;
    char search_[128]{}, filter_[128]{};
    std::unordered_set<std::string> folded_;
    std::vector<int> visibleRows_;
    std::optional<std::uint64_t> treeVersion_;
    bool playing_ = false, paused_ = false, scrollLog_ = false;
    bool refresh_ = false;
    float zoom_ = 1;
    float split_ = .5f;
    std::string notice_;
    double expiry_ = 0;
    bool noticeError_ = false;
    ImVec2 pan_{};
    Action action_;
    void issue(Action a);
    void createMenu();
    void objectMenu(const Entity* e);
    void hierarchy(const Session& session);
    void console();
    void review();
    void stage(const Session& session, Texture2D image, const Gizmo& gizmo, std::uint64_t tick, bool closing);
    void confirm();
    void toolbar(const Session& s, Gizmo& gizmo);
    void viewport(const Session& s, Texture2D texture, float top, Gizmo& gizmo);
    void shortcuts(const Session& s, Gizmo& gizmo);
};
}
