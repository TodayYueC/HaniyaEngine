#pragma once
#include <haniya/base/Id.hpp>
#include <map>
#include <vector>

namespace haniya::schema {
using Vec2 = std::array<double,2>;
using Vec3 = std::array<double,3>;
using Vec4 = std::array<double,4>;
using Value = std::variant<bool,double,std::string,Vec2,Vec3,Vec4,std::optional<base::AssetId>>;
using Values = std::map<std::string,Value>;

struct Field {
    std::string name;
    Value initial;
    std::string unit{};
    std::optional<double> minimum{}, maximum{};
    bool overridable = true;
    bool runtimeReadOnly = false;
    bool saveGame = false;
};

struct Component {
    std::string key;
    unsigned version;
    std::vector<Field> fields;
};

struct Opaque {
    std::string key;
    unsigned version;
    std::string original;
};

class Registry {
public:
    void add(Component type);
    const Component* find(const std::string& key) const;
    Values resolve(const std::string& key,unsigned version,const Values& supplied,
                   bool overrideOnly=false) const;
    // Known components must use the typed path. Never normalize unknown bytes.
    Opaque preserve(std::string key,unsigned version,std::string original) const;
private:
    std::map<std::string,Component> types_;
};

Registry builtins();
}
