#include "Browser.hpp"
#include "Engine/AssetPath.hpp"
#include "Engine/Glb.hpp"
#include <raylib.h>
#include <rlgl.h>
#include <cmath>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>
#include <string_view>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define NOGDI
#define NOUSER
#include <windows.h>
#endif

namespace haniya::studio {
namespace {
namespace fs = std::filesystem;
constexpr int maxEntries = 8192, maxDepth = 12, maxTextures = 96;
constexpr float tileWidth = 83, tileHeight = 62;

std::string utf8(const fs::path& path) {
    const auto bytes = path.generic_u8string();
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

bool linked(const fs::path& path) {
#ifdef _WIN32
    // Junctions and other reparse points are not necessarily symbolic links.
    const auto flags = GetFileAttributesW(path.c_str());
    return flags == INVALID_FILE_ATTRIBUTES || (flags & FILE_ATTRIBUTE_REPARSE_POINT);
#else
    std::error_code ec;
    return fs::is_symlink(fs::symlink_status(path, ec)) || ec;
#endif
}

bool plainDirectory(const fs::path& path) {
    auto part = path.root_path();
    for (const auto& component : path.relative_path()) {
        part /= component;
        if (linked(part)) return false;
    }
    std::error_code ec;
    return fs::is_directory(path, ec);
}

struct Asset {
    std::string path, name, ext;
    std::uintmax_t bytes;
    bool failed = false;
};
using References = std::map<std::string,std::vector<std::string>>;

struct Thumbnail {
    Texture2D texture{};
    RenderTexture2D target{};
    int lastFrame = -1;
    Thumbnail() = default;
    Thumbnail(const Thumbnail&) = delete;
    ~Thumbnail() {
        if (target.id) UnloadRenderTexture(target);
        else if (texture.id) UnloadTexture(texture);
    }
};

// A small untextured preview never allocates the full game material or mesh cache.
void previewModel(Thumbnail& thumb, const fs::path& path) {
    if (!plainDirectory(path.parent_path()) || linked(path) || fs::file_size(path)>4*1024*1024) return;
    const auto model = loadGlb(path);
    if (model.vertices.size()>180000) return;
    const auto& dimensions = model.sourceSize;
    const float longest = *std::max_element(dimensions.begin(),dimensions.end());
    if (longest <= 0) return;
    thumb.target = LoadRenderTexture(80,80);
    if (!IsRenderTextureValid(thumb.target)) return;
    thumb.texture = thumb.target.texture;
    SetTextureFilter(thumb.texture,TEXTURE_FILTER_BILINEAR);
    BeginTextureMode(thumb.target);
    ClearBackground(BLANK);
    BeginMode3D({{2,1.4f,3},{0,0,0},{0,1,0},1.5f,CAMERA_ORTHOGRAPHIC});
    rlBegin(RL_TRIANGLES);
    for (const auto& v : model.vertices) {
        const float light = .62f + .5f*std::max(0.f,-.45f*v.normal[0]+.85f*v.normal[1]+.3f*v.normal[2]);
        auto channel = [&](int i) { return static_cast<unsigned char>(std::min(255.f,255*v.color[i]*light)); };
        rlColor4ub(channel(0),channel(1),channel(2),255);
        rlVertex3f(v.position[0]*dimensions[0]/longest,v.position[1]*dimensions[1]/longest,
                   v.position[2]*dimensions[2]/longest);
    }
    rlEnd();
    EndMode3D();
    EndTextureMode();
}

unsigned bigEndian(const unsigned char* p) {
    return unsigned(p[0]) << 24 | unsigned(p[1]) << 16 | unsigned(p[2]) << 8 | p[3];
}

Texture2D preview(const fs::path& file, std::uintmax_t bytes) {
    // Recheck the cached path: a directory could have been replaced since refresh.
    std::error_code ec;
    if (bytes < 33 || bytes > 8 * 1024 * 1024 || !plainDirectory(file.parent_path()) ||
        linked(file) || !fs::is_regular_file(file, ec) || fs::file_size(file, ec) != bytes) return {};
    std::vector<unsigned char> data(static_cast<std::size_t>(bytes));
    if (!std::ifstream(file, std::ios::binary).read(reinterpret_cast<char*>(data.data()),
                                                   static_cast<std::streamsize>(bytes))) return {};
    const unsigned w = bigEndian(data.data()+16), h = bigEndian(data.data()+20);
    if (std::memcmp(data.data(), "\x89PNG\r\n\x1a\n\0\0\0\rIHDR", 16) ||
        !w || !h || w > 4096 || h > 4096 || w*h > 4194304) return {};
    Image image = LoadImageFromMemory(".png", data.data(), static_cast<int>(bytes));
    Texture2D result{};
    if (IsImageValid(image) && image.width == int(w) && image.height == int(h)) {
        const int side = std::max(image.width, image.height);
        if (side > 80) ImageResizeNN(&image, std::max(1, image.width*80/side),
                                     std::max(1, image.height*80/side));
        if (IsImageValid(image) && image.width <= 80 && image.height <= 80) {
            result = LoadTextureFromImage(image);
            if (result.id) SetTextureFilter(result, TEXTURE_FILTER_BILINEAR);
        }
    }
    if (image.data) UnloadImage(image);
    return result;
}

std::string lower(std::string value) {
    for (char& c : value) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return value;
}
}

struct Browser::State {
    fs::path root;
    std::vector<std::string> folders;
    std::vector<Asset> files;
    std::vector<Asset*> visible;
    References refs;
    std::optional<std::uint64_t> serial;
    std::map<std::string, Thumbnail> cache;
    std::string folder, selected;
    char filter[128]{};
    bool partial = false, rewind = true;
    int budget = 0;

    const Texture2D* thumbnail(Asset& file) {
        if (file.failed) return nullptr;
        const int frame = ImGui::GetFrameCount();
        auto it = cache.find(file.path);
        if (it == cache.end()) {
            if (!budget) return nullptr;
            if (cache.size() >= maxTextures) {
                auto oldest = std::min_element(cache.begin(), cache.end(), [](auto& a, auto& b) {
                    return a.second.lastFrame < b.second.lastFrame;
                });
                // Draw lists retain texture IDs until the end of this frame.
                if (oldest->second.lastFrame == frame) return nullptr;
                cache.erase(oldest);
            }
            --budget;
            it = cache.try_emplace(file.path).first;
            try {
                if (file.ext == ".glb") previewModel(it->second,root / assetPath(file.path));
                else it->second.texture = preview(root / assetPath(file.path), file.bytes);
            } catch (const std::exception&) {
                // Unsupported or partially written assets keep a type icon.
            }
            if (!it->second.texture.id) {
                cache.erase(it);
                file.failed = true;
                return nullptr;
            }
        }
        it->second.lastFrame = frame;
        return &it->second.texture;
    }

    void scan(const fs::path& dir, const std::string& prefix, int depth, int& remaining) {
        std::error_code ec;
        fs::directory_iterator it(dir, ec);
        for (; !ec && it != fs::directory_iterator{}; it.increment(ec)) {
            if (!remaining) { partial = true; return; }
            --remaining;
            const auto& path = it->path();
            if (linked(path)) continue;
            const auto leaf = path.filename();
            const auto name = utf8(leaf);
            if (name.empty() || name.front() == '.' || name.back() == '.' || name.back() == ' ' ||
                name.find_first_of("\\:") != std::string::npos) continue;
            const auto relative = prefix + name;
            if (relative.size() > 1024) { partial = true; continue; }
            std::error_code error;
            if (it->is_directory(error)) {
                if (depth >= maxDepth) { partial = true; continue; }
                folders.push_back(relative);
                scan(path, relative + "/", depth+1, remaining);
            } else if (it->is_regular_file(error)) {
                const auto ext = utf8(leaf.extension());
                if (ext != ".png" && ext != ".glb" && ext != ".lua" &&
                    ext != ".wav" && ext != ".json") continue;
                const auto size = it->file_size(error);
                if (!error && size <= 64 * 1024 * 1024)
                    files.push_back({relative, utf8(leaf.stem()), ext, size});
                else partial = true;
            }
            if (error) partial = true;
        }
        if (ec) partial = true;
    }
};

Browser::Browser(const fs::path& sceneFile) : state_(std::make_unique<State>()) {
    state_->root = fs::absolute(sceneFile).lexically_normal().parent_path();
}

Browser::~Browser() = default;

Action Browser::openMenu() {
    if (state_->folders.empty()) refresh();
    Action action;
    for (const auto& item : state_->files) {
        if (item.ext != ".json" || item.name.find('.') != std::string::npos) continue;
        if (ImGui::MenuItem(item.path.c_str())) action = {Op::Open,item.path};
    }
    return action;
}

void Browser::refresh() {
    auto& b = *state_;
    b.cache.clear();
    b.visible.clear();
    b.serial.reset();
    b.files.clear();
    b.folders = {""};
    b.selected.clear();
    b.rewind = true;
    b.partial = !plainDirectory(b.root);
    int remaining = maxEntries;
    if (!b.partial) b.scan(b.root, "", 0, remaining);
    std::sort(b.folders.begin(), b.folders.end());
    if (!std::binary_search(b.folders.begin(), b.folders.end(), b.folder)) b.folder.clear();
    std::sort(b.files.begin(), b.files.end(), [](const Asset& a, const Asset& other) {
        return a.path < other.path;
    });
}

namespace {
std::string shorten(const std::string& name, float width) {
    if (ImGui::CalcTextSize(name.c_str()).x <= width) return name;
    const char* end = nullptr;
    ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), std::max(1.f, width-12), 0,
                                    name.c_str(), nullptr, &end);
    return name.substr(0, end-name.c_str()) + "...";
}

void icon(ImDrawList& d, float x, float y, const std::string& ext, const Texture2D* tex) {
    auto line = [&](float a, float b, float c, float e, ImU32 color) {
        d.AddLine({x+a,y+b}, {x+c,y+e}, color, 1.6f);
    };
    if (tex) {
        const float scale = 18.f / float(std::max(tex->width, tex->height));
        const float w = tex->width*scale, h = tex->height*scale;
        const bool flip = ext == ".glb";
        d.AddImage(static_cast<ImTextureID>(tex->id), {x-w,y-h}, {x+w,y+h},
                   {0,flip ? 1.f : 0.f},{1,flip ? 0.f : 1.f});
    } else if (ext == ".glb") {
        for (float sign : {-1.f, 1.f}) {
            const auto color = sign < 0 ? ui::blue : ui::text;
            line(0,-16, sign*14,-9,color);
            line(sign*14,-9, 0,-2,color);
            line(sign*14,-9, sign*14,8,color);
            line(sign*14,8, 0,15,color);
        }
        line(0,-2,0,15,ui::blue);
    } else if (ext == ".wav") {
        int i = -15;
        for (float h : {3.f,8.f,15.f,6.f,11.f,7.f,3.f}) {
            line(float(i),-h,float(i),h,ui::green);
            i += 5;
        }
    } else if (ext == ".lua") {
        d.AddCircle({x-2,y+1}, 13, ui::blue, 24, 1.7f);
        d.AddCircleFilled({x+3,y-4}, 4, ui::blue);
        d.AddCircleFilled({x+12,y-12}, 3, ui::text);
    } else {
        d.AddRect({x-12,y-14},{x+12,y+14},ui::muted,2,0,1.5f);
        if (ext == ".png") {
            line(-11,9, -3,-2,ui::green);
            line(-3,-2, 11,10,ui::green);
            d.AddCircleFilled({x+5,y-7}, 2.5f, ui::green);
        } else d.AddText({x-8,y-8}, ui::text, "{}");
    }
}

References references(const Scene& scene) {
    References refs;
    for (const auto& e : scene.entities) {
        if (!e.texture.empty()) refs[e.texture].push_back(e.id);
        if (!e.model.empty()) refs[e.model].push_back(e.id);
    }
    if (!scene.script.empty()) refs.try_emplace(scene.script);
    for (const auto& cue : scene.audio) if (!cue.path.empty()) refs.try_emplace(cue.path);
    return refs;
}

Action tile(const Asset& file, const Texture2D* texture, std::string& selected,
            const References& refs, const Entity* target, bool playing) {
    Action result;
    const auto found = refs.find(file.path);
    const bool used = found != refs.end();
    const bool png = file.ext == ".png", model = file.ext == ".glb";
    const bool bind = !playing && target && ((png && target->kind == "rect") ||
                                            (model && target->kind == "box"));
    ImGui::InvisibleButton("asset", {tileWidth-4, tileHeight-4});
    const auto p = ImGui::GetItemRectMin(), q = ImGui::GetItemRectMax();
    const bool hovered = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked() || ImGui::IsItemClicked(ImGuiMouseButton_Right)) selected = file.path;
    const bool scene = file.ext == ".json" && file.name.find('.') == std::string::npos;
    if (scene && !playing && hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        result = {Op::Open,file.path};
    } else if (bind && hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        if (png) result = {Op::Change, target->id, {{"texture",file.path},{"animation",nullptr}}};
        else result = {Op::Change, target->id, {{"model",file.path}}};
    }
    auto& d = *ImGui::GetWindowDrawList();
    if (selected == file.path || hovered)
        d.AddRectFilled(p,q,selected == file.path ? ui::selected : ui::hovered,2);
    const float cx = (p.x+q.x)*.5f;
    icon(d, cx, p.y+21, file.ext, texture);
    const auto label = shorten(file.name, tileWidth-8);
    d.AddText({cx-ImGui::CalcTextSize(label.c_str()).x*.5f,p.y+40}, ui::text, label.c_str());
    if (used) d.AddCircleFilled({q.x-7,p.y+7}, 2, ui::accent);

    if (!playing && (png || model) && ImGui::BeginDragDropSource()) {
        ImGui::SetDragDropPayload("HANIYA_ASSET", file.path.c_str(), file.path.size()+1);
        ImGui::TextUnformatted(file.path.c_str());
        ImGui::EndDragDropSource();
    }
    if (ImGui::BeginPopupContextItem("options")) {
        if (scene && ImGui::MenuItem("Open scene",nullptr,false,!playing)) result = {Op::Open,file.path};
        if (ImGui::MenuItem("Copy relative path")) ImGui::SetClipboardText(file.path.c_str());
        if (ImGui::BeginMenu("Select entity", !playing && used && !found->second.empty())) {
            for (const auto& id : found->second)
                if (ImGui::MenuItem(id.c_str())) result = {Op::Select,id};
            ImGui::EndMenu();
        }
        ImGui::EndPopup();
    }
    if (hovered && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
        ImGui::BeginTooltip();
        ImGui::TextUnformatted(file.path.c_str());
        ImGui::Text("%.1f KiB  |  %s", double(file.bytes)/1024, used ? "In scene" : "Unused");
        if (bind) ImGui::Text("Double-click to assign to %s",target->id.c_str());
        else if (!playing && (png || model)) ImGui::Text("Select a %s to assign", png ? "rect" : "box");
        ImGui::EndTooltip();
    }
    return result;
}
}

Action Browser::draw(const Session& s, bool playing) {
    auto& b = *state_;
    if (b.folders.empty()) refresh();
    Action action;
    ImGui::PushID(this);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {6,4});
    const float width = ImGui::GetContentRegionAvail().x;
    const float search = std::clamp(width*.28f, 85.f, 240.f);
    const float crumb = std::max(1.f, width-search-76);
    if (ImGui::SmallButton("Assets")) { b.folder.clear(); b.rewind = true; }
    if (!b.folder.empty() && crumb > 70) {
        ImGui::SameLine();
        const auto path = shorten(b.folder, crumb-66);
        ImGui::TextDisabled("/ %s", path.c_str());
        ImGui::SetItemTooltip("%s", b.folder.c_str());
    }
    ImGui::SameLine(crumb);
    ImGui::SetNextItemWidth(search);
    if (ImGui::InputTextWithHint("##filter","Filter assets...",b.filter,sizeof b.filter)) b.rewind = true;
    ImGui::SameLine();
    if (ImGui::Button("Refresh")) refresh();
    ImGui::Separator();

    const float sidebar = std::clamp(width*.17f, 90.f, 180.f);
    if (ImGui::BeginChild("folders",{sidebar,0})) {
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{4,0});
        ImGuiListClipper directories;
        directories.Begin(int(b.folders.size()),22);
        while (directories.Step()) for (int i = directories.DisplayStart; i < directories.DisplayEnd; ++i) {
            const auto& path = b.folders[i];
            ImGui::PushID(i);
            const auto label = path.empty() ? "All assets" : shorten(path, sidebar-30);
            const auto pos = ImGui::GetCursorScreenPos();
            if (ImGui::Selectable("##directory",path == b.folder,0,{0,22})) {
                b.folder = path;
                b.rewind = true;
            }
            auto& d = *ImGui::GetWindowDrawList();
            const auto tint = path == b.folder ? ui::accent : ui::muted;
            d.AddRectFilled({pos.x+3,pos.y+7},{pos.x+17,pos.y+17},tint,1);
            d.AddRectFilled({pos.x+3,pos.y+5},{pos.x+10,pos.y+9},tint,1);
            d.AddText({pos.x+23,pos.y+4},ui::text,label.c_str());
            if (!path.empty()) ImGui::SetItemTooltip("%s",path.c_str());
            ImGui::PopID();
        }
        ImGui::PopStyleVar();
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginGroup();
    auto& visible = b.visible;
    if (b.rewind || b.serial != s.serial()) {
        if (b.serial != s.serial()) b.refs = references(s.scene());
        b.serial = s.serial();
        const auto prefix = b.folder.empty() ? "" : b.folder+"/";
        const auto query = lower(b.filter);
        visible.clear();
        for (auto& file : b.files) {
            if (file.path.starts_with(prefix) && (query.empty() || lower(file.path).find(query) != std::string::npos))
                visible.push_back(&file);
        }
        std::stable_partition(visible.begin(),visible.end(),[&](const Asset* f){ return b.refs.contains(f->path); });
    }
    if (b.rewind) {
        ImGui::SetNextWindowScroll({0,0});
        b.rewind = false;
        b.selected.clear();
    }
    if (ImGui::BeginChild("grid",{0,-22})) {
        const int columns = std::max(1,int(ImGui::GetContentRegionAvail().x/tileWidth));
        const int count = int(visible.size());
        const auto* target = s.selection();
        if (!count) ImGui::TextDisabled("No matching assets");
        b.budget = 3;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{4,4});
        ImGuiListClipper rows;
        rows.Begin((count+columns-1)/columns, tileHeight);
        while (rows.Step()) {
            for (int i = rows.DisplayStart*columns; i < std::min(count,rows.DisplayEnd*columns); ++i) {
                if (i%columns) ImGui::SameLine();
                auto& file = *visible[i];
                ImGui::PushID(&file);
                const auto tex = file.ext == ".png" || file.ext == ".glb" ? b.thumbnail(file) : nullptr;
                auto next = tile(file, tex, b.selected, b.refs, target, playing);
                if (next.op != Op::None) action = std::move(next);
                ImGui::PopID();
            }
        }
        ImGui::PopStyleVar();
    }
    ImGui::EndChild();
    ImGui::TextDisabled("%d assets%s   |   %s",int(visible.size()),b.partial ? " (partial)" : "",
                        b.selected.empty() ? "Blue dot: in scene" : b.selected.c_str());
    ImGui::EndGroup();
    ImGui::PopStyleVar();
    ImGui::PopID();
    return action;
}
}
