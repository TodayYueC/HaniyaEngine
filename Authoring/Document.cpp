// v2 wire adapter. The schema and identity index never depend on JSON.
#include <haniya/authoring/Identity.hpp>
#include <haniya/authoring/Hierarchy.hpp>
#include <haniya/authoring/Journal.hpp>
#include <haniya/authoring/OverrideCodec.hpp>
#include <cmath>
#include <haniya/schema/Registry.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>

namespace {
using namespace haniya::authoring;
namespace fs = std::filesystem;
namespace schema = haniya::schema;
using Json = nlohmann::json;

void check(bool ok,const std::string& field) {
    if (!ok) throw std::invalid_argument(field);
}

template<class Id> Id id(const Json& input,const char* field) {
    auto value = Id::decode(input.at(field).get<std::string>());
    check(value.has_value(),std::string("id.invalid: ")+field);
    return *value;
}

fs::path local(const fs::path& root,const std::string& name) {
    const fs::path rel = fs::u8path(name);
    check(!rel.empty() && !rel.has_root_path(),"invalid path: "+name);
    for (const auto& part:rel) check(part!=".." && part!=".","invalid path: "+name);
    const auto file=fs::canonical(root/rel);
    auto inside=file.lexically_relative(root);
    check(!inside.empty() && *inside.begin()!=".." && fs::is_regular_file(file),"outside root: "+name);
    return file;
}

Json read(const fs::path& path) {
    std::ifstream stream(path,std::ios::binary);
    std::vector<std::set<std::string>> keys;
    return Json::parse(stream,[&](int depth,Json::parse_event_t event,Json& item){
        using E=Json::parse_event_t;
        check(depth<256,"document too deep");
        if (event==E::object_start) keys.emplace_back();
        if (event==E::key) check(keys.back().insert(item.get<std::string>()).second,"duplicate field");
        if (event==E::object_end) keys.pop_back();
        return true;
    });
}

schema::Values validateComponent(const schema::Registry& registry,IdentityIndex& index,ObjectId owner,
                       const std::string& key,const Json& record) {
    const auto* type=registry.find(key);
    check(record.is_object() && record.at("version").is_number_unsigned() &&
          record.at("version")>0 && record.at("version")<=std::numeric_limits<unsigned>::max(),
          key+".version");
    const auto version=record.at("version").get<unsigned>();
    if (!type || type->version!=version)
        throw std::invalid_argument("read-only unknown component: "+key);
    const auto& data=record.at("data");
    check(data.is_object(),key+".data");
    schema::Values values;
    for (auto& [name,raw]:data.items()) {
        auto field=std::find_if(type->fields.begin(),type->fields.end(),
            [&](const auto& f){return f.name==name;});
        const auto path=key+"."+name;
        check(field!=type->fields.end(),path);
        values[name]=std::visit([&](const auto& initial)->schema::Value{
            using V=std::decay_t<decltype(initial)>;
            if constexpr (std::is_same_v<V,std::optional<AssetId>>) {
                if (raw.is_null()) return V{};
                auto asset=id<AssetId>(data,name.c_str());
                index.bind({owner,path,asset,Strength::Strong});
                return V{asset};
            } else {
                if constexpr (std::is_same_v<V,double>) check(raw.is_number(),path);
                if constexpr (std::is_same_v<V,schema::Vec2> || std::is_same_v<V,schema::Vec3> ||
                              std::is_same_v<V,schema::Vec4>) {
                    check(raw.is_array() && raw.size()==initial.size(),path);
                    for (const auto& n:raw) check(n.is_number(),path);
                }
                return raw.get<V>();
            }
        },field->initial);
    }
    return registry.resolve(key,version,values);
}

Affine transform(bool flat,const schema::Values& values) {
    if (!flat) return Affine::trs(std::get<Vec3>(values.at("translation")),
                                  std::get<Vec4>(values.at("rotation")),
                                  std::get<Vec3>(values.at("scale")));
    auto p=std::get<schema::Vec2>(values.at("translation"));
    auto s=std::get<schema::Vec2>(values.at("scale"));
    auto h=std::get<double>(values.at("rotation"))*0.5;
    return Affine::trs({p[0],p[1],0},{0,0,std::sin(h),std::cos(h)},{s[0],s[1],1});
}

Json inspect(const fs::path& directory) {
    const auto root=fs::canonical(directory);
    auto project=read(local(root,"project.haniya"));
    // The manifest of a game, or the form tools wrote before both shared one.
    const bool shared=project.contains("format");
    check(shared ? project.at("format")==2 : project.at("version")==2,"invalid project");
    if (shared && !project.contains("scenes")) project["scenes"]=Json::array();
    if (shared && !project.contains("assets")) project["assets"]=Json::array();
    check(project.at("scenes").is_array() && project.at("assets").is_array(),"invalid project");
    IdentityIndex index(id<ProjectId>(project,shared ? "id" : "projectId"));
    std::optional<SceneId> entry;
    if (!shared) entry=id<SceneId>(project,"entry");
    else if (project.contains("startScene")) entry=id<SceneId>(project,"startScene");
    const auto registry=schema::builtins();
    for (const auto& item:project.at("assets")) {
        // Content of modules has no file; its key and member name it.
        if (item.contains("content")) {
            index.addAsset(id<AssetId>(item,"id"),"content:"+item.at("content").get<std::string>()+"#"+item.value("member",""));
            continue;
        }
        const auto path=item.at("path").get<std::string>();
        index.addAsset(id<AssetId>(item,"id"),path);
        local(root,path);
    }
    Json scenes=Json::array();
    for (const auto& row:project.at("scenes")) {
        const auto scene=id<SceneId>(row,"id");
        index.addScene(scene);
        auto doc=read(local(root,row.at("path").get<std::string>()));
        check(doc.at("version")==2 && id<SceneId>(doc,"sceneId")==scene &&
              doc.at("revision").is_number_unsigned() && doc.at("objects").is_array(),"scene header");
        std::set<ObjectId> ids;
        Nodes nodes;
        for (const auto& object:doc.at("objects")) {
            auto key=id<ObjectId>(object,"id");
            index.addObject(scene,key,object.at("name").get<std::string>());
            ids.insert(key);
        }
        for (const auto& object:doc.at("objects")) {
            auto key=id<ObjectId>(object,"id");
            if (!object.at("parent").is_null()) {
                auto parent=id<ObjectId>(object,"parent");
                check(parent!=key && ids.contains(parent),key.text()+".parent");
                index.bind({key,"parent",parent,Strength::Strong});
            }
            const auto& components=object.at("components");
            check(components.is_object(),"components");
            check(components.contains("engine.Transform2D")!=components.contains("engine.Transform3D"),
                  key.text()+".transform");
            Node node{components.contains("engine.Transform2D"),std::nullopt,{}};
            if (!object.at("parent").is_null()) node.parent=id<ObjectId>(object,"parent");
            for (auto& [name,record]:components.items()) {
                try {
                    const auto fields=validateComponent(registry,index,key,name,record);
                    if (name=="engine.Transform2D" || name=="engine.Transform3D")
                        node.local=transform(node.flat,fields);
                }
                catch (const std::exception& e) {throw std::invalid_argument(key.text()+": "+e.what());}
            }
            nodes.emplace(key,std::move(node));
        }
        resolveHierarchy(nodes);
        if (doc.contains("overrides")) {
            const auto edits=decodeOverrides(doc.at("overrides").dump());
            for (const auto& [field,_]:edits.edits())
                check(ids.contains(field.member.generator),"missing override generator");
            for (const auto& [member,object]:edits.extracted())
                check(ids.contains(member.generator) && ids.contains(object.id) &&
                      index.exists(object.instance.asset),"invalid extraction reference");
        }
        scenes.push_back(std::move(doc));
    }
    check(!entry || index.exists(*entry),"missing entry");
    index.validate();
    return {{"project",project},{"scenes",scenes}};
}
}

int main(int argc,char** argv) try {
    const bool recover=argc==3 && std::string_view(argv[2])=="--recover";
    const bool source=argc==4 && std::string_view(argv[2])=="--source";
    if (argc!=2 && !recover && !source)
        throw std::invalid_argument("usage: haniya_document project-directory [--recover | --source objectId]");
    DocumentLock lock(argv[1]);
    if (recover) lock.recover();
    if (lock.pending()) throw std::runtime_error("recovery required");
    auto result=inspect(argv[1]);
    if (source) {
        Json match;
        const auto& project=result.at("project");
        for (const auto& scene:result.at("scenes")) {
            for (const auto& object:scene.at("objects")) {
                if (object.at("id")!=argv[3]) continue;
                match={{"sceneId",scene.at("sceneId")},{"revision",scene.at("revision")},
                       {"object",object},{"assets",Json::array()}};
                for (const auto& row:project.at("scenes"))
                    if (row.at("id")==scene.at("sceneId")) match["path"]=row.at("path");
                const auto& components=object.at("components");
                if (!components.contains("engine.Visual")) continue;
                const auto& data=components.at("engine.Visual").at("data");
                if (data.contains("asset")) for (const auto& asset:project.at("assets"))
                    if (asset.at("id")==data.at("asset")) match["assets"].push_back(asset);
            }
        }
        check(!match.is_null(),"reference.missing");
        result=std::move(match);
    }
    std::cout<<Json{{"ok",true},{"result",result}}.dump()<<'\n';
} catch(const std::exception& error) {
    std::cout<<Json{{"ok",false},{"error",error.what()}}.dump()<<'\n';
    return 1;
}
