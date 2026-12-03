#pragma once
#include <gyldan/store/types.h>

namespace gyldan::store {
// The checking policy that storage templates select when their caller names none. This
// configuration header is the only place the default is chosen. A test build configured
// with GYLDAN_TEST_UNCHECKED puts cmake/unchecked first on its test targets' include path,
// which replaces this header with one that selects Checking::unchecked.
inline constexpr Checking default_check = Checking::checked;
} // namespace gyldan::store
