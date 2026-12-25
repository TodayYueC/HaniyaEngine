// native.net for Lib/Net.js: turns what scripts ask of other computers into requests of the host.
#include "Internal.hpp"
#include <cmath>
#include <cstring>
#include <ostream>

namespace haniya::script {
namespace {
using Kind = NetRequest::Kind;
using Target = NetRequest::Target;

Error wrong(std::string path, std::string why) { return Error{ErrorCode::InvalidValue, std::move(path), std::move(why)}; }

// A line break would begin another header.
bool oneLine(std::string_view s) { return std::none_of(s.begin(), s.end(), [](unsigned char c) { return c < 0x20 && c != '\t'; }); }
bool token(std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isalnum(c) || std::strchr("!#$%&'*+-.^_`|~", c); });
}

Status readData(JSContext* ctx, JSValueConst v, NetRequest& out, const std::string& path) {
    if (JS_IsString(v)) {
        std::size_t size = 0;
        const char* text = JS_ToCStringLen(ctx, &size, v);
        out.body.assign(text, text + size);
        JS_FreeCString(ctx, text);
        out.text = true;
        return {};
    }
    if (jsReadByteView(ctx, v, out.body)) return {};
    return wrong(path, "expected text, a typed array or an ArrayBuffer; use JSON.stringify for objects");
}

Status readNumber(JSContext* ctx, JSValueConst object, const char* name, double low, double high, bool whole, double& out, const std::string& path) {
    JSValue v = JS_GetPropertyStr(ctx, object, name);
    const bool given = !JS_IsUndefined(v), good = !given || (jsReadNumber(ctx, v, out) && out >= low && out <= high && (!whole || out == std::floor(out)));
    JS_FreeValue(ctx, v);
    if (good) return {};
    char range[96];
    std::snprintf(range, sizeof range, "expected a %snumber from %.10g to %.10g", whole ? "whole " : "", low, high);
    return Error{ErrorCode::OutOfRange, path + "." + name, range};
}

Status readHeaders(JSContext* ctx, JSValueConst opts, NetRequest& out, const std::string& path) {
    JSValue headers = JS_GetPropertyStr(ctx, opts, "headers");
    JSPropertyEnum* names = nullptr;
    std::uint32_t count = 0;
    Status err;
    if (JS_IsObject(headers) && JS_GetOwnPropertyNames(ctx, &names, &count, headers, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0) {
        for (std::uint32_t i = 0; i < count && !err; ++i) {
            JSValue name = JS_AtomToString(ctx, names[i].atom), value = JS_GetProperty(ctx, headers, names[i].atom);
            out.headers.emplace_back(jsReadString(ctx, name), jsReadString(ctx, value));
            const auto& [n, v] = out.headers.back();
            if (!token(n)) err = wrong(path + ".headers", "\"" + n + "\" is not the name of a header");
            else if (!JS_IsString(value) || !oneLine(v)) err = wrong(path + ".headers." + n, "expected one line of text");
            JS_FreeValue(ctx, name);
            JS_FreeValue(ctx, value);
        }
        JS_FreePropertyEnum(ctx, names, count);
    } else if (!JS_IsUndefined(headers)) {
        err = wrong(path + ".headers", "expected an object such as { \"Accept\": \"application/json\" }");
    }
    JS_FreeValue(ctx, headers);
    return err;
}

Status readOpening(JSContext* ctx, const std::string& op, JSValueConst address, JSValueConst opts, NetRequest& out) {
    const std::string path = op == "fetch" ? "net.fetch" : op == "socket" ? "net.socket" : op == "host" ? "net.host" : "net.join";
    if (!JS_IsObject(opts)) return wrong(path, "expected options as an object");
    out.target = op == "fetch" || op == "socket" ? Target::Web : Target::Link;
    out.kind = op == "fetch" ? Kind::Fetch : Kind::Open;
    if (op != "host") {
        out.url = JS_IsString(address) ? jsReadString(ctx, address) : std::string{};
        if (std::any_of(out.url.begin(), out.url.end(), [](unsigned char c) { return c <= ' ' || c == 127; }))
            return wrong(path, "an address has no spaces or line breaks; encode text in it with encodeURIComponent");
        const auto begins = [&](std::string_view scheme) { return out.url.size() > scheme.size() && out.url.starts_with(scheme); };
        const bool good = op == "fetch" ? begins("http://") || begins("https://") : op == "socket" ? begins("ws://") || begins("wss://") : !out.url.empty();
        if (!good)
            return wrong(path, op == "fetch" ? "expected an address that begins with https:// or http://" : op == "socket" ? "expected an address that begins with wss:// or ws://"
                                                                                                            : "expected the address of a host, such as \"192.168.1.5:7777\"");
    }
    out.seconds = out.target == Target::Web ? 30 : 10;
    if (auto err = readNumber(ctx, opts, "timeout", 0.1, 3600, false, out.seconds, path)) return err;
    if (op == "host") {
        double port = 0, peers = 32;
        if (auto err = readNumber(ctx, opts, "port", 0, 65535, true, port, path)) return err;
        if (auto err = readNumber(ctx, opts, "peers", 1, 4000, true, peers, path)) return err;  // ENet counts them in 12 bits.
        JSValue own = JS_GetPropertyStr(ctx, opts, "address");
        const bool named = JS_IsString(own);
        if (named) out.own = jsReadString(ctx, own);
        else if (!JS_IsUndefined(own)) return JS_FreeValue(ctx, own), wrong(path + ".address", "expected an address of this computer, such as \"127.0.0.1\"");
        JS_FreeValue(ctx, own);
        out.port = std::uint16_t(port);
        out.peers = std::uint32_t(peers);
        return {};
    }
    if (op == "link") return {};
    if (auto err = readHeaders(ctx, opts, out, path)) return err;
    if (op == "socket") {
        JSValue protocols = JS_GetPropertyStr(ctx, opts, "protocol");
        if (const auto name = JS_IsString(protocols) ? jsReadString(ctx, protocols) : std::string{}; token(name)) out.headers.emplace_back("Sec-WebSocket-Protocol", name);
        JS_FreeValue(ctx, protocols);
        return {};
    }
    JSValue body = JS_GetPropertyStr(ctx, opts, "body"), method = JS_GetPropertyStr(ctx, opts, "method");
    const bool sends = !JS_IsUndefined(body);
    Status err;
    if (sends) err = readData(ctx, body, out, path + ".body");
    out.method = JS_IsUndefined(method) ? sends ? "POST" : "GET" : jsReadString(ctx, method);
    if (!err && !token(out.method)) err = wrong(path + ".method", "expected a method such as \"GET\", \"POST\" or \"PUT\"");
    JS_FreeValue(ctx, body);
    JS_FreeValue(ctx, method);
    return err;
}

JSValue jsNet(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto& inst = *static_cast<Instance*>(JS_GetContextOpaque(ctx));
    const auto op = jsReadString(ctx, argv[0]);
    if (!inst.stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "net", "outside step"});
    if (!inst.host->services.net) return throwError(ctx, Error{ErrorCode::Unsupported, "net", "the network is not enabled"});
    NetRequest request;
    if (op == "send" || op == "close") {
        std::int64_t id = 0, peer = 0;
        JS_ToInt64(ctx, &id, argv[1]);
        JS_ToInt64(ctx, &peer, argv[2]);
        request.id = std::uint64_t(id);
        request.peer = std::uint32_t(peer);
        request.kind = op == "send" ? Kind::Send : Kind::Close;
        request.target = inst.openLinks.at(request.id) ? Target::Link : Target::Web;
        if (op == "send") {
            if (auto err = readData(ctx, argv[3], request, "send")) return throwError(ctx, *err);
            double channel = 0;
            if (argc < 6 || !jsReadNumber(ctx, argv[5], channel) || channel < 0 || channel > 63 || channel != std::floor(channel))
                return throwError(ctx, Error{ErrorCode::OutOfRange, "send.channel", "expected a whole number from 0 to 63"});
            request.reliable = JS_ToBool(ctx, argv[4]);
            request.channel = std::uint8_t(channel);
        } else {
            double code = 0;
            if (!jsReadNumber(ctx, argv[3], code) || (code != 0 && code != 1000 && !(code >= 3000 && code <= 4999)))
                return throwError(ctx, Error{ErrorCode::OutOfRange, "close.code", "expected 1000 or a code of your own from 3000 to 4999"});
            request.code = std::uint32_t(code);
            const auto reason = jsReadString(ctx, argv[4]);
            if (reason.size() > 123) return throwError(ctx, Error{ErrorCode::OutOfRange, "close.reason", "WebSockets carry at most 123 bytes"});
            request.body.assign(reason.begin(), reason.end());
        }
        inst.host->services.net(std::move(request));
        return JS_UNDEFINED;
    }
    if (auto err = readOpening(ctx, op, argv[1], argv[2], request)) return throwError(ctx, *err);
    request.id = inst.host->nextRequest++;
    if (request.kind == Kind::Open) inst.openLinks.emplace(request.id, request.target == Target::Link);
    const auto id = request.id;
    inst.host->services.net(std::move(request));
    return JS_NewInt64(ctx, std::int64_t(id));
}
}  // namespace

void attachNetNatives(JSContext* ctx, JSValue native) { JS_SetPropertyStr(ctx, native, "net", JS_NewCFunction(ctx, jsNet, "net", 6)); }

void emitNetDts(std::ostream& out) {
    out << R"(
  /** What a server answered. A status such as 404 is an answer too; look at ok. */
  export interface HttpResponse {
    readonly status: number; readonly ok: boolean;
    /** Where it came from in the end, after redirections. */
    readonly url: string;
    /** Names are in lower case. */
    readonly headers: Readonly<Record<string, string>>;
    readonly bytes: Uint8Array; text(): string; json(): unknown;
  }
  /** unreachable: no way to it or nobody answers. timeout: nothing came for too long. insecure: it cannot prove that it is what it says. */
  export type HttpProblem = "unreachable" | "timeout" | "insecure" | "failed";
  export interface HttpOptions {
    /** POST with a body and GET without one, unless given. */
    method?: string; headers?: Record<string, string>; body?: string | ArrayBufferView | ArrayBuffer;
    /** Seconds without progress until it fails, 30 unless given. */
    timeout?: number;
  }
  export type NetData = string | ArrayBufferView | ArrayBuffer;
  export type NetMessage = string | Uint8Array;
  export interface SendOptions {
    /** true (the default) repeats a message until it arrives, in order. false sends it once: it may get lost, and one that is overtaken is left out. For what the next message replaces anyway, such as positions. */
    reliable?: boolean;
    /** 0 to 63. Messages of one channel wait for each other, those of different ones do not: send a large map in a channel of its own. */
    channel?: number;
  }
  /** Keep it and look at its state in every step. What was received stays until receive() takes it. */
  interface Connection<Received, Code extends string> {
    readonly state: "opening" | "open" | "closed";
    /** Why it is closed, unless either side closed it on purpose. */
    readonly error: { readonly code: Code; readonly message: string } | null;
    /** What came since the last call, in order. */
    receive(): Received[];
  }
  /** A WebSocket. refused: the server does not open one there. lost: the connection broke. */
  export interface Socket extends Connection<NetMessage, HttpProblem | "refused" | "lost"> {
    readonly url: string;
    readonly closed: { readonly code: number; readonly reason: string } | null;
    send(data: NetData): void;
    close(code?: number, reason?: string): void;
  }
  /** One connection to a host. full: it takes nobody else. lost: nothing was heard of it for the time of timeout. */
  export interface Link extends Connection<NetMessage, "unreachable" | "full" | "lost" | "failed"> {
    readonly address: string;
    /** Seconds for a message to go there and an answer to come back. */
    readonly ping: number;
    send(data: NetData, options?: SendOptions): void;
    /** After what was sent before. */
    close(): void;
  }
  /** Somebody who joined. The same person gets a new one after coming back. */
  export interface Peer {
    /** 1 for the first who joined, then counting up. */
    readonly id: number; readonly address: string; readonly connected: boolean; readonly ping: number;
    send(data: NetData, options?: SendOptions): void;
    close(): void;
  }
  export type HostEvent =
    | { readonly type: "joined"; readonly peer: Peer }
    | { readonly type: "message"; readonly peer: Peer; readonly data: NetMessage }
    | { readonly type: "left"; readonly peer: Peer; readonly reason: "closed" | "lost" };
  export interface Host extends Connection<HostEvent, "denied"> {
    readonly port: number;
    /** Those of this computer in its local network, to tell others. */
    readonly addresses: readonly string[];
    readonly peers: Peer[];
    /** To everyone. */
    send(data: NetData, options?: SendOptions): void;
    close(): void;
  }
  export interface Network {
    fetch(url: string, options?: HttpOptions): Pending<HttpResponse, HttpProblem>;
    socket(url: string, options?: { protocol?: string; headers?: Record<string, string>; timeout?: number }): Socket;
    /**
     * Lets others join over UDP, those in the same network at once; over the internet the router has to pass the port on. Port 0 takes a free one.
     * address is the one of this computer to listen at (all); at "127.0.0.1" only programs of this computer can join, as tests do.
     * peers is the most at a time (32). timeout is after how many seconds of silence somebody counts as lost (10). Messages are not encrypted.
     */
    host(options?: { port?: number; address?: string; peers?: number; timeout?: number }): Host;
    /** "192.168.1.5:7777" or "game.example.org:7777". */
    join(address: string, options?: { timeout?: number }): Link;
  }
)";
}
}  // namespace haniya::script
