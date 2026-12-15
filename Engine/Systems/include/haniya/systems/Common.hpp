#pragma once
#include <haniya/world/Simulation.hpp>

namespace haniya::systems {
// Explicit names instead of a using-directive, so code that also sees older haniya types stays unambiguous.
using world::Affine;
using world::Commands;
using world::EntityHandle;
using world::Error;
using world::ErrorCode;
using world::Pending;
using world::Phase;
using world::Quat;
using world::Simulation;
using world::Status;
using world::StepContext;
using world::StepReport;
using world::System;
using world::Tick;
using world::Transform;
using world::Vec3;
using world::World;
template<class T> using Result = world::Result<T>;
}
