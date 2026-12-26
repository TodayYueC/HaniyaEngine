#include <haniya/schema/Registry.hpp>
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <type_traits>

namespace haniya::schema {
namespace {
void require(bool valid,const std::string& path) {
    if (!valid) throw std::invalid_argument("schema.invalid: "+path);
}

bool identifier(std::string_view text) {
    constexpr auto letters="abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_";
    return !text.empty() && text.find_first_of(letters)==0 &&
        text.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789")==text.npos;
}

void check(const Field& field,const Value& value,const std::string& path) {
    require(field.initial.index()==value.index(),path);
    std::visit([&](const auto& v){
        using T=std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T,double>) {
            require(std::isfinite(v) && (!field.minimum || v>=*field.minimum) &&
                    (!field.maximum || v<=*field.maximum),path);
        } else if constexpr (std::is_same_v<T,Vec2> || std::is_same_v<T,Vec3> || std::is_same_v<T,Vec4>) {
            for (double item:v) require(std::isfinite(item),path);
        }
    },value);
}
}

void Registry::add(Component type) {
    const auto key=type.key;
    const auto dot=key.find('.');
    require(dot!=key.npos && identifier(key.substr(0,dot)) && identifier(key.substr(dot+1))
            && type.version && !types_.contains(key),key);
    std::set<std::string> names;
    for (const auto& field:type.fields) {
        auto path=key+"."+field.name;
        require(identifier(field.name) && names.insert(field.name).second,path);
        if (field.minimum || field.maximum) {
            require(std::holds_alternative<double>(field.initial),path);
            if (field.minimum) require(std::isfinite(*field.minimum),path);
            if (field.maximum) require(std::isfinite(*field.maximum),path);
        }
        check(field,field.initial,path);
    }
    types_.emplace(key,std::move(type));
}

const Component* Registry::find(const std::string& key) const {
    auto it=types_.find(key);
    return it==types_.end() ? nullptr : &it->second;
}

Values Registry::resolve(const std::string& key,unsigned version,const Values& supplied,
                         bool overrideOnly) const {
    auto type=find(key);
    require(type && version==type->version,key);
    Values result;
    for (const auto& field:type->fields) {
        auto it=supplied.find(field.name);
        if (it==supplied.end()) {
            if (!overrideOnly) result.emplace(field.name,field.initial);
            continue;
        }
        const auto path=key+"."+field.name;
        require(!overrideOnly || field.overridable,path);
        check(field,it->second,path);
        result.emplace(*it);
    }
    for (const auto& [name,_]:supplied)
        require(result.contains(name),key+"."+name);
    if (key=="engine.Transform3D" && result.contains("rotation")) {
        double norm=0;
        for (double c:std::get<Vec4>(result.at("rotation"))) norm+=c*c;
        require(std::abs(norm-1.0)<1e-6,key+".rotation");
    }
    return result;
}

Opaque Registry::preserve(std::string key,unsigned version,std::string original) const {
    const auto* type=find(key);
    require(version && !key.empty() && !original.empty() && (!type || version!=type->version),key);
    return {std::move(key),version,std::move(original)};
}

Registry builtins() {
    Registry registry;
    registry.add({"engine.Transform2D",1,{{"translation",Vec2{},"px"},{"rotation",0.0,"rad"},
                                          {"scale",Vec2{1,1}}}});
    registry.add({"engine.Transform3D",1,{{"translation",Vec3{},"m"},{"rotation",Vec4{0,0,0,1}},
                                          {"scale",Vec3{1,1,1}}}});
    registry.add({"engine.Visual",1,{{"asset",std::optional<base::AssetId>{}},{"visible",true}}});
    // Both look along local -Z with +Y up.
    registry.add({"engine.Camera",1,{{"orthographic",false},{"fov",1.0471976,"rad"},{"height",10.0,"m"},
                                     {"near",0.1,"m"},{"far",1000.0,"m"},{"order",0.0}}});
    registry.add({"engine.Light",1,{{"kind",std::string("directional")},{"color",Vec3{1,1,1}},{"intensity",1.0},
                                    {"range",10.0,"m"},{"inner",0.3,"rad"},{"outer",0.5,"rad"},{"castShadows",false},{"natural",false},{"radius",0.0}}});
    return registry;
}
}
