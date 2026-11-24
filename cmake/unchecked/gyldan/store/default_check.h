#pragma once
#include <gyldan/store/types.h>

namespace gyldan::store {
// Test-only replacement for include/gyldan/store/default_check.h, selected by
// GyldanStoreChecking.cmake. Production builds never see this header.
inline constexpr Checking default_check = Checking::unchecked;
} // namespace gyldan::store
