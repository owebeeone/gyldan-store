#pragma once
#include <gyldan/store/types.h>

namespace gyldan::store {
#if defined(GYLDAN_STORE_TEST_FORCE_UNCHECKED)
inline constexpr Checking default_check = Checking::unchecked;
#else
inline constexpr Checking default_check = Checking::checked;
#endif
} // namespace gyldan::store
