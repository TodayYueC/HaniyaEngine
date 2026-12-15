#include <haniya/authoring/OverrideCodec.hpp>
#include <haniya/authoring/Session.hpp>
#include <haniya/authoring/Journal.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>

using namespace haniya::authoring;
using Json=nlohmann::json;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while(false)

int main(int argc,char** argv) {
    CHECK(argc==4);
    std::filesystem::path root=argv[1];
    const bool flat=std::string_view(argv[2])=="2d";
    const bool save=std::string_view(argv[3])=="save";
    DocumentLock lock(root);
    const std::string file="Scenes/"+std::string(32,'1')+".json";
    std::ifstream in(root/file,std::ios::binary);
    std::string bytes{std::istreambuf_iterator<char>(in),{}};
    in.close();
    Json doc=Json::parse(bytes);
    auto owner=ObjectId::decode(doc.at("objects").at(0).at("id").get<std::string>()).value();
    auto mesh=AssetId::decode(std::string(32,'3')).value();
    Generator rule{owner,flat?"map":"street",1,7,{},flat};
    std::vector<Instance> items;
    for (int i=0;i<100;++i) {
        MemberKey path{flat?"station":"B17","east","W"+std::to_string(i)};
        Affine pose;
        pose.origin[0]=i;
        items.push_back({path,mesh,pose,{{"tint",std::string("white")}}});
    }
    FieldRef field{{owner,items[3].key},"tint"};
    auto blue=std::string("blue");
    if (save) {
        Snapshot snapshot;
        snapshot.nodes.emplace(owner,Node{flat,{},{}});
        snapshot.generated.emplace(owner,Collection(rule,items));
        Session session(std::move(snapshot),0,bytes,"fixture");
        auto edit=session.preview(session.stamp(),"blue",[&](Snapshot& candidate){
            candidate.overrides.set(candidate.generated.at(owner),field,blue);
        });
        CHECK(session.accept(edit,"fixture"));
        CHECK(session.save([&](const Stamp& base,const Snapshot& next,std::uint64_t revision){
            doc["revision"]=revision;
            doc["overrides"]=Json::parse(encodeOverrides(next.overrides));
            auto result=doc.dump();
            lock.publish({{file,base.diskDigest}},{{file,result}});
            return result;
        }));
        return 0;
    }
    CHECK(doc.at("revision")==1);
    auto edits=decodeOverrides(doc.at("overrides").dump());
    std::reverse(items.begin(),items.end());
    Collection regenerated(rule,items);
    CHECK(edits.reconcile(regenerated).empty());
    CHECK(edits.effective(regenerated,field.member).fields.at("tint")==haniya::schema::Value(blue));
    items[96].fields["tint"]=std::string("yellow");
    Collection changed(rule,items);
    auto conflicts=edits.reconcile(changed);
    CHECK(conflicts.size()==1 && conflicts.front().field==field);
    edits.keep(changed,field);
    auto restored=decodeOverrides(encodeOverrides(edits));
    CHECK(restored.reconcile(changed).empty());
    items.erase(items.begin()+96);
    CHECK(restored.reconcile(Collection(rule,items)).size()==1);
    Nodes nodes{{owner,Node{flat,{},{}}}};
    restored.extract(changed,field.member,ObjectId::decode(std::string(32,'4')).value(),nodes);
    CHECK(decodeOverrides(encodeOverrides(restored))==restored);
}
