#include <haniya/authoring/Session.hpp>
using namespace haniya::authoring;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while(false)
template<class F> void rejects(F fn) {
    try {fn();} catch(const std::invalid_argument&) {return;}
    throw std::runtime_error("invalid edit accepted");
}

int main() {
    std::mt19937 rng{17};
    auto id=generateId<ObjectId>(rng);
    Snapshot initial;
    initial.nodes.emplace(id,Node{true,{},{}});
    Session session(initial,12,"old","assets"), peer(initial,12,"old","assets");
    auto base=session.stamp();
    auto drag=[&](Snapshot& scene) {
        auto& x=scene.nodes.at(id).local.origin[0];
        for (int i=0;i<30;++i) x+=1;
    };
    auto move=session.preview(base,"drag",drag);
    auto stale=session.preview(base,"other",drag);
    CHECK(move.candidate().nodes.at(id).local.origin[0]==30);
    CHECK(!session.dirty() && session.current()==initial);
    rejects([&]{session.preview(base,"bad",[&](Snapshot& scene){
        drag(scene);
        scene.nodes.at(id).parent=id;
    });});
    CHECK(session.stamp()==base && session.current()==initial);
    rejects([&]{session.accept(move,"changed");});
    rejects([&]{peer.accept(move,"assets");});
    CHECK(!session.accept(session.preview(base,"empty",[](Snapshot&){}),"assets"));
    CHECK(session.accept(move,"assets"));
    CHECK(!session.accept(move,"assets"));
    rejects([&]{session.accept(stale,"assets");});
    session.undo();
    CHECK(!session.dirty() && session.current()==initial);
    rejects([&]{session.preview(base,"retry",drag);});
    session.redo();
    CHECK(session.current()==move.candidate());
    auto before=session.stamp();
    rejects([&]{session.save([](auto&,auto&,auto)->std::string{
        throw std::invalid_argument("write failed");
    });});
    CHECK(session.dirty() && session.stamp()==before);
    std::uint64_t revision=12;
    auto publish=[&](const Stamp& expected,const Snapshot&,std::uint64_t next) {
        if (expected.revision!=revision) throw std::invalid_argument("revision.conflict");
        revision=next;
        return "new";
    };
    CHECK(session.save(publish) && !session.save(publish));
    CHECK(session.stamp().revision==13 && session.stamp().diskDigest=="new");
    peer.accept(peer.preview(peer.stamp(),"second",drag),"assets");
    rejects([&]{peer.save(publish);});
    CHECK(peer.dirty() && revision==13);
    session.undo();
    CHECK(session.dirty() && session.current()==initial);
    CHECK(session.save(publish) && revision==14);
}
