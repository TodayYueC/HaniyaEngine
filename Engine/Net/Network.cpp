#include "Work.hpp"
#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <set>
#include <thread>
#include <utility>

namespace haniya::net {
struct Network::State {
    std::mutex lock;
    std::condition_variable idle;
    std::vector<NetRequest> asked;
    std::vector<std::uint64_t> cancelled;
    std::vector<Arrival> ready;
    std::set<std::uint64_t> fetching, open;
    bool ending = false;
    CURLM* multi{};  // To wake the thread with.
    std::thread thread;

    void give(Arrival arrival) {
        const std::lock_guard held(lock);
        if (arrival.kind != Arrival::Kind::News) {
            fetching.erase(arrival.id);
            open.erase(arrival.id);
        }
        ready.push_back(std::move(arrival));
        idle.notify_all();
    }

    void run() {
        const Give gives = [this](Arrival a) { give(std::move(a)); };
        Web web(gives);
        Links links(gives);
        for (;;) {
            std::vector<NetRequest> requests;
            std::vector<std::uint64_t> stops;
            bool last;
            {
                const std::lock_guard held(lock);
                multi = web.multi();
                last = ending;
                requests.swap(asked);
                stops.swap(cancelled);
            }
            for (auto& r : requests) {
                if (r.target == NetRequest::Target::Web) web.ask(std::move(r));
                else links.ask(std::move(r));
            }
            for (const auto id : stops) {
                web.cancel(id);
                links.cancel(id);
            }
            web.work();
            links.work();
            if (last) {
                links.finish();
                break;
            }
            auto sockets = links.sockets();
            // Links resend what got lost, for which they need to run often.
            curl_multi_poll(web.multi(), sockets.data(), unsigned(sockets.size()), links.busy() ? 5 : 1000, nullptr);
        }
        const std::lock_guard held(lock);
        multi = nullptr;
    }
    void wake() {
        if (multi) curl_multi_wakeup(multi);
    }
};

Network::Network() : state_(std::make_unique<State>()) {}

Network::~Network() {
    if (!state_->thread.joinable()) return;
    {
        const std::lock_guard held(state_->lock);
        state_->ending = true;
        state_->wake();
    }
    state_->thread.join();
}

void Network::ask(NetRequest request) {
    auto& s = *state_;
    const std::lock_guard held(s.lock);
    if (request.kind == NetRequest::Kind::Fetch) s.fetching.insert(request.id);
    else if (request.kind == NetRequest::Kind::Open) s.open.insert(request.id);
    s.asked.push_back(std::move(request));
    if (!s.thread.joinable()) s.thread = std::thread([&s] { s.run(); });
    s.wake();
}

void Network::cancel(std::uint64_t id) {
    auto& s = *state_;
    const std::lock_guard held(s.lock);
    s.fetching.erase(id);
    s.open.erase(id);
    std::erase_if(s.ready, [&](const Arrival& a) { return a.id == id; });
    s.cancelled.push_back(id);
    s.wake();
}

std::vector<Arrival> Network::take() {
    const std::lock_guard held(state_->lock);
    return std::exchange(state_->ready, {});
}

void Network::finish() {
    std::unique_lock held(state_->lock);
    state_->idle.wait(held, [&] { return state_->fetching.empty(); });
}

bool Network::linked() const {
    const std::lock_guard held(state_->lock);
    return !state_->open.empty();
}
}  // namespace haniya::net
