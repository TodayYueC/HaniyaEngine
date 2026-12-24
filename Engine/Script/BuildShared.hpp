#pragma once
// What all modules of a project share: globals, built-in prototypes and what @haniya/engine exports.
#include "Internal.hpp"
#include <unordered_map>

namespace haniya::script {
// Remembers every object that can be reached from there before a module runs, and finds what differs later,
// whatever way it was changed.
class SharedObjects {
public:
    explicit SharedObjects(JSContext* ctx) : ctx_(ctx) {}
    ~SharedObjects();
    SharedObjects(const SharedObjects&) = delete;
    SharedObjects& operator=(const SharedObjects&) = delete;

    Status remember(Instance& inst);  // Loads the engine module.
    struct Change {
        enum class Kind { Added, Changed, Removed, Prototype, Closed } kind;
        std::string name;                   // "Math.extra", "Array.prototype[Symbol.iterator]"
        std::string key;                    // Of an added property.
        const JSPropertyDescriptor* now{};  // Of an added or changed one.
        JSValueConst prototype = JS_UNDEFINED;
    };
    const std::string* name(JSValueConst value) const;  // Null for what is not among them.
    void changes(const std::function<void(const Change&)>& each) const;

private:
    struct Property {
        JSAtom key;
        JSPropertyDescriptor was;
    };
    struct Object {
        JSValue value, prototype;
        bool extensible;
        std::string name;
        std::vector<Property> properties;
    };
    void add(JSValueConst value, const std::string& name);
    void walk();
    bool same(JSValueConst a, JSValueConst b) const;
    std::string nameOf(const std::string& object, JSAtom key) const;

    JSContext* ctx_;
    std::vector<Object> objects_;
    std::unordered_map<const void*, std::size_t> index_;
};
}
