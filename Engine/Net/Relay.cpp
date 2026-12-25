#include <haniya/net/Relay.hpp>
#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wextra"
#endif
#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#include <enet.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#include <algorithm>
#include <chrono>
#include <memory>
#include <queue>
#include <random>
#include <string>
#include <vector>

namespace haniya::net {
namespace {
using Clock = std::chrono::steady_clock;

struct Socket {
    ENetSocket socket = ENET_SOCKET_NULL;
    explicit Socket(std::uint16_t port) : socket(enet_socket_create(ENET_SOCKET_TYPE_DATAGRAM)) {
        if (socket == ENET_SOCKET_NULL) return;
        enet_socket_set_option(socket, ENET_SOCKOPT_IPV6_V6ONLY, 0);
        enet_socket_set_option(socket, ENET_SOCKOPT_NONBLOCK, 1);
        enet_socket_set_option(socket, ENET_SOCKOPT_RCVBUF, 1 << 20);
        enet_socket_set_option(socket, ENET_SOCKOPT_SNDBUF, 1 << 20);
        const auto address = here(port);
        if (enet_socket_bind(socket, &address) != 0) enet_socket_destroy(socket), socket = ENET_SOCKET_NULL;
    }
    Socket(const Socket&) = delete;
    ~Socket() { if (socket != ENET_SOCKET_NULL) enet_socket_destroy(socket); }
    static ENetAddress here(std::uint16_t port) {
        ENetAddress out{};
        enet_address_set_host_ip_new(&out, "127.0.0.1");
        out.port = port;
        return out;
    }
};

struct Player {
    ENetAddress address;
    std::unique_ptr<Socket> speaks;  // For the player, towards the host.
};
struct Packet {
    Clock::time_point due;
    std::uint64_t number;
    ENetSocket from;
    ENetAddress to;
    std::vector<std::uint8_t> bytes;
    bool operator<(const Packet& o) const { return due != o.due ? due > o.due : number > o.number; }  // The next one on top.
};
}  // namespace

base::Result<Relayed> relay(const BadLine& line, const std::function<void(std::uint16_t)>& ready, const std::atomic<bool>& stop) {
    struct System {
        bool ready = enet_initialize() == 0;
        ~System() { if (ready) enet_deinitialize(); }
    } system;
    if (!system.ready) return base::Error{base::ErrorCode::Unsupported, "relay", "the system gives no network"};
    Socket front(line.port);
    if (front.socket == ENET_SOCKET_NULL) return base::Error{base::ErrorCode::Conflict, "relay", "port " + std::to_string(line.port) + " cannot be opened; another program may use it"};
    ENetAddress own{};
    enet_socket_get_address(front.socket, &own);
    ready(own.port);

    const auto host = Socket::here(line.target);
    std::vector<Player> players;
    std::priority_queue<Packet> waiting;
    std::mt19937 random{1};
    std::uniform_real_distribution<double> share(0, 1), jitter(-1, 1);
    std::vector<std::uint8_t> room(65536);
    Relayed out;
    std::uint64_t number = 0;
    const auto start = Clock::now();
    const auto seconds = [](double s) { return std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(s)); };
    // What has arrived at a socket; `carry` says who gets it from where.
    const auto read = [&](ENetSocket socket, const auto& carry) {
        for (;;) {
            ENetAddress sender{};
            ENetBuffer buffer{};
            buffer.data = room.data(), buffer.dataLength = room.size();
            const int size = enet_socket_receive(socket, &sender, &buffer, 1);
            if (size <= 0) return;  // Nothing more, or the other side is gone, which its own timeout tells.
            if (share(random) < line.loss) { ++out.lost; continue; }
            const auto [from, to] = carry(sender);
            const auto late = std::max(0.0, line.delay + line.jitter * jitter(random));
            waiting.push({Clock::now() + seconds(late), number++, from, to, {room.begin(), room.begin() + size}});
        }
    };
    while (!stop && (line.seconds <= 0 || Clock::now() - start < seconds(line.seconds))) {
        read(front.socket, [&](const ENetAddress& sender) {
            auto player = std::find_if(players.begin(), players.end(), [&](const Player& p) { return p.address.port == sender.port && enet_host_equal(p.address.host, sender.host); });
            if (player == players.end()) player = players.insert(players.end(), Player{sender, std::make_unique<Socket>(std::uint16_t{0})});
            return std::pair{player->speaks->socket, host};
        });
        for (const auto& player : players)
            read(player.speaks->socket, [&](const ENetAddress&) { return std::pair{front.socket, player.address}; });
        while (!waiting.empty() && waiting.top().due <= Clock::now()) {
            const auto& packet = waiting.top();
            ENetBuffer buffer{};
            buffer.data = const_cast<std::uint8_t*>(packet.bytes.data()), buffer.dataLength = packet.bytes.size();
            enet_socket_send(packet.from, &packet.to, &buffer, 1);
            ++out.passed;
            waiting.pop();
        }
        enet_uint32 wanted = ENET_SOCKET_WAIT_RECEIVE;
        enet_socket_wait(front.socket, &wanted, 1);  // Milliseconds.
    }
    return out;
}
}  // namespace haniya::net
