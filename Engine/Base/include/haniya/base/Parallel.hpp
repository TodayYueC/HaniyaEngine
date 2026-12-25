#pragma once
#include <cstddef>
#include <functional>

namespace haniya::base {
// Calls each(0) ... each(count - 1), some of them on other processor cores, and returns after the last one. The threads wait between calls,
// so this pays off for work of a fraction of a millisecond. Which thread does what is left to chance: the result must not depend on it.
// While another thread uses them, and from inside of `each`, everything runs on the calling thread.
void parallel(std::size_t count, const std::function<void(std::size_t)>& each);
}
