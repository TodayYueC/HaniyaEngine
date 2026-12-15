#pragma once
#include <haniya/authoring/Overrides.hpp>
#include <functional>
#include <memory>

namespace haniya::authoring {
struct Snapshot {
    Nodes nodes;
    Overrides overrides;
    std::map<ObjectId,Collection> generated;
    bool operator==(const Snapshot&) const = default;
};

struct Stamp {
    std::uint64_t revision,serial;
    std::string diskDigest,dependencyDigest;
    bool operator==(const Stamp&) const = default;
};

class Proposal {
    friend class Session;
    std::shared_ptr<const Snapshot> origin;
    Stamp base;
    std::string request;
    std::shared_ptr<const Snapshot> next;
public:
    const Snapshot& candidate() const { return *next; }
};

class Session {
public:
    using Edit = std::function<void(Snapshot&)>;
    // Publisher must verify expected disk and dependencies under lock and either
    // publish all changes or throw. It returns the installed content digest.
    using Publish = std::function<std::string(const Stamp&,const Snapshot&,std::uint64_t)>;

    Session(Snapshot initial,std::uint64_t revision,std::string disk,std::string dependencies);
    Session(const Session&)=delete;
    Session& operator=(const Session&)=delete;
    const Snapshot& current() const { return *current_; }
    bool dirty() const { return current_!=saved_; }
    const Stamp& stamp() const { return stamp_; }
    Proposal preview(const Stamp&,std::string request,const Edit&) const;
    bool accept(const Proposal&,const std::string& dependencies);
    void undo();
    void redo();
    bool save(const Publish&);
private:
    using State = std::shared_ptr<const Snapshot>;
    using Stack = std::vector<State>;
    Stamp stamp_;
    State current_,saved_;
    Stack undo_,redo_;
    std::set<std::string> requests_;
    void restore(Stack& from,Stack& to);
};
}
