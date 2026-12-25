#include "Work.hpp"
#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wextra"
#endif
#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#define ENET_IMPLEMENTATION
#include <enet.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#include <algorithm>
#include <charconv>
#include <future>
#include <map>
#include <optional>
#include <thread>
#include <utility>
#if defined(_WIN32)
#include <iphlpapi.h>
#else
#include <ifaddrs.h>
#include <net/if.h>
#endif

namespace haniya::net {
using Clock = std::chrono::steady_clock;
namespace {
// A packet begins with one byte that says what it is; reliable and unreliable messages of a channel do not wait for each other.
constexpr std::uint8_t bytesMark = 0, textMark = 1, welcomeMark = 2;
constexpr std::size_t channels = 64 * 2;
// Why an end hangs up, in the word that ENet sends along.
enum : std::uint32_t { goodbye = 0, noRoom = 1 };
constexpr std::size_t turnedAway = 8;  // Peers above the limit at the same time that are told so.
constexpr std::chrono::milliseconds pingEvery{250};
// Software that redirects connections, such as VPNs and game accelerators, sends the answers to some ports astray. Another port
// gets through, so that a link tries anew from a different one while nobody answers, and waits longer every time.
constexpr std::chrono::milliseconds firstTry{750};

struct Resolved { std::optional<ENetAddress> address; };

ENetHost* linkSocket() {
    const ENetAddress any{ENET_HOST_ANY, ENET_PORT_ANY, 0};
    return enet_host_create(&any, 1, channels, 0, 0);
}

// "game.example.org:7777", "192.168.1.5:7777", "[fe80::1]:7777"
std::optional<std::pair<std::string, std::uint16_t>> parts(const std::string& address) {
    const auto colon = address.rfind(':');
    if (colon == address.npos || colon == 0) return {};
    std::uint16_t port = 0;
    const auto [end, ec] = std::from_chars(address.data() + colon + 1, address.data() + address.size(), port);
    if (ec != std::errc{} || end != address.data() + address.size() || !port) return {};
    auto name = address.substr(0, colon);
    if (name.front() == '[' && name.back() == ']') name = name.substr(1, name.size() - 2);
    return std::pair{name, port};
}

std::string text(const ENetAddress& address) {
    char ip[INET6_ADDRSTRLEN + 1]{};
    enet_address_get_host_ip(&address, ip, sizeof ip);
    std::string out = ip;
    if (out.starts_with("::ffff:")) out = out.substr(7);
    if (out.find(':') != out.npos) out = "[" + out + "]";
    return out + ":" + std::to_string(address.port);
}

// Those that others in the same network can reach this computer by.
std::string ownAddresses() {
    std::string out;
    const auto add = [&](const sockaddr* a) {
        if (!a || a->sa_family != AF_INET) return;
        char ip[INET_ADDRSTRLEN]{};
        inet_ntop(AF_INET, &reinterpret_cast<const sockaddr_in*>(a)->sin_addr, ip, sizeof ip);
        const std::string_view s = ip;
        if (s.starts_with("127.") || s.starts_with("169.254.")) return;
        (out += out.empty() ? "" : " ") += s;
    };
#if defined(_WIN32)
    ULONG size = 0;
    constexpr ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    GetAdaptersAddresses(AF_INET, flags, nullptr, nullptr, &size);
    std::vector<std::uint64_t> memory(size / sizeof(std::uint64_t) + 1);
    auto* first = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(memory.data());
    if (GetAdaptersAddresses(AF_INET, flags, nullptr, first, &size) == NO_ERROR)
        for (auto* a = first; a; a = a->Next)
            if (a->OperStatus == IfOperStatusUp)
                for (auto* u = a->FirstUnicastAddress; u; u = u->Next) add(u->Address.lpSockaddr);
#else
    ifaddrs* first = nullptr;
    if (getifaddrs(&first) == 0) {
        for (auto* a = first; a; a = a->ifa_next)
            if (a->ifa_flags & IFF_UP) add(a->ifa_addr);
        freeifaddrs(first);
    }
#endif
    return out;
}
}  // namespace

struct Links::End {
    std::uint64_t id{};
    bool hosting = false, opened = false, closing = false;
    std::uint32_t most{}, timeout{};  // Milliseconds.
    ENetHost* host{};
    std::future<Resolved> resolving;
    std::optional<ENetAddress> calling;  // While nobody has answered.
    Clock::time_point tryAgain{};
    std::chrono::milliseconds patience = firstTry;
    Clock::time_point since = Clock::now(), pinged{};
    struct Peer { ENetPeer* peer{}; std::uint32_t ping{}; };
    std::map<std::uint32_t, Peer> peers;  // By number, from 1.
    std::uint32_t numbers{};
    std::optional<Arrival> last;  // Given when the end is gone.

    ~End() {
        if (!host) return;
        for (auto& [number, p] : peers) enet_peer_disconnect_now(p.peer, goodbye);
        enet_host_flush(host);
        enet_host_destroy(host);
    }
    std::uint32_t numberOf(const ENetPeer* peer) const {
        for (const auto& [number, p] : peers)
            if (p.peer == peer) return number;
        return 0;
    }
};

Links::Links(const Give& give) : give_(give), ready_(enet_initialize() == 0) {}
Links::~Links() {
    ends_.clear();
    if (ready_) enet_deinitialize();
}

bool Links::busy() const { return !ends_.empty(); }

std::vector<curl_waitfd> Links::sockets() const {
    std::vector<curl_waitfd> out;
    for (const auto& [id, end] : ends_)
        if (end->host) out.push_back({end->host->socket, CURL_WAIT_POLLIN, 0});
    return out;
}

void Links::ask(NetRequest request) {
    if (request.kind == NetRequest::Kind::Open) return open(std::move(request));
    const auto found = ends_.find(request.id);
    if (found == ends_.end()) return;
    if (request.kind == NetRequest::Kind::Send) send(*found->second, request);
    else close(*found->second, request);
}

void Links::cancel(std::uint64_t id) { ends_.erase(id); }

void Links::open(NetRequest request) {
    auto made = std::make_unique<End>();
    auto& end = *made;
    end.id = request.id;
    end.hosting = request.url.empty();
    end.most = request.peers;
    end.timeout = std::uint32_t(request.seconds * 1000);
    if (end.hosting) {
        ENetAddress address{};
        address.host = ENET_HOST_ANY;
        address.port = request.port;
        const auto room = std::min<std::size_t>(end.most + turnedAway, ENET_PROTOCOL_MAXIMUM_PEER_ID);
        if (ready_ && !request.own.empty() && enet_address_set_host_ip_new(&address, request.own.c_str()) != 0) {
            give_({end.id, Arrival::Kind::Failed, "denied", "\"" + request.own + "\" is not an IP address"});
            return;
        }
        if (ready_) end.host = enet_host_create(&address, room, channels, 0, 0);
        if (!end.host) {
            give_({end.id, Arrival::Kind::Failed, "denied", "port " + std::to_string(request.port) + (request.own.empty() ? "" : " of " + request.own) + " cannot be opened; another program may use it" + (request.own.empty() ? "" : ", or this computer has another address")});
            return;
        }
        ENetAddress real{};
        enet_socket_get_address(end.host->socket, &real);
        end.opened = true;
        give_({end.id, Arrival::Kind::News, "open", std::to_string(real.port ? real.port : request.port) + " " + ownAddresses()});
    } else {
        const auto where = parts(request.url);
        if (!where) {
            give_({end.id, Arrival::Kind::Failed, "unreachable", "\"" + request.url + "\" is not an address with a port, such as 192.168.1.5:7777"});
            return;
        }
        if (ready_) end.host = linkSocket();
        if (!end.host) {
            give_({end.id, Arrival::Kind::Failed, "failed", "the system gave no socket"});
            return;
        }
        // Names can take seconds to look up.
        end.resolving = std::async(std::launch::async, [where = *where]() -> Resolved {
            ENetAddress address{};
            address.port = where.second;
            if (enet_address_set_host(&address, where.first.c_str()) != 0) return {};
            return {address};
        });
    }
    ends_.emplace(end.id, std::move(made));
}

void Links::send(End& end, const NetRequest& request) {
    std::uint32_t flags = request.reliable ? ENET_PACKET_FLAG_RELIABLE : ENET_PACKET_FLAG_UNRELIABLE_FRAGMENT | ENET_PACKET_FLAG_UNTHROTTLED;
    auto* packet = enet_packet_create(nullptr, request.body.size() + 1, flags);
    packet->data[0] = request.text ? textMark : bytesMark;
    std::copy(request.body.begin(), request.body.end(), packet->data + 1);
    ++packet->referenceCount;  // Of this function.
    for (auto& [number, p] : end.peers)
        if (request.peer == NetRequest::everyone || request.peer == number)
            enet_peer_send(p.peer, enet_uint8(request.channel * 2 + (request.reliable ? 0 : 1)), packet);
    if (--packet->referenceCount == 0) enet_packet_destroy(packet);
}

void Links::close(End& end, const NetRequest& request) {
    if (request.peer != NetRequest::everyone) {
        if (const auto found = end.peers.find(request.peer); found != end.peers.end()) enet_peer_disconnect_later(found->second.peer, goodbye);
        return;
    }
    end.closing = true;
    end.calling.reset();
    end.since = Clock::now();
    end.last = Arrival{end.id};
    for (auto& [number, p] : end.peers) enet_peer_disconnect_later(p.peer, goodbye);  // After what is still on its way.
}

// Nothing that was sent before is lost, unless the other side does not answer any more.
void Links::finish() {
    for (auto& [id, end] : ends_) {
        NetRequest all;
        if (!end->closing) close(*end, all);
    }
    while (!ends_.empty()) {
        work();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

void Links::service(End& end) {
    if (end.resolving.valid() && end.resolving.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        end.calling = end.resolving.get().address;
        if (!end.calling) {
            end.last = Arrival{end.id, Arrival::Kind::Failed, "unreachable", "nobody knows this address"};
            return;
        }
    }
    if (end.calling && Clock::now() - end.since > std::chrono::milliseconds(end.timeout)) {
        end.last = Arrival{end.id, Arrival::Kind::Failed, "unreachable", "nobody answers there"};
        return;
    }
    if (end.calling && Clock::now() >= end.tryAgain) {
        if (!end.peers.empty()) {
            enet_host_destroy(end.host);
            end.peers.clear();
            end.host = linkSocket();
        }
        if (!end.host) {
            end.last = Arrival{end.id, Arrival::Kind::Failed, "failed", "the system gave no socket"};
            return;
        }
        auto* peer = enet_host_connect(end.host, &*end.calling, channels, 0);
        enet_peer_timeout(peer, 0, end.timeout, end.timeout);
        end.peers[1] = {peer};
        end.tryAgain = Clock::now() + end.patience;
        end.patience = end.patience * 3 / 2;
    }
    ENetEvent event;
    // A link is open once the host has taken it: ENet connects first and may be told afterwards that there is no room.
    const auto opened = [&](const ENetPeer* peer) {
        if (!std::exchange(end.opened, true)) give_({end.id, Arrival::Kind::News, "open", text(peer->address)});
    };
    while (enet_host_service(end.host, &event, 0) > 0) {
        const auto number = end.numberOf(event.peer);
        switch (event.type) {
        case ENET_EVENT_TYPE_CONNECT:
            end.calling.reset();
            if (!end.hosting) break;
            if (end.peers.size() >= end.most || end.closing) {
                enet_peer_disconnect(event.peer, end.closing ? goodbye : noRoom);
            } else {
                enet_peer_timeout(event.peer, 0, end.timeout, end.timeout);
                end.peers[++end.numbers] = {event.peer};
                enet_peer_send(event.peer, 0, enet_packet_create(&welcomeMark, 1, ENET_PACKET_FLAG_RELIABLE));
                give_({end.id, Arrival::Kind::News, "joined", std::to_string(end.numbers) + " " + text(event.peer->address)});
            }
            break;
        case ENET_EVENT_TYPE_RECEIVE:
            if (number && event.packet->dataLength) {
                const auto* data = event.packet->data;
                opened(event.peer);
                if (data[0] != welcomeMark)
                    give_({end.id, Arrival::Kind::News, data[0] == textMark ? "text" : "bytes", std::to_string(number),
                           std::make_shared<const script::Bytes>(data + 1, data + event.packet->dataLength)});
            }
            enet_packet_destroy(event.packet);
            break;
        case ENET_EVENT_TYPE_DISCONNECT:
        case ENET_EVENT_TYPE_DISCONNECT_TIMEOUT: {
            if (!number) break;
            end.peers.erase(number);
            const bool lost = event.type == ENET_EVENT_TYPE_DISCONNECT_TIMEOUT;
            if (end.hosting) {
                if (!end.closing) give_({end.id, Arrival::Kind::News, "left", std::to_string(number) + (lost ? " lost" : " closed")});
            } else if (end.closing || (!lost && event.data == goodbye)) {
                end.last = Arrival{end.id};
            } else if (event.data == noRoom && !lost) {
                end.last = Arrival{end.id, Arrival::Kind::Failed, "full", "the host takes nobody else"};
            } else {
                end.last = Arrival{end.id, Arrival::Kind::Failed, "lost", "nothing was heard of the host for " + std::to_string(end.timeout / 1000) + " seconds"};
            }
            break;
        }
        case ENET_EVENT_TYPE_NONE: break;
        }
    }
    if (const auto now = Clock::now(); now - end.pinged >= pingEvery) {
        end.pinged = now;
        for (auto& [number, p] : end.peers)
            if (const auto ping = p.peer->roundTripTime; end.opened && ping != p.ping)
                give_({end.id, Arrival::Kind::News, "ping", std::to_string(number) + " " + std::to_string(p.ping = ping)});
    }
}

void Links::work() {
    for (auto it = ends_.begin(); it != ends_.end();) {
        auto& end = *it->second;
        service(end);
        const bool over = end.last && (!end.closing || end.peers.empty() || Clock::now() - end.since > std::chrono::seconds(1));
        if (!over) {
            ++it;
            continue;
        }
        auto last = std::move(*end.last);
        it = ends_.erase(it);
        give_(std::move(last));
    }
}
}  // namespace haniya::net
