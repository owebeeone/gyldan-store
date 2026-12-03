#pragma once
#include <gyldan/store/types.h>

namespace gyldan::store {
// Unchecked replacement for include/gyldan/store/default_check.h, placed ahead of
// include/ on gyldan::store for non-Debug configs and GYLDAN_TEST_UNCHECKED builds.
inline constexpr Checking default_check = Checking::unchecked;
} // namespace gyldan::store
