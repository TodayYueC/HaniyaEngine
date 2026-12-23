#include "Work.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstring>
#include <deque>
#include <filesystem>
#include <cstdlib>
#include <optional>
#include <utility>

namespace haniya::net {
using Clock = std::chrono::steady_clock;
constexpr std::chrono::seconds goodbye{3};  // For the other side to say it back.

struct Web::Transfer {
    std::uint64_t id{};
    bool socket = false, opened = false;
    CURL* easy{};
    curl_slist* headers{};
    script::Bytes body, data;
    std::vector<std::pair<std::string, std::string>> answered;  // Header fields.
    std::deque<NetRequest> sending;
    bool coded = false;  // The code is in front of the reason.
    std::size_t sent{};  // Of the first in `sending`.
    std::string closing;  // "1000 reason", from the other side.
    std::optional<Clock::time_point> closed;  // When this side said so.
    const Give* give{};
    char problem[CURL_ERROR_SIZE]{};

    void open() {
        if (!std::exchange(opened, true)) (*give)({id, Arrival::Kind::News, "open"});
    }
    ~Transfer() {
        curl_slist_free_all(headers);
        curl_easy_cleanup(easy);
    }
};

namespace {
// Windows brings its own. Elsewhere it is one of these files, or what the usual variable names.
std::string certificates() {
#if !defined(_WIN32)
    if (const char* named = std::getenv("SSL_CERT_FILE")) return named;
    for (const char* file : {"/etc/ssl/certs/ca-certificates.crt", "/etc/pki/tls/certs/ca-bundle.crt", "/etc/ssl/ca-bundle.pem", "/etc/ssl/cert.pem"})
        if (std::error_code ec; std::filesystem::exists(file, ec)) return file;
#endif
    return {};
}
std::string trimmed(std::string_view s) {
    const auto first = s.find_first_not_of(" \t\r\n"), last = s.find_last_not_of(" \t\r\n");
    return first == s.npos ? std::string{} : std::string(s.substr(first, last - first + 1));
}
const char* codeOf(CURLcode how) {
    switch (how) {
    case CURLE_COULDNT_RESOLVE_HOST:
    case CURLE_COULDNT_RESOLVE_PROXY:
    case CURLE_COULDNT_CONNECT: return "unreachable";
    case CURLE_OPERATION_TIMEDOUT: return "timeout";
    case CURLE_PEER_FAILED_VERIFICATION:
    case CURLE_SSL_CACERT_BADFILE:
    case CURLE_SSL_CONNECT_ERROR: return "insecure";
    default: return "failed";
    }
}
}  // namespace

Web::Web(const Give& give) : give_(give), certificates_(certificates()) {
    curl_global_init(CURL_GLOBAL_DEFAULT);
    multi_ = curl_multi_init();
}

Web::~Web() {
    for (auto& [id, t] : transfers_) {
        if (t->opened) {
            std::size_t sent = 0;
            curl_ws_send(t->easy, "\x03\xe9", 2, &sent, 0, CURLWS_CLOSE);  // 1001: going away.
        }
        curl_multi_remove_handle(multi_, t->easy);
    }
    transfers_.clear();
    curl_multi_cleanup(multi_);
    curl_global_cleanup();
}

std::size_t Web::header(char* data, std::size_t, std::size_t size, void* self) {
    auto& t = *static_cast<Transfer*>(self);
    const std::string_view line(data, size);
    if (line.starts_with("HTTP/")) t.answered.clear();  // Another answer, after a redirection.
    else if (const auto colon = line.find(':'); colon != line.npos) {
        auto name = trimmed(line.substr(0, colon));
        std::transform(name.begin(), name.end(), name.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; });
        t.answered.emplace_back(std::move(name), trimmed(line.substr(colon + 1)));
    }
    return size;
}

std::size_t Web::received(char* data, std::size_t, std::size_t size, void* self) {
    auto& t = *static_cast<Transfer*>(self);
    if (t.socket) {
        const auto* frame = curl_ws_meta(t.easy);
        if (!frame) return size;
        if (frame->flags & CURLWS_CLOSE) {
            const auto* bytes = reinterpret_cast<const std::uint8_t*>(data);
            t.closing = size >= 2 ? std::to_string(bytes[0] << 8 | bytes[1]) + " " + std::string(data + 2, size - 2) : "1005 ";
            if (!t.closed) {
                std::size_t sent = 0;
                curl_ws_send(t.easy, data, size, &sent, 0, CURLWS_CLOSE);
            }
            return size;
        }
        if (frame->flags & (CURLWS_PING | CURLWS_PONG)) return size;
        t.open();
        t.data.insert(t.data.end(), data, data + size);
        if (!frame->bytesleft && !(frame->flags & CURLWS_CONT))
            (*t.give)({t.id, Arrival::Kind::News, frame->flags & CURLWS_TEXT ? "text" : "bytes", {}, std::make_shared<const script::Bytes>(std::exchange(t.data, {}))});
        return size;
    }
    t.data.insert(t.data.end(), data, data + size);
    return size;
}

void Web::ask(NetRequest request) {
    if (request.kind == NetRequest::Kind::Fetch || request.kind == NetRequest::Kind::Open) return begin(std::move(request));
    if (const auto found = transfers_.find(request.id); found != transfers_.end()) found->second->sending.push_back(std::move(request));
}

void Web::begin(NetRequest request) {
    auto made = std::make_unique<Transfer>();
    auto& t = *made;
    t.id = request.id;
    t.give = &give_;
    t.socket = request.kind == NetRequest::Kind::Open;
    t.body = std::move(request.body);
    t.easy = curl_easy_init();
    const auto set = [&](CURLoption option, auto value) { curl_easy_setopt(t.easy, option, value); };
    set(CURLOPT_URL, request.url.c_str());
    set(CURLOPT_PRIVATE, &t);
    set(CURLOPT_ERRORBUFFER, t.problem);
    set(CURLOPT_NOSIGNAL, 1L);
    set(CURLOPT_WRITEDATA, &t);
    set(CURLOPT_HEADERDATA, &t);
    curl_easy_setopt(t.easy, CURLOPT_WRITEFUNCTION, &Web::received);
    curl_easy_setopt(t.easy, CURLOPT_HEADERFUNCTION, &Web::header);
    set(CURLOPT_PROTOCOLS_STR, t.socket ? "ws,wss" : "http,https");
    set(CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
    set(CURLOPT_FOLLOWLOCATION, t.socket ? 0L : long(CURLFOLLOW_OBEYCODE));
    set(CURLOPT_MAXREDIRS, 20L);
    set(CURLOPT_USERAGENT, "HaniyaEngine");
    const long seconds = std::max(1L, long(request.seconds));
    set(CURLOPT_CONNECTTIMEOUT, seconds);
    if (!t.socket) {  // Stopped when nothing comes for that long, however long all of it takes.
        set(CURLOPT_LOW_SPEED_LIMIT, 1L);
        set(CURLOPT_LOW_SPEED_TIME, seconds);
    }
    if (!certificates_.empty()) set(CURLOPT_CAINFO, certificates_.c_str());
    if (!t.socket) {
        if (request.method == "HEAD") set(CURLOPT_NOBODY, 1L);
        else if (!t.body.empty() || request.method == "POST") {
            set(CURLOPT_POST, 1L);
            set(CURLOPT_POSTFIELDSIZE_LARGE, curl_off_t(t.body.size()));
            set(CURLOPT_POSTFIELDS, reinterpret_cast<const char*>(t.body.data()));
        }
        set(CURLOPT_CUSTOMREQUEST, request.method == "HEAD" ? nullptr : request.method.c_str());
        t.headers = curl_slist_append(t.headers, "Expect:");
        const auto typed = [](const auto& h) { return h.first.size() == 12 && std::equal(h.first.begin(), h.first.end(), "content-type", [](char a, char b) { return (a | 32) == b; }); };
        if (std::none_of(request.headers.begin(), request.headers.end(), typed))
            t.headers = curl_slist_append(t.headers, t.body.empty() ? "Content-Type:" : request.text ? "Content-Type: text/plain;charset=UTF-8" : "Content-Type: application/octet-stream");
    }
    for (const auto& [name, value] : request.headers) t.headers = curl_slist_append(t.headers, (name + (value.empty() ? ";" : ": " + value)).c_str());
    set(CURLOPT_HTTPHEADER, t.headers);
    curl_multi_add_handle(multi_, t.easy);
    transfers_.emplace(t.id, std::move(made));
}

void Web::cancel(std::uint64_t id) {
    const auto found = transfers_.find(id);
    if (found == transfers_.end()) return;
    curl_multi_remove_handle(multi_, found->second->easy);
    transfers_.erase(found);
}

void Web::end(Transfer& t, CURLcode how) {
    curl_multi_remove_handle(multi_, t.easy);
    Arrival out{t.id, Arrival::Kind::Failed, codeOf(how), t.problem[0] ? t.problem : curl_easy_strerror(how)};
    long status = 0;
    curl_easy_getinfo(t.easy, CURLINFO_RESPONSE_CODE, &status);
    if (t.socket) {
        if (!t.closing.empty() || t.closed) out = {t.id, Arrival::Kind::Done, {}, t.closing.empty() ? "1000 " : t.closing};
        else if (t.opened) out.code = "lost";
        else if (status) out = {t.id, Arrival::Kind::Failed, "refused", "the server answered " + std::to_string(status) + " instead of opening a WebSocket"};
    } else if (how == CURLE_OK) {
        const char* url = nullptr;
        curl_easy_getinfo(t.easy, CURLINFO_EFFECTIVE_URL, &url);
        nlohmann::json about{{"status", status}, {"url", url ? url : ""}, {"headers", nlohmann::json::array()}};
        for (const auto& [name, value] : t.answered) about["headers"].push_back({name, value});
        out = {t.id, Arrival::Kind::Done, {}, about.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace), std::make_shared<const script::Bytes>(std::move(t.data))};
    }
    transfers_.erase(t.id);
    give_(std::move(out));
}

void Web::work() {
    int running = 0;
    curl_multi_perform(multi_, &running);
    for (int left = 0; const CURLMsg* message = curl_multi_info_read(multi_, &left);) {
        if (message->msg != CURLMSG_DONE) continue;
        Transfer* t = nullptr;
        curl_easy_getinfo(message->easy_handle, CURLINFO_PRIVATE, &t);
        end(*t, message->data.result);
    }
    std::vector<std::uint64_t> closed;
    for (auto& [id, t] : transfers_) {
        if (!t->socket) continue;
        if (!t->opened) {
            long status = 0;
            curl_easy_getinfo(t->easy, CURLINFO_RESPONSE_CODE, &status);
            if (status != 101) continue;
            t->open();
        }
        while (!t->sending.empty()) {
            auto& next = t->sending.front();
            const bool close = next.kind == NetRequest::Kind::Close;
            if (close && !std::exchange(t->coded, true)) {
                const char code[2]{char(next.code >> 8), char(next.code)};
                next.body.insert(next.body.begin(), code, code + 2);
            }
            std::size_t sent = 0;
            const auto how = curl_ws_send(t->easy, next.body.data() + t->sent, next.body.size() - t->sent, &sent, 0, close ? CURLWS_CLOSE : next.text ? CURLWS_TEXT : CURLWS_BINARY);
            t->sent += sent;
            if (how == CURLE_AGAIN || t->sent < next.body.size()) break;
            if (close) t->closed = Clock::now();
            t->sent = 0;
            t->sending.pop_front();
            if (how != CURLE_OK) break;  // The transfer ends with the reason.
        }
        if (t->closed && Clock::now() - *t->closed > goodbye) closed.push_back(id);
    }
    for (const auto id : closed) {
        end(*transfers_.at(id), CURLE_OK);
    }
}
}  // namespace haniya::net
