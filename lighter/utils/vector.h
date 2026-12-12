#pragma once

#if defined(LIGHTER_USE_LOIA)
import loia.containers.seq;

namespace lighter {

template <typename T>
using vector = loia::Vec<T>;

} // namespace lighter
#else
#include <lighter/utils/small_vector.h>
#endif
