#include <haniya/authoring/Generation.hpp>
#include <algorithm>

using namespace haniya::authoring;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while(false)

template<class F> void rejects(F fn) {
    try {fn();} catch (const std::invalid_argument&) {return;}
    throw std::runtime_error("invalid collection accepted");
}

int main() {
    std::mt19937 rng{19};
    for (bool flat:{false,true}) {
        Generator g{generateId<ObjectId>(rng),flat?"map":"street",1,7,{{"density",1.0}},flat};
        auto asset=generateId<AssetId>(rng);
        std::vector<Instance> items;
        for (int i=0;i<100;++i) {
            Affine pose;
            pose.origin={double(i%10),double(i/10),flat?0.0:2.0};
            items.push_back({{flat?"tile":"window",std::to_string(i)},asset,pose,{}});
        }
        Collection original(g,items);
        std::reverse(items.begin(),items.end());
        ++g.version;
        Collection rebuilt(g,items);
        IdentityIndex index(generateId<ProjectId>(rng));
        auto scene=generateId<SceneId>(rng);
        index.addScene(scene);
        index.addObject(scene,g.id,"group");
        index.addAsset(asset,"mesh.glb");
        items.back().asset=generateId<AssetId>(rng);
        rejects([&]{Collection(g,items).registerMembers(index);});
        CHECK(!index.exists(rebuilt.member(0)));
        rebuilt.registerMembers(index);
        for (std::size_t i=0;i<100;++i) {
            auto ref=original.member(i);
            CHECK(index.exists(ref));
            CHECK(rebuilt.member(99-i)==ref);
            CHECK(rebuilt.find(ref)->pose.origin==original.instances()[i].pose.origin);
            ref.generator=generateId<ObjectId>(rng);
            CHECK(!rebuilt.find(ref));
        }
        items.push_back(items.front());
        rejects([&]{Collection invalid(g,items);});
        items.pop_back();
        items.front().key={""};
        rejects([&]{Collection invalid(g,items);});
    }
}
