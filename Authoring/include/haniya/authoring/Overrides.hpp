#pragma once
#include <haniya/authoring/Generation.hpp>

namespace haniya::authoring {
struct FieldRef {
    MemberRef member;
    std::string name;
    auto operator<=>(const FieldRef&) const = default;
};

struct Override {
    schema::Value base;
    schema::Value edited;
    bool pinned;
    bool operator==(const Override&) const = default;
};

struct Conflict {
    FieldRef field;
    Override prior;
    std::optional<schema::Value> incoming;
};

struct Extracted {
    bool operator==(const Extracted&) const = default;
    ObjectId id;
    Instance instance;
};

// Used on a candidate snapshot. Publish only when reconcile returns no conflicts.
class Overrides {
    friend Overrides decodeOverrides(std::string_view);
public:
    bool operator==(const Overrides&) const = default;
    using Edits = std::map<FieldRef,Override>;
    const Edits& edits() const { return edits_; }
    const std::map<MemberRef,Extracted>& extracted() const { return extracted_; }
    void set(const Collection&, FieldRef, schema::Value, bool pinned=false);
    void discard(const FieldRef& field) { edits_.erase(field); }
    std::vector<Conflict> reconcile(const Collection&);
    void keep(const Collection&,const FieldRef&);
    void rebind(const Collection&,const FieldRef&,MemberRef);
    Instance effective(const Collection&,const MemberRef&) const;
    void extract(const Collection&,const MemberRef&,ObjectId,Nodes&);
private:
    Edits edits_;
    std::map<MemberRef,Extracted> extracted_;
};
}
