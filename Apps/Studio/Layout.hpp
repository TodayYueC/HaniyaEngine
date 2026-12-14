#pragma once
#include "Ui.hpp"

namespace haniya::studio {
// Keep the docking builder (ImGui internal API) isolated from panel content.
class Layout {
public:
    enum Slot { SceneView, Tree, Properties, Assets, Console, Count };
    static constexpr const char* names[Count]{"Scene","Hierarchy","Inspector","Assets","Console"};
    std::array<bool,Count> visible{true,true,true,true,true};
    bool maximized = false;
    bool professional = false;
    bool reset = false;
    void host(float top);
    void focus(Slot panel);
    void menu();
    void store(const std::filesystem::path& path) const;
    bool load(const std::filesystem::path& path);
    static std::filesystem::path preferences();
private:
    int focus_ = -1;
};
}
