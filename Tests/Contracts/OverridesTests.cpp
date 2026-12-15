#include <haniya/authoring/Overrides.hpp>
using namespace haniya::authoring;
namespace schema = haniya::schema;

#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while(false)
template<class F> void rejects(F fn) {
    try {fn();} catch(const std::invalid_argument&) {return;}
    throw std::runtime_error("invalid override accepted");
}

int main() {
    std::mt19937 rng{42};
    for (bool flat:{false,true}) {
        auto fresh=[&]{return generateId<ObjectId>(rng);};
        auto asset=generateId<AssetId>(rng);
        Generator g{fresh(),flat?"map":"building",1,42,{},flat};
        Instance a{{"B17","east","W03"},asset,{},{{"tint",std::string("white")}}};
        Instance b{{"other"},asset,{},a.fields};
        Collection original(g,{a,b});
        FieldRef key{original.member(0),"tint"};
        auto blue=std::string("blue"),yellow=std::string("yellow");
        Overrides changes;
        changes.set(original,key,blue);
        auto saved=changes.edits();
        Collection reordered(g,{b,a});
        CHECK(changes.reconcile(reordered).empty());
        CHECK(changes.effective(reordered,key.member).fields.at("tint")==schema::Value(blue));
        a.fields["tint"]=yellow;
        Collection modified(g,{a,b});
        auto conflicts=changes.reconcile(modified);
        CHECK(conflicts.size()==1 && conflicts[0].prior==saved.at(key));
        CHECK(conflicts[0].incoming==schema::Value(yellow));
        CHECK(changes.edits()==saved);
        rejects([&]{changes.effective(modified,key.member);});
        changes.keep(modified,key);
        CHECK(changes.reconcile(modified).empty());
        CHECK(changes.edits().at(key).base==schema::Value(yellow));
        auto promoted=changes;
        Collection removed(g,{b});
        CHECK(!changes.reconcile(removed).at(0).incoming);
        changes.rebind(removed,key,removed.member(0));
        CHECK(changes.effective(removed,removed.member(0)).fields.at("tint")==schema::Value(blue));
        changes.discard({removed.member(0),"tint"});
        CHECK(changes.edits().empty());
        changes.set(modified,key,blue);
        a.fields["tint"]=false;
        CHECK(changes.reconcile(Collection(g,{a})).size()==1);
        a.fields["tint"]=blue;
        CHECK(changes.reconcile(Collection(g,{a})).empty() && changes.edits().empty());
        auto extracted=fresh();
        Nodes graph;
        graph.emplace(g.id,Node{flat,{}, {},{{"focus",key.member}}});
        rejects([&]{promoted.extract(modified,key.member,g.id,graph);});
        CHECK(promoted.extracted().empty());
        promoted.extract(modified,key.member,extracted,graph);
        CHECK(graph.at(extracted).parent==g.id);
        CHECK(std::get<ObjectId>(graph.at(g.id).links.at("focus"))==extracted);
        CHECK(promoted.extracted().at(key.member).instance.fields.at("tint")==schema::Value(blue));
        CHECK(promoted.edits().empty());
        rejects([&]{promoted.effective(reordered,key.member);});
    }
}
