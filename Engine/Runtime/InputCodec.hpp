#pragma once
// Private to haniya_runtime.
#include <haniya/base/Result.hpp>
#include <haniya/script/Types.hpp>
#include <string>
#include <string_view>

namespace haniya::runtime {
std::string encodeInputState(const script::InputState& in);
base::Result<script::InputState> decodeInputState(std::string_view text);
}
