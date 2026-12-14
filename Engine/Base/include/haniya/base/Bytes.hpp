#pragma once
#include <cstddef>
#include <span>
#include <haniya/base/Result.hpp>

namespace haniya::base {
using Bytes = std::span<const std::byte>;

[[nodiscard]] inline Result<Bytes> slice(Bytes source, std::size_t offset,
                                        std::size_t length, std::string path) {
    if (offset > source.size() || length > source.size()-offset)
        return Error{ErrorCode::OutOfRange,path,"slice exceeds source"};
    return source.subspan(offset,length);
}
}
