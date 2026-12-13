#pragma once

#include <lighter/types.hpp>

namespace lighter {

struct SourceLocation {
    const char *file = "";
    const char *function = "";
    u32 line = 0;
    u32 column = 0;

    constexpr SourceLocation() noexcept = default;

    constexpr SourceLocation(const char *file, const char *function, u32 line, u32 column) noexcept
        : file(file), function(function), line(line), column(column) {}

    /// Converts from std::source_location (or any type exposing the same
    /// accessors) without including <source_location>.
    template <typename T>
        requires requires(const T &loc) {
            static_cast<const char *>(loc.file_name());
            static_cast<const char *>(loc.function_name());
            static_cast<u32>(loc.line());
            static_cast<u32>(loc.column());
        }
    constexpr SourceLocation(const T &loc) noexcept
        : file(loc.file_name()), function(loc.function_name()), line(static_cast<u32>(loc.line())), column(static_cast<u32>(loc.column())) {
    }

    static constexpr SourceLocation current(const char *file = __builtin_FILE(), const char *function = __builtin_FUNCTION(),
                                            u32 line = __builtin_LINE(), u32 column = __builtin_COLUMN()) noexcept {
        return {file, function, line, column};
    }

    constexpr const char *file_name() const noexcept { return file; }

    constexpr const char *function_name() const noexcept { return function; }
};

} // namespace lighter
