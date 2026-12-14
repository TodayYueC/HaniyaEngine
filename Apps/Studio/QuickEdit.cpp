#include "QuickEdit.hpp"
#include "Engine/Scene.hpp"
#include <algorithm>
#include <cmath>
#include <map>

namespace haniya::studio {
namespace {
using Json = nlohmann::json;
const Json* subject(const Json& report) {
    const auto& objects = report.at("objects");
    const auto selected = report.at("selected").get<std::string>();
    if (!selected.empty())
        for (const auto& obj : objects) if (obj.at("id")==selected) return &obj;
    if (report.at("polygon").empty()) return nullptr;
    const Json* result = nullptr;
    double best = 0, second = 0;
    for (const auto& obj : objects) {
        const double area = obj.at("pixels").get<double>();
        const double total = obj.at("totalPixels").get<double>();
        // Prefer subjects mostly inside the loop over a large background plane.
        if (total<=0 || area<8 || area/total < .2) continue;
        const double score = std::sqrt(area)*area/total;
        if (score > best) { second=best; best=score; result=&obj; }
        else second=std::max(second,score);
    }
    return best > second*1.35 ? result : nullptr;
}

std::string normalize(std::string text) {
    std::erase_if(text,[](char c){return c==' ' || c=='\t' || c=='\r' || c=='\n';});
    for (auto& c : text) if (c>='A' && c<='Z') c=char(c+32);
    for (const std::string_view prefix : {"请","帮我","please"})
        if (text.starts_with(prefix)) text.erase(0,prefix.size());
    for (const std::string_view suffix : {"。","!","，其他不变"})
        if (text.ends_with(suffix)) text.resize(text.size()-suffix.size());
    if (const auto at=text.find("，保持"); at!=std::string::npos && text.ends_with("不变") &&
        text.find("，",at+3)==std::string::npos) text.resize(at);
    return text;
}

std::string color(std::string_view text) {
    static const std::map<std::string_view,std::string> colors{
        {"蓝","#428CCE"},{"蓝色","#428CCE"},{"blue","#428CCE"},{"红","#E95454"},{"红色","#E95454"},
        {"red","#E95454"},{"绿","#56B47A"},{"绿色","#56B47A"},{"green","#56B47A"},
        {"橙色","#F68D40"},{"紫色","#9669DE"},{"黄色","#FFD05A"},{"粉色","#F09BB8"},
        {"白色","#FFFFFF"},{"黑色","#181A1E"},{"青色","#42CEC2"},{"金色","#E8B655"}
    };
    if (text.find("不要")!=text.npos || text.find("别")!=text.npos || text.find("不改")!=text.npos ||
        text.find("，")!=text.npos || text.find("并")!=text.npos) return {};
    for (const std::string_view verb : {"改成","改为","换成","变成","设为","涂成","color:"}) {
        const auto at=text.find(verb);
        if (at!=text.npos) { text.remove_prefix(at+verb.size()); break; }
    }
    if (text.size()==7 && text[0]=='#' && text.substr(1).find_first_not_of("0123456789abcdef")==text.npos)
        return std::string(text);
    const auto found=colors.find(text);
    return found==colors.end()?std::string{}:found->second;
}
}

Json quickEdit(const Json& report) {
    const auto* target = subject(report);
    if (!target) return nullptr;
    const auto& e=target->at("entity");
    const auto text=normalize(report.at("text").get<std::string>());
    Json changes;
    if (auto hex=color(text); !hex.empty()) {
        changes={{"color",hex}};
    } else if (text=="放大" || text=="缩小" || text=="大一点" || text=="小一点" ||
               text=="放大20%" || text=="缩小20%") {
        auto size=e.at("size").get<Vec3>();
        const bool flat=e.at("kind")=="rect" || e.at("kind")=="disc";
        for (int i=0;i<(flat?2:3);++i) size[i]*=text.starts_with("缩") || text.starts_with("小") ? .8f : 1.2f;
        changes={{"size",size}};
    } else if (text=="向左移动" || text=="向右移动" || text=="向上移动" || text=="向下移动") {
        if (e.contains("parent")) return nullptr;
        auto pos=e.at("position").get<Vec3>();
        const bool flat=e.at("kind")=="rect" || e.at("kind")=="disc";
        const float step=flat?16.f:.25f;
        if (text=="向左移动") pos[0]-=step;
        if (text=="向右移动") pos[0]+=step;
        if (text=="向上移动") pos[1]+=flat?-step:step;
        if (text=="向下移动") pos[1]+=flat?step:-step;
        changes={{"position",pos}};
    } else return nullptr;
    return {{"revision",report.at("revision")},{"actions",Json::array({
        {{"op","select"},{"id",target->at("id")}},{{"op","set"},{"changes",changes}}})}};
}
}
