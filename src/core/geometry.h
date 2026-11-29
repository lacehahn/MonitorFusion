#pragma once

#include <cstdint>
#include <optional>

namespace fusion {

struct Rect {
    std::int32_t left{};
    std::int32_t top{};
    std::int32_t right{};
    std::int32_t bottom{};

    [[nodiscard]] bool valid() const noexcept;
    [[nodiscard]] std::int64_t width() const noexcept;
    [[nodiscard]] std::int64_t height() const noexcept;
    [[nodiscard]] std::int64_t area() const noexcept;
    [[nodiscard]] bool contains(Rect other) const noexcept;
    [[nodiscard]] bool operator==(const Rect&) const noexcept = default;
};

enum class MergeFailure {
    None,
    InvalidRectangle,
    NotCompleteSharedEdge,
};

struct MergeResult {
    std::optional<Rect> bounds;
    MergeFailure failure{MergeFailure::None};
};

[[nodiscard]] bool canMerge(const Rect& a, const Rect& b) noexcept;
[[nodiscard]] MergeResult mergeRectangles(const Rect& a, const Rect& b) noexcept;
[[nodiscard]] Rect enclosing(const Rect& a, const Rect& b) noexcept;

} // namespace fusion
