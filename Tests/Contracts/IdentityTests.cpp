#include <haniya/authoring/Identity.hpp>
using namespace haniya::authoring;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while(false)

template<class Fn>
void rejects(Fn fn,std::string_view code) {
    try { fn(); }
    catch(const std::invalid_argument& error) {
        if (std::string_view(error.what()).find(code)!=std::string_view::npos) return;
        throw;
    }
    throw std::runtime_error("accepted invalid input");
}

int main() {
    std::mt19937 rng{12};
    IdentityIndex index(generateId<ProjectId>(rng));
    auto scene=generateId<SceneId>(rng);
    auto a=generateId<ObjectId>(rng), b=generateId<ObjectId>(rng);
    auto texture=generateId<AssetId>(rng), other=generateId<AssetId>(rng);
    index.addScene(scene);
    index.addObject(scene,a,"lamp");
    index.addObject(scene,b,"lamp");
    rejects([&]{index.addObject(scene,a,"new");},"object.id.duplicate");
    index.bind({a,"image",texture,Strength::Strong});
    index.bind({b,"image",texture,Strength::Strong});
    index.bind({a,"preview",texture,Strength::Weak});
    index.bind({a,"optional",other,Strength::Weak});
    rejects([&]{index.validate();},".image");
    index.addAsset(texture,"art/x.png");
    index.alias("lamp",texture);
    index.validate();
    CHECK(index.unresolved().size()==1);
    auto users=index.users(texture);
    CHECK(users.size()==2 && users[0]<users[1]);
    index.moveAsset(texture,"moved/y.png");
    CHECK(index.path(index.resolveAlias("lamp"))=="moved/y.png");
    CHECK(index.users(texture)==users);
    rejects([&]{index.moveAsset(texture,"../x");},"path.invalid");
    rejects([&]{index.addAsset(other,"MOVED/Y.png");},"path.duplicate");
    index.addAsset(other,"art/x.png");
    rejects([&]{index.moveAsset(texture,"art/x.png");},"path.duplicate");
    CHECK(index.path(texture)=="moved/y.png");
    MemberRef window{a,{"B17","east","W03"}};
    index.addMember(window);
    index.addMember({b,window.segments});
    index.addMember({a,{"B17/east","W03"}});
    rejects([&]{index.addMember(window);},"key.duplicate");
    rejects([&]{index.addMember({a,{""}});},"key.empty");
    index.bind({b,"target",window,Strength::Strong});
    index.validate();
    CHECK(index.unresolved().empty());
    CHECK(index.users(window)==std::vector{b});
}
