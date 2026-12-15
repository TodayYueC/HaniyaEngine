#include <haniya/authoring/Hierarchy.hpp>
#include <cmath>
using namespace haniya::authoring;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while(false)

template<class Fn> void rejects(Fn f) {
    try { f(); } catch (const std::invalid_argument&) { return; }
    throw std::runtime_error("accepted invalid hierarchy");
}

int main() {
    std::mt19937 rng{7};
    auto fresh=[&]{return generateId<ObjectId>(rng);};
    auto a=fresh(), b=fresh(), c=fresh(), x=fresh(), y=fresh(), z=fresh();
    const double h=std::sqrt(0.5);
    Nodes nodes;
    nodes.emplace(a,Node{false,{},Affine::trs({1,0,0},{0,0,h,h},{-2,2,2})});
    nodes.emplace(b,Node{false,a,Affine::trs({1,0,0},{0,0,0,1},{1,1,1})});
    nodes.emplace(c,Node{false,{},{}});
    nodes.at(a).links.emplace("child",b);
    nodes.at(b).links.emplace("outside",c);
    nodes.at(b).links.emplace("member",MemberRef{a,{"W03"}});
    const auto world=resolveHierarchy(nodes).at(b);
    CHECK(std::abs(world.origin[1]+2)<1e-8);
    rejects([&]{reparent(nodes,a,b);});
    instantiate(nodes,nodes,a,{},{{a,x},{b,y}});
    CHECK(nodes.at(y).parent==x);
    CHECK(std::get<ObjectId>(nodes.at(x).links.at("child"))==y);
    CHECK(std::get<MemberRef>(nodes.at(y).links.at("member")).generator==x);
    CHECK(std::get<ObjectId>(nodes.at(y).links.at("outside"))==c);
    rejects([&]{instantiate(nodes,nodes,a,{},{{a,z},{b,z}});});
    CHECK(!nodes.contains(z));
    reparent(nodes,b,c);
    CHECK(resolveHierarchy(nodes).at(b).origin==world.origin);
    reparent(nodes,b,a);
    CHECK(std::abs(nodes.at(b).local.origin[0]-1)<1e-8);
    nodes.at(c).flat=true;
    rejects([&]{reparent(nodes,b,c);});
    nodes.at(c).flat=false;
    nodes.at(c).local.axis[0]={};
    rejects([&]{reparent(nodes,b,c);});
    nodes.at(c).local=Affine::trs({},{0,0,std::sin(0.4),std::cos(0.4)},{2,1,1});
    rejects([&]{reparent(nodes,b,c);});
    CHECK(nodes.at(b).parent==a);

    Nodes deep;
    std::set<ObjectId> ids;
    for(int i=0;i<20000;++i) ids.insert(fresh());
    std::optional<ObjectId> parent;
    for(auto it=ids.rbegin();it!=ids.rend();++it) {
        Node node{true,parent,{}};
        node.local.origin[0]=1;
        deep.emplace(*it,node);
        parent=*it;
    }
    CHECK(resolveHierarchy(deep).at(*parent).origin[0]==20000);
    deep.at(*ids.rbegin()).parent=parent;
    rejects([&]{resolveHierarchy(deep);});
}
