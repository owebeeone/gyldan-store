#pragma once
#include <gyldan/testing/allocation.h>
void begin_allocation_probe() noexcept;
gyldan::testing::AttemptCount end_allocation_probe() noexcept;
