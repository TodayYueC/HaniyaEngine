#pragma once
// The two halves of the network thread. Everything here is called on that thread.
#include <haniya/net/Network.hpp>
#include <curl/curl.h>
#include <functional>
#include <map>

namespace haniya::net {
using script::Arrival;
using script::NetRequest;
using Give = std::function<void(Arrival)>;

// HTTP requests and WebSockets, all in one multi handle.
class Web {
public:
    explicit Web(const Give& give);
    ~Web();
    void ask(NetRequest request);
    void cancel(std::uint64_t id);
    void work();
    CURLM* multi() const { return multi_; }

private:
    struct Transfer;
    void begin(NetRequest request);
    void end(Transfer& transfer, CURLcode how);
    static std::size_t received(char* data, std::size_t, std::size_t size, void* self);
    static std::size_t header(char* data, std::size_t, std::size_t size, void* self);

    const Give& give_;
    CURLM* multi_;
    std::string certificates_;
    std::map<std::uint64_t, std::unique_ptr<Transfer>> transfers_;
};

// Hosts, and links to hosts on other computers.
class Links {
public:
    explicit Links(const Give& give);
    ~Links();
    void ask(NetRequest request);
    void cancel(std::uint64_t id);
    void work();
    void finish();  // Closes everything, which takes a second at most.
    bool busy() const;
    std::vector<curl_waitfd> sockets() const;  // To wait on.

private:
    struct End;
    void open(NetRequest request);
    void send(End& end, const NetRequest& request);
    void close(End& end, const NetRequest& request);
    void service(End& end);

    const Give& give_;
    bool ready_;
    std::map<std::uint64_t, std::unique_ptr<End>> ends_;
};
}  // namespace haniya::net
