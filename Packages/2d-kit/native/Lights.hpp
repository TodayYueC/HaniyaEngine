#pragma once
// What lights reach: for each its place in a table, and the lines that end its light, from maps and from entities.
#include "Kit.hpp"

namespace kit {
class Lights {
public:
    explicit Lights(Kit& kit);
    void shape(const std::string& name, std::span<const float> points);
    void gather(const HaniyaSystemCtx* ctx);
    void forget() { lamps_.forget(), blocks_.forget(); }

    // As the shader reads them: 16 numbers for each light, 8 for each line.
    std::vector<float> lights, lines;
    // From the script: left, bottom, right and top of what cameras see. Lights beside it are left out.
    float seen[4]{0, 0, 0, 0};
    std::size_t blocks = 0;
    double milliseconds = 0;

private:
    Kit& kit_;
    Table lamps_, blocks_;
    ByName<std::vector<V2>> shapes_;
};
}
