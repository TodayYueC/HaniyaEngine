#pragma once
// How the script host adds, changes and removes the events its modules define.
#include "Internal.hpp"
#include <haniya/script/Events.hpp>

namespace haniya::script {
struct EventChanges {
    std::set<std::string> names, own;  // All of the new modules, and those no one else registered.
    std::set<std::string> added, removed;
    std::vector<ComponentDesc> migrate;
};
// Adds new events at once, so that systems can be checked against them; the rest waits for applyEvents.
Result<EventChanges> prepareEvents(Simulation& simulation, const std::vector<ComponentDesc>& next, const std::set<std::string>& own);
void undoEvents(Simulation& simulation, const EventChanges& changes);
void applyEvents(Simulation& simulation, const EventChanges& changes);
}
