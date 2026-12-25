#pragma once
// Private to haniya_runtime.
#include <haniya/base/Result.hpp>
#include <haniya/script/Types.hpp>
#include <deque>
#include <span>
#include <string>
#include <string_view>

namespace haniya::runtime {
std::string encodeInputState(const script::InputState& in);
base::Result<script::InputState> decodeInputState(std::string_view text);  // Without InputState::system.
std::string encodeSystemInfo(const script::SystemInfo& in);
base::Result<script::SystemInfo> decodeSystemInfo(std::string_view text);
std::string encodeArrivals(std::span<const script::Arrival> arrivals);
base::Result<std::vector<script::Arrival>> decodeArrivals(std::string_view text);
std::string encodeClock(const std::deque<double>& said);
bool decodeClock(std::string_view text, std::deque<double>& said);  // Appends.
}
