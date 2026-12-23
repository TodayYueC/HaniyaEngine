#pragma once
// Loading the modules of a project, for finding what they declare and for taking static content out.
#include "Internal.hpp"

namespace haniya::cook {
using script::GeneratorProduct;

// Answers static generators from the cache while their code, everything the code uses and the files
// they declare are the same.
class Observer : public script::BuildObserver {
public:
    Observer(const ModuleGraph&, Store&, Sources&, Options, const KnownNodes& before, const Values& common, Context*& reading);
    void statement(script::Modules&, const std::string&, int) override {}
    void finished(script::Modules&) override {}
    Result<GeneratorProduct> generate(script::Modules&, script::GeneratorCall&) override;

    std::vector<GeneratorNote> notes;

protected:
    const ModuleGraph& graph_;
    script::SharedChanges sharedBefore_, sharedAfter_;  // The last generator.

private:
    // The code that leads to the generator and everything it uses, as parameters of its node.
    void describe(script::Modules&, const script::GeneratorCall&, Node&, std::vector<std::tuple<NameId, bool, std::string>>& values);

    Builder builder_;
    Sources& sources_;
    const KnownNodes& before_;
    const Values& common_;
    Context*& reading_;
    std::map<std::pair<std::string, std::size_t>, int> calls_;
};

// Names of what is another in `b` than in `a`.
std::set<std::string> differences(const script::SharedChanges& a, const script::SharedChanges& b);
script::BuildPlan planOf(const ModuleGraph&);
Values commonValues(const Opened&, const Hosting&, Sources&);  // All that modules can see besides their own text.
Node scriptNode(const Opened&, Sources&, const std::vector<std::string>& paths, const Values& common, const std::string& id);
struct Linked {
    ModuleGraph graph;
    std::vector<script::Source> modules;
};
Result<Linked> linkModules(const std::vector<std::string>& paths, Sources&, Context&);  // For a node of scriptNode.
Result<script::Program> loadModules(Opened&, const Hosting&, Context*& reading, std::vector<script::Source> modules, const script::BuildPlan&,
                                    script::BuildObserver&, const std::vector<content::Packed>& known = {});
}
