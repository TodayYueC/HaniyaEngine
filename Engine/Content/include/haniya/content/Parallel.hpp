#pragma once
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <thread>
#include <vector>

namespace haniya::content {
// Calls each(0) ... each(count - 1), as many at once as there are processor cores.
template<class Each> void inParallel(std::size_t count, const Each& each) {
    std::atomic<std::size_t> next{0};
    const auto work = [&] {
        for (std::size_t i; (i = next++) < count;) each(i);
    };
    std::vector<std::jthread> helpers;
    for (std::size_t i = 1; i < std::min<std::size_t>(std::thread::hardware_concurrency(), count); ++i) helpers.emplace_back(work);
    work();
}
}
