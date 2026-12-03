#pragma once
#include <gyldan/store/types.h>

namespace gyldan::store {
// The checking policy that storage templates select when their caller names none. This
// configuration header is the checked default used in Debug builds. Release builds
// (non-Debug configs) and GYLDAN_TEST_UNCHECKED builds put cmake/unchecked first on the
// include path via CMakeLists.txt / GyldanStoreChecking.cmake, selecting Checking::unchecked.
inline constexpr Checking default_check = Checking::checked;
} // namespace gyldan::store
