#pragma once
#include <cstdint>

namespace dcore {

// Tiempo absoluto del motor: microsegundos en int64. Sin floats → sin deriva.
using TimeUs = int64_t;

constexpr TimeUs kSecondUs = 1'000'000;

} // namespace dcore
