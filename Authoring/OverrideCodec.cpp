#include <haniya/authoring/OverrideCodec.hpp>
#include <nlohmann/json.hpp>
#include <cmath>

namespace haniya::authoring {
namespace {
using Json=nlohmann::json;

template<class T> T identity(const Json& raw) {
    auto key=T::decode(raw.get<std::string>());
    if (!key) throw std::invalid_argument("invalid identity");
    return *key;
}

Json encode(const schema::Value& v) {
    constexpr const char* kinds[]={"bool","number","string","vec2","vec3","vec4","asset"};
    static_assert(std::size(kinds)==std::variant_size_v<schema::Value>);
    return std::visit([&](const auto& value){
        Json data;
        if constexpr (std::is_same_v<std::decay_t<decltype(value)>,std::optional<AssetId>>) {
            if (value) data=value->text();
        } else data=value;
        return Json{{"type",kinds[v.index()]},{"value",data}};
    },v);
}

schema::Value decode(const Json& j) {
    const auto& type=j.at("type");
    const auto& v=j.at("value");
    if (type=="bool" && v.is_boolean()) return v.get<bool>();
    if (type=="number" && v.is_number()) return v.get<double>();
    if (type=="string" && v.is_string()) return v.get<std::string>();
    if (type=="asset") {
        if (v.is_null()) return std::optional<AssetId>{};
        return std::optional{identity<AssetId>(v)};
    }
    if (v.is_array()) {
        for (const auto& number:v) if (!number.is_number()) throw std::invalid_argument("invalid vector");
        if (type=="vec2" && v.size()==2) return v.get<schema::Vec2>();
        if (type=="vec3" && v.size()==3) return v.get<schema::Vec3>();
        if (type=="vec4" && v.size()==4) return v.get<schema::Vec4>();
    }
    throw std::invalid_argument("invalid override type");
}

MemberRef ref(const Json& item) {
    MemberRef key{identity<ObjectId>(item.at("generator")),item.at("segments").get<MemberKey>()};
    if (key.segments.empty()) throw std::invalid_argument("empty member");
    for (const auto& s:key.segments) if (s.empty()) throw std::invalid_argument("empty member segment");
    return key;
}
}

std::string encodeOverrides(const Overrides& data) {
    Json edits=Json::array(),extractions=Json::array();
    for (const auto& [field,edit]:data.edits())
        edits.push_back({{"generator",field.member.generator.text()},{"segments",field.member.segments},
                         {"field",field.name},{"base",encode(edit.base)},
                         {"edited",encode(edit.edited)},{"pinned",edit.pinned}});
    for (const auto& [member,extracted]:data.extracted()) {
        const auto& value=extracted.instance;
        Json fields=Json::object();
        for (const auto& [name,field]:value.fields) fields[name]=encode(field);
        extractions.push_back({{"generator",member.generator.text()},{"segments",member.segments},
                               {"object",extracted.id.text()},{"asset",value.asset.text()},
                               {"origin",value.pose.origin},{"axes",value.pose.axis},{"fields",fields}});
    }
    return Json{{"version",1},{"edits",edits},{"extractions",extractions}}.dump();
}

Overrides decodeOverrides(std::string_view bytes) {
    const auto doc=Json::parse(bytes);
    if (doc.at("version")!=1 || !doc.at("edits").is_array() || !doc.at("extractions").is_array())
        throw std::invalid_argument("override document version");
    Overrides result;
    for (const auto& item:doc.at("edits")) {
        FieldRef key{ref(item),item.at("field").get<std::string>()};
        Override edit{decode(item.at("base")),decode(item.at("edited")),item.at("pinned").get<bool>()};
        if (key.name.empty() || edit.base.index()!=edit.edited.index() ||
            !result.edits_.emplace(key,std::move(edit)).second)
            throw std::invalid_argument("invalid or duplicate override");
    }
    std::set<ObjectId> outputs;
    for (const auto& item:doc.at("extractions")) {
        auto key=ref(item);
        auto id=identity<ObjectId>(item.at("object"));
        if (id==key.generator || !outputs.insert(id).second || !item.at("fields").is_object())
            throw std::invalid_argument("invalid extraction");
        Instance value{key.segments,identity<AssetId>(item.at("asset")),{},{}};
        value.pose.origin=item.at("origin").get<Vec3>();
        value.pose.axis=item.at("axes").get<std::array<Vec3,3>>();
        for (const auto& [name,field]:item.at("fields").items()) value.fields.emplace(name,decode(field));
        const auto it=result.edits_.lower_bound({key,{}});
        if ((it!=result.edits_.end() && it->first.member==key) ||
            !result.extracted_.emplace(key,Extracted{id,std::move(value)}).second)
            throw std::invalid_argument("conflicting extraction");
    }
    if (Json::parse(encodeOverrides(result))!=doc)
        throw std::invalid_argument("unrecognized override data");
    return result;
}
} // namespace haniya::authoring
