// The action map, text entry, clipboard, language, displays and quitting, from input to replay.
#include <haniya/runtime/Session.hpp>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace haniya;
namespace fs = std::filesystem;
using script::InputState;

void check(bool cond, const std::string& msg) {
    if (!cond) throw std::runtime_error("ControlTests failed: " + msg);
}
template<class T> T ok(base::Result<T> r) {
    if (auto* e = std::get_if<base::Error>(&r)) throw std::runtime_error(e->path + ": " + e->message);
    return std::get<T>(std::move(r));
}
void write(const fs::path& p, std::string_view text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}
fs::path project(const fs::path& tmp, const std::string& actions, const std::string& code) {
    write(tmp / "project.haniya", R"({"format":2,"id":"77777777777777777777777777777777","name":"C","entry":"dist/main.js")" +
                                      (actions.empty() ? "" : ",\"actions\":" + actions) + "}");
    write(tmp / "dist/main.js", "import { defineSystem, Key } from '@haniya/engine';\n" + code);
    return tmp;
}

const char* kActions = R"({
  "walk": ["key:KeyD", { "input": "key:KeyA", "scale": -1 }, "pad:leftX", { "input": "touch:stickX", "area": [0, 0, 0.5, 1], "radius": 0.25 }],
  "jump": ["key:Space", "mouse:left", "pad:south", { "input": "touch:press", "area": [0.5, 0, 1, 1] }],
  "look": [{ "input": "mouse:x", "scale": 0.5 }, "wheel:y", { "input": "touch:x", "area": [0.5, 0, 1, 1] }],
  "fire": ["pad:rightTrigger", { "input": "pad:east", "gamepad": 1 }]
})";
const char* kWatch = R"(
defineSystem({ name: "watch", run(ctx) {
  for (const a of ["walk", "jump", "look", "fire"]) ctx.metric(a, ctx.action(a));
  ctx.metric("pressed", ctx.actionPressed("jump") ? 1 : 0);
  ctx.metric("released", ctx.actionReleased("jump") ? 1 : 0);
} });)";

struct Play {
    std::unique_ptr<runtime::Session> session;
    InputState in;
    explicit Play(const fs::path& dir, runtime::HostCallbacks callbacks = {}) : session(ok(runtime::Session::open(dir, 1, std::move(callbacks)))) {
        in.width = in.logicalWidth = 1000;
        in.height = in.logicalHeight = 500;
    }
    std::map<std::string, double> step() {
        session->setInput(in);
        ok(session->step());
        in.beginStep();
        return session->host().metrics();
    }
};
bool near(double a, double b) { return std::abs(a - b) < 1e-5; }

void testDevices(const fs::path& tmp) {
    Play p(project(tmp / "devices", kActions, kWatch));
    p.in.keysDown[7] = p.in.keysPressed[7] = 1;  // D
    check(p.step()["walk"] == 1, "a key");
    p.in.keysDown[4] = 1;  // A as well
    check(p.step()["walk"] == 0, "opposite keys cancel out");
    p.in.keysDown.fill(0);
    p.in.keysPressed[44] = 1;  // Space went down and up again within the step.
    auto m = p.step();
    check(m["jump"] == 1 && m["pressed"] == 1, "a short tap counts");
    m = p.step();
    check(m["jump"] == 0 && m["released"] == 1, "and is released in the next step");

    p.in.mouseDx = 30;
    p.in.wheelY = 2;
    check(near(p.step()["look"], 17), "movements are scaled and added up");
    check(p.step()["look"] == 0, "and end with the step");

    p.in.gamepads.resize(2);
    p.in.gamepads[0].connected = p.in.gamepads[1].connected = true;
    p.in.gamepads[0].axes = {0.1f, 0.05f, 0, 0, 0.1f, 1};
    m = p.step();
    check(m["walk"] == 0 && m["fire"] == 1, "a stick rests inside its dead zone");
    p.in.gamepads[1].axes[0] = -1;
    p.in.gamepads[0].axes[5] = 0;
    p.in.gamepads[0].down = 1u << 1;
    m = p.step();
    check(m["walk"] == -1 && m["fire"] == 0, "every gamepad counts unless a binding names one");
    p.in.gamepads[1].down = 1u << 1;
    check(p.step()["fire"] == 1, "gamepad 1");
    p.in.gamepads.clear();

    using Phase = script::TouchState::Phase;
    p.in.touches = {{1, 200, 200, 0, 0, 1, Phase::Began}, {2, 800, 200, 0, 0, 1, Phase::Began}};
    m = p.step();
    check(m["walk"] == 0 && m["jump"] == 1, "two fingers on two halves");
    p.in.touches[0].x = 200 + 0.25f * 500;  // A full deflection, across the middle does not matter.
    p.in.touches[1].dx = 5;
    m = p.step();
    check(near(m["walk"], 1) && m["look"] == 5, "a stick under the left thumb, looking with the right one");
    p.in.clearOnFocusLost();
    m = p.step();
    check(m["walk"] == 0 && m["jump"] == 0, "losing focus lets go of everything");
}

const char* kRebind = R"(
let shown = "";
defineSystem({ name: "menu", run(ctx) {
  const i = ctx.input;
  if (i.keyPressed("F1")) shown = "wait";
  else if (shown === "wait" && i.lastInput) { ctx.rebind("jump", [i.lastInput]); shown = ""; }
  if (i.keyPressed(Key.F2)) ctx.rebind("jump", null);
  ctx.metric("jump", ctx.action("jump"));
  const b = ctx.actionBindings("jump");
  ctx.metric("count", b.length);
  ctx.metric("mine", JSON.stringify(b) === '["key:KeyE"]' ? 1 : JSON.stringify(b) === '[{"input":"pad:leftY","scale":-1}]' ? 2 : 0);
} });)";

void testRebind(const fs::path& tmp) {
    const auto dir = project(tmp / "rebind", kActions, kRebind);
    std::string stored;
    runtime::HostCallbacks callbacks;
    callbacks.saveBindings = [&](const std::string& json) -> world::Status { stored = json; return {}; };
    {
        Play p(dir, callbacks);
        p.in.keysPressed[58] = 1;
        p.step();
        p.in.keysPressed[8] = p.in.keysDown[8] = 1;  // E
        p.step();
        auto m = p.step();
        check(m["mine"] == 1 && m["jump"] == 1, "the new key works from the next step on");
        p.in.keysDown[8] = 0;
        p.in.keysDown[44] = 1;
        check(p.step()["jump"] == 0, "the old one does not");
        check(stored == R"({"jump":["key:KeyE"]})", "only the change is stored: " + stored);
    }
    // The next start has it at once, and so does a replay of that game, whatever is stored by then.
    std::vector<std::string> warnings;
    callbacks.savedBindings = stored;
    callbacks.warn = [&](const std::string& w) { warnings.push_back(w); };
    {
        Play p(dir, callbacks);
        check(!p.session->recordStart(1), "record");
        p.in.keysDown[8] = 1;
        auto m = p.step();
        check(m["mine"] == 1 && m["jump"] == 1, "kept for the next start");
        p.in.keysPressed[58] = 1;
        p.step();
        p.in.gamepads.resize(1);
        p.in.gamepads[0].connected = true;
        p.in.gamepads[0].axes[1] = -0.9f;
        p.step();
        check(p.step()["mine"] == 2, "half of a stick");
        const auto recording = ok(p.session->recordFinish());
        const auto report = ok(p.session->verifyReplay(ok(world::decode(world::encode(recording)))));
        check(report.matches() && report.compared == 4, "replay with rebinding");
        p.in.keysPressed[59] = 1;
        p.step();
        check(p.step()["count"] == 4 && stored == "{}", "back to the project's own");
    }
    // Stored by an older version of the game, or damaged.
    callbacks.savedBindings = R"({"jump":["key:KeyE"],"swim":["key:KeyQ"]})";
    { Play p(dir, callbacks); check(p.step()["mine"] == 1 && warnings.size() == 1 && warnings[0].find("swim") != std::string::npos, "what still fits is used"); }
    callbacks.savedBindings = R"({"jump":["key:)";
    { Play p(dir, callbacks); check(p.step()["count"] == 4 && warnings.size() == 2, "damaged settings do not stop the game"); }
}

// A full disk or a read-only folder: the game goes on with the new keys, and both the log and the script hear of it.
void testUnsaved(const fs::path& tmp) {
    const auto dir = project(tmp / "unsaved", kActions, R"(
defineSystem({ name: "menu", run(ctx) {
  if (ctx.input.keyPressed("F1")) ctx.rebind("jump", ["key:KeyE"]);
  if (ctx.input.keyPressed("F2")) ctx.rebind("jump", ["key:Q"]);
  const why = ctx.input.bindingsError;
  ctx.metric("jump", ctx.action("jump"));
  ctx.metric("unsaved", why === null ? 0 : why === "D:/控制/controls.json: no space left" ? 1 : -1);
} });)");
    bool full = true;
    std::string stored;
    std::vector<std::string> warnings;
    runtime::HostCallbacks callbacks;
    callbacks.saveBindings = [&](const std::string& json) -> world::Status {
        if (full) return base::Error{base::ErrorCode::Unknown, "D:/控制/controls.json", "no space left"};
        stored = json;
        return {};
    };
    callbacks.warn = [&](const std::string& w) { warnings.push_back(w); };
    Play p(dir, callbacks);
    check(!p.session->recordStart(1), "record");
    p.in.keysPressed[58] = 1;  // F1
    check(p.step()["unsaved"] == 0, "not known before it is tried");
    check(warnings.size() == 1 && warnings[0].find("D:/控制/controls.json: no space left") != std::string::npos, "a warning says where and why");
    p.in.keysDown[8] = 1;  // E
    auto m = p.step();
    check(m["jump"] == 1 && m["unsaved"] == 1, "the new key works and the script knows that it is not stored");
    check(p.step()["unsaved"] == 1, "for as long as it is not");
    full = false;
    p.in.keysPressed[58] = 1;
    p.step();
    m = p.step();
    check(m["jump"] == 1 && m["unsaved"] == 0 && stored == R"({"jump":["key:KeyE"]})" && warnings.size() == 1, "the next change stores all of them");
    const auto recording = ok(p.session->recordFinish());
    const auto report = ok(p.session->verifyReplay(ok(world::decode(world::encode(recording)))));
    check(report.matches() && report.compared == 5, "a replay is told the same");
    full = true;
    p.in.keysPressed[59] = 1;  // F2
    p.session->setInput(p.in);
    auto wrong = p.session->step();
    const auto* e = std::get_if<base::Error>(&wrong);
    check(e && (e->path + e->message).find("rebind.jump[0]") != std::string::npos && warnings.size() == 1, "a mistake of the script is still an error");
}

void testRefusals(const fs::path& tmp) {
    const auto refused = [&](const std::string& actions, const std::string& says) {
        auto r = runtime::loadProject(project(tmp / "bad", actions, ""));
        const auto* e = std::get_if<base::Error>(&r);
        check(e && (e->path + ": " + e->message).find(says) != std::string::npos, actions + " should say " + says + (e ? ", not " + e->path + ": " + e->message : ""));
    };
    refused(R"({"a":["key:W"]})", "actions.a.key:W: unknown key");
    refused(R"({"a":["pad:start2"]})", "a gamepad has leftX");
    refused(R"({"a":"key:KeyW"})", "actions.a: expected a name and a list");
    refused(R"({"a":[{"input":"key:KeyW","dead":1}]})", "actions.a.dead: unknown field");
    refused(R"({"a":[{"input":"pad:leftX","deadZone":1}]})", "deadZone: must be at least 0");
    refused(R"({"a":[{"input":"pad:leftX","scale":"x"}]})", "type must be number");
    const auto fails = [&](const std::string& call, const std::string& says) {
        Play p(project(tmp / "calls", kActions, "defineSystem({ name: 's', run(ctx) { " + call + " } });"));
        auto r = p.session->step();
        const auto* e = std::get_if<base::Error>(&r);
        check(e && (e->path + ": " + e->message).find(says) != std::string::npos, call + " should say " + says + (e ? ", not " + e->path + ": " + e->message : ""));
    };
    fails("ctx.rebind('jmp', []);", "no such action; \"actions\" in project.haniya has fire, jump, look, walk");
    fails("ctx.rebind('jump', ['key:Q']);", "rebind.jump[0]");
    fails("ctx.actionBindings('x');", "no such action");
    fails("ctx.input.keyDown('Up');", "unknown key 'Up'");
    fails("ctx.setTextInput();", "expected { x, y, width, height }");
}

void testText(const fs::path& tmp) {
    const auto dir = project(tmp / "text", "", R"(
let text = "";
defineSystem({ name: "field", run(ctx) {
  const i = ctx.input;
  if (ctx.tick === 0n) { ctx.setTextInput({ x: 10, y: 20, width: 300, height: 24, cursor: 5 }); ctx.requestClipboard(); }
  text += i.text;
  ctx.metric("length", text.length);
  if (i.composition) ctx.metric("composing", i.composition.text === "ni hao" ? i.composition.cursor + i.composition.length * 10 : -1);
  else ctx.metric("composing", 0);
  if (i.clipboard !== null) text += i.clipboard;
  ctx.metric("chinese", i.language === "zh-CN" && i.displays.length === 2 && i.displays[1].current && i.displays[1].refreshRate === 144 ? 1 : 0);
  if (text === "剪贴板你好") { ctx.setClipboard(text); ctx.setTextInput(null); ctx.quit(); }
} });)");
    std::vector<script::WindowRequest> asked;
    runtime::HostCallbacks callbacks;
    callbacks.setWindow = [&](const script::WindowRequest& r) -> world::Status { asked.push_back(r); return {}; };
    Play p(dir, callbacks);
    p.in.system.language = "zh-CN";
    p.in.system.displays = {{"Main", 0, 0, 2560, 1440, 60, 1.5f}, {"副屏", -1920, 0, 1920, 1080, 144, 1}};
    p.in.system.display = 1;
    check(!p.session->recordStart(1), "record");
    check(p.step()["chinese"] == 1, "language and displays");
    check(asked.size() == 2 && asked[0].textInput && *asked[0].textInput == script::TextArea{10, 20, 300, 24, 5} && asked[1].requestClipboard, "asks for text and the clipboard");
    p.in.textInput = true;
    p.in.clipboard = "剪贴板";
    p.in.composition = script::Composition{"ni hao", 2, 3};
    check(p.step()["composing"] == 32, "composition");
    check(!p.in.clipboard, "the answer lasts one step");
    p.in.composition.reset();
    p.in.text = "你好";
    check(p.step()["length"] == 5, "finished text");
    check(asked.size() == 5 && asked[2].clipboard == "剪贴板你好" && asked[3].textInput && !*asked[3].textInput && asked[4].quit, "copies, ends text entry and quits");
    const auto recording = ok(p.session->recordFinish());
    std::size_t system = 0;
    for (const auto& c : recording.changes) system += c.binding.name == "system";
    check(system == 1, "languages and displays are recorded once");
    const auto report = ok(p.session->verifyReplay(ok(world::decode(world::encode(recording)))));
    check(report.matches() && report.compared == 3, "replay with text");
}
}  // namespace

int main() {
    const auto tmp = fs::temp_directory_path() / "haniya_control_tests";
    try {
        fs::remove_all(tmp);
        testDevices(tmp);
        testRebind(tmp);
        testUnsaved(tmp);
        testRefusals(tmp);
        testText(tmp);
        fs::remove_all(tmp);
        std::cout << "ControlTests: all passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
