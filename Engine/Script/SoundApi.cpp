// ctx.playSound and everything that changes a sound afterwards.
#include "Internal.hpp"
#include <cmath>
#include <cstring>

namespace haniya::script {
namespace {
Status inRange(float v, float low, float high, std::string_view path) {
    if (v >= low && v <= high) return {};
    char text[64];
    if (std::isinf(high)) std::snprintf(text, sizeof text, "must be at least %g", double(low));
    else std::snprintf(text, sizeof text, "must be within %g..%g", double(low), double(high));
    return Error{ErrorCode::OutOfRange, std::string(path), text};
}
constexpr float unlimited = INFINITY;
constexpr float slowest = 1.0f / 1024;  // A rate of 0 would never end; pauseSound is the way to hold a sound.

Instance* soundInstance(JSContext* ctx, const char* op, bool playing = false) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->stepCtx) {
        throwError(ctx, Error{ErrorCode::Locked, op, "outside step"});
        return nullptr;
    }
    if (!(playing ? bool(inst->host->services.playSound) : bool(inst->host->services.controlSound))) {
        throwError(ctx, Error{ErrorCode::Unsupported, op, "audio service is not enabled"});
        return nullptr;
    }
    return inst;
}

JSValue jsPlaySound(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = soundInstance(ctx, "playSound", true);
    if (!inst) return JS_EXCEPTION;
    SoundPlay play;
    if (argc) play.cue = assetKeyOf(ctx, argv[0]);
    if (play.cue.empty())
        return throwError(ctx, Error{ErrorCode::InvalidValue, "playSound", "expected a sound name or what asset.sound returned"});
    if (auto err = notWaiting(*inst, play.cue)) return throwError(ctx, *err);
    if (argc > 1 && !JS_IsUndefined(argv[1])) {
        const auto o = argv[1];
        if (!JS_IsObject(o)) return throwError(ctx, Error{ErrorCode::InvalidValue, "playSound.opts", "expected options object"});
        Status e;
        if (!e) e = jsOptFloat(ctx, o, "gain", play.gain, "playSound.gain");
        if (!e) e = jsOptFloat(ctx, o, "pan", play.pan, "playSound.pan");
        if (!e) e = jsOptFloat(ctx, o, "rate", play.rate, "playSound.rate");
        if (!e) e = jsOptBool(ctx, o, "loop", play.loop, "playSound.loop");
        if (!e) e = jsOptString(ctx, o, "bus", play.bus, "playSound.bus");
        if (!e) e = jsOptInt32(ctx, o, "priority", play.priority, "playSound.priority");
        if (!e) e = jsOptFloat(ctx, o, "fadeIn", play.fadeIn, "playSound.fadeIn");
        if (!e) e = jsOptFloat(ctx, o, "startAt", play.startAt, "playSound.startAt");
        if (!e) e = inRange(play.gain, 0, unlimited, "playSound.gain");
        if (!e) e = inRange(play.pan, -1, 1, "playSound.pan");
        if (!e) e = inRange(play.rate, slowest, unlimited, "playSound.rate");
        if (!e) e = inRange(play.fadeIn, 0, unlimited, "playSound.fadeIn");
        if (!e) e = inRange(play.startAt, 0, unlimited, "playSound.startAt");
        if (e) return throwError(ctx, *e);
    }
    play.id = inst->host->nextSound++;
    if (auto err = inst->host->services.playSound(play)) return throwError(ctx, *err);
    return JS_NewBigUint64(ctx, play.id);
}

// stopSound, pauseSound, resumeSound and setSound share the handle argument.
JSValue jsControlSound(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic) {
    const auto kind = static_cast<SoundControl::Kind>(magic);
    const char* op = kind == SoundControl::Kind::Stop ? "stopSound" : kind == SoundControl::Kind::Pause ? "pauseSound"
                   : kind == SoundControl::Kind::Resume ? "resumeSound" : "setSound";
    auto* inst = soundInstance(ctx, op);
    if (!inst) return JS_EXCEPTION;
    if (argc < 1) return throwError(ctx, Error{ErrorCode::InvalidValue, op, "expected a SoundHandle"});
    auto id = unpackSeed64(ctx, argv[0], op);
    if (auto* err = std::get_if<Error>(&id)) return throwError(ctx, *err);
    SoundControl control;
    control.kind = kind;
    control.id = std::get<std::uint64_t>(id);
    if (!control.id || control.id >= inst->host->nextSound)
        return throwError(ctx, Error{ErrorCode::StaleHandle, op, "not a handle returned by playSound"});
    const bool options = argc > 1 && !JS_IsUndefined(argv[1]);
    if (options && !JS_IsObject(argv[1])) return throwError(ctx, Error{ErrorCode::InvalidValue, op, "expected options object"});
    if (kind == SoundControl::Kind::Set && !options)
        return throwError(ctx, Error{ErrorCode::InvalidValue, op, "expected { gain, pan, rate, loop, fade }"});
    if (options) {
        const auto o = argv[1];
        const std::string path = op;
        Status e;
        if (kind == SoundControl::Kind::Stop) e = jsOptFloat(ctx, o, "fadeOut", control.fade, path + ".fadeOut");
        if (kind == SoundControl::Kind::Set) {
            if (!e) e = jsOptional<float>(ctx, o, "gain", control.gain, path + ".gain", jsOptFloat);
            if (!e) e = jsOptional<float>(ctx, o, "pan", control.pan, path + ".pan", jsOptFloat);
            if (!e) e = jsOptional<float>(ctx, o, "rate", control.rate, path + ".rate", jsOptFloat);
            if (!e) e = jsOptional<bool>(ctx, o, "loop", control.loop, path + ".loop", jsOptBool);
            if (!e) e = jsOptFloat(ctx, o, "fade", control.fade, path + ".fade");
        }
        if (!e && control.gain) e = inRange(*control.gain, 0, unlimited, path + ".gain");
        if (!e && control.pan) e = inRange(*control.pan, -1, 1, path + ".pan");
        if (!e && control.rate) e = inRange(*control.rate, slowest, unlimited, path + ".rate");
        if (!e) e = inRange(control.fade, 0, unlimited, path + (kind == SoundControl::Kind::Stop ? ".fadeOut" : ".fade"));
        if (e) return throwError(ctx, *e);
    }
    if (auto err = inst->host->services.controlSound(control)) return throwError(ctx, *err);
    return JS_UNDEFINED;
}

JSValue jsSetBus(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = soundInstance(ctx, "setBus");
    if (!inst) return JS_EXCEPTION;
    if (argc < 2 || !JS_IsString(argv[0]) || !JS_IsObject(argv[1]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "setBus", "expected (bus, { gain, paused, fade })"});
    SoundControl control;
    control.kind = SoundControl::Kind::Bus;
    control.bus = jsReadString(ctx, argv[0]);
    auto e = jsOptional<float>(ctx, argv[1], "gain", control.gain, "setBus.gain", jsOptFloat);
    if (!e) e = jsOptional<bool>(ctx, argv[1], "paused", control.paused, "setBus.paused", jsOptBool);
    if (!e) e = jsOptFloat(ctx, argv[1], "fade", control.fade, "setBus.fade");
    if (!e && control.gain) e = inRange(*control.gain, 0, unlimited, "setBus.gain");
    if (!e) e = inRange(control.fade, 0, unlimited, "setBus.fade");
    if (!e && control.bus.empty()) e = Error{ErrorCode::InvalidValue, "setBus", "bus name is empty; the main bus is \"master\""};
    if (!e) e = inst->host->services.controlSound(control);
    return e ? throwError(ctx, *e) : JS_UNDEFINED;
}

// native.sound(kind, id, samples, rate, channels) for Lib/Sound.js. Gives the id.
JSValue jsFeedSound(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    static constexpr std::string_view kinds[]{"make", "open", "write", "end", "release"};
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    const auto name = jsReadString(ctx, argv[0]);
    if (!inst->stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "sound", "outside step"});
    SoundFeed feed;
    feed.kind = SoundFeed::Kind(std::find(std::begin(kinds), std::end(kinds), name) - std::begin(kinds));
    std::int64_t id = 0;
    JS_ToInt64(ctx, &id, argv[1]);
    feed.id = std::uint64_t(id);
    if (feed.kind == SoundFeed::Kind::Make || feed.kind == SoundFeed::Kind::Open) {
        double rate = 0, channels = 0;
        if (!jsReadNumber(ctx, argv[3], rate) || rate < 1 || rate > UINT32_MAX || rate != std::floor(rate))
            return throwError(ctx, Error{ErrorCode::OutOfRange, "sound.rate", "expected samples per second, such as 48000"});
        if (!jsReadNumber(ctx, argv[4], channels) || (channels != 1 && channels != 2))
            return throwError(ctx, Error{ErrorCode::OutOfRange, "sound.channels", "expected 1, or 2 for left and right"});
        feed.rate = std::uint32_t(rate);
        feed.channels = std::uint32_t(channels);
        feed.id = inst->host->nextRequest++;
        inst->madeSounds.insert(feed.id);
    }
    if (feed.kind == SoundFeed::Kind::Make || feed.kind == SoundFeed::Kind::Write) {
        std::vector<std::uint8_t> bytes;
        if (argc < 3 || JS_GetTypedArrayType(argv[2]) != JS_TYPED_ARRAY_FLOAT32 || !jsReadByteView(ctx, argv[2], bytes))
            return throwError(ctx, Error{ErrorCode::InvalidValue, "sound.samples", "expected a Float32Array of numbers between -1 and 1"});
        feed.samples.resize(bytes.size() / sizeof(float));
        if (!bytes.empty()) std::memcpy(feed.samples.data(), bytes.data(), bytes.size());
        for (std::size_t i = 0; i < feed.samples.size(); ++i)
            if (!std::isfinite(feed.samples[i])) return throwError(ctx, Error{ErrorCode::InvalidValue, "sound.samples[" + std::to_string(i) + "]", "is not a finite number"});
        if (feed.kind == SoundFeed::Kind::Make && (feed.samples.empty() || feed.samples.size() % feed.channels))
            return throwError(ctx, Error{ErrorCode::InvalidValue, "sound.samples", "expected one number for each channel of every moment, in turn"});
    }
    if (feed.kind == SoundFeed::Kind::Release && !inst->madeSounds.erase(feed.id)) return JS_UNDEFINED;
    id = std::int64_t(feed.id);
    if (const auto& give = inst->host->services.feedSound) give(std::move(feed));
    return JS_NewInt64(ctx, id);
}

}  // namespace

void attachSoundNatives(JSContext* ctx, JSValue native) { JS_SetPropertyStr(ctx, native, "sound", JS_NewCFunction(ctx, jsFeedSound, "sound", 5)); }

void attachSound(JSContext* ctx, JSValue obj) {
    const auto put = [&](const char* name, SoundControl::Kind kind) {
        JS_SetPropertyStr(ctx, obj, name, JS_NewCFunctionMagic(ctx, jsControlSound, name, 2, JS_CFUNC_generic_magic, int(kind)));
    };
    JS_SetPropertyStr(ctx, obj, "playSound", JS_NewCFunction(ctx, jsPlaySound, "playSound", 2));
    put("stopSound", SoundControl::Kind::Stop);
    put("pauseSound", SoundControl::Kind::Pause);
    put("resumeSound", SoundControl::Kind::Resume);
    put("setSound", SoundControl::Kind::Set);
    JS_SetPropertyStr(ctx, obj, "setBus", JS_NewCFunction(ctx, jsSetBus, "setBus", 2));
}

}  // namespace haniya::script
