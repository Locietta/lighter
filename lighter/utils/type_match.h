#pragma once

#include <concepts>

namespace lighter {

template <typename T, typename... Ts>
concept is_one_of = (std::same_as<T, Ts> || ...);

template <template <typename...> typename Template, typename T>
constexpr inline bool is_specialization_of = false;

template <template <typename...> typename Template, typename... Args>
constexpr inline bool is_specialization_of<Template, Template<Args...>> = true;

} // namespace lighter
