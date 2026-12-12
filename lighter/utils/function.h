#pragma once

#if defined(LIGHTER_USE_LOIA)
import loia.core;
import loia.mem;
#else
#include <functional>
#endif

namespace lighter {

#if defined(LIGHTER_USE_LOIA)
using loia::FnRef;
using loia::UniqueFn;
#else
template <typename Signature>
using FnRef = std::function_ref<Signature>;

template <typename Signature>
using UniqueFn = std::move_only_function<Signature>;
#endif

} // namespace lighter
