#include <haniya/authoring/Session.hpp>
#include <limits>

namespace haniya::authoring {
namespace {
void validate(const Snapshot& snapshot) {
    resolveHierarchy(snapshot.nodes);
    for (const auto& [id,items]:snapshot.generated) {
        if (id!=items.generator().id || !snapshot.nodes.contains(id) ||
            snapshot.nodes.at(id).flat!=items.generator().flat)
            throw std::invalid_argument("invalid generator owner");
    }
    for (const auto& [key,edit]:snapshot.overrides.edits()) {
        auto collection=snapshot.generated.find(key.member.generator);
        if (collection==snapshot.generated.end()) throw std::invalid_argument("missing collection");
        snapshot.overrides.effective(collection->second,key.member);
    }
    for (const auto& [ref,item]:snapshot.overrides.extracted()) {
        if (!snapshot.nodes.contains(item.id))
            throw std::invalid_argument("missing extracted object");
    }
}

void guard(const Stamp& stamp) {
    if (stamp.serial==std::numeric_limits<std::uint64_t>::max())
        throw std::overflow_error("serial exhausted");
}
}

Session::Session(Snapshot initial,std::uint64_t revision,std::string disk,std::string dependencies)
    : stamp_{revision,0,std::move(disk),std::move(dependencies)},
      current_(std::make_shared<const Snapshot>(std::move(initial))),saved_(current_) {
    validate(*current_);
}

Proposal Session::preview(const Stamp& base,std::string request,const Edit& edit) const {
    if (base!=stamp_ || request.empty()) throw std::invalid_argument("revision.conflict");
    auto next=*current_;
    edit(next);
    validate(next);
    Proposal result;
    result.origin=current_;
    result.base=stamp_;
    result.request=std::move(request);
    result.next=std::make_shared<const Snapshot>(std::move(next));
    return result;
}

bool Session::accept(const Proposal& proposal,const std::string& dependencies) {
    if (requests_.contains(proposal.request)) return false;
    if (proposal.origin!=current_ || proposal.base!=stamp_ || dependencies!=stamp_.dependencyDigest || !proposal.next ||
        proposal.request.empty()) throw std::invalid_argument("revision.conflict");
    guard(stamp_);
    validate(*proposal.next);
    if (*proposal.next==*current_) return false;
    undo_.push_back(current_);
    try { requests_.insert(proposal.request); }
    catch (...) {undo_.pop_back();throw;}
    current_=proposal.next;
    redo_.clear();
    if (undo_.size()>64) undo_.erase(undo_.begin());
    ++stamp_.serial;
    return true;
}

void Session::restore(Stack& from,Stack& to) {
    if (from.empty()) throw std::out_of_range("empty history");
    guard(stamp_);
    to.push_back(current_);
    current_=from.back();
    from.pop_back();
    ++stamp_.serial;
}

void Session::undo() { restore(undo_,redo_); }
void Session::redo() { restore(redo_,undo_); }

bool Session::save(const Publish& publish) {
    if (!dirty()) return false;
    if (stamp_.revision==std::numeric_limits<std::uint64_t>::max())
        throw std::overflow_error("revision exhausted");
    stamp_.diskDigest=publish(stamp_,*current_,stamp_.revision+1);
    ++stamp_.revision;
    saved_=current_;
    return true;
}
}
