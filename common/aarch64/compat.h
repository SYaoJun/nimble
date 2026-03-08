/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

// Provides software emulation of x86 BMI2 intrinsics on aarch64.

#pragma once

#include <cstdint>

#ifdef __aarch64__

/// Software emulation of x86 _pext_u64 (parallel bit extract).
/// Extracts bits from `value` at positions where `mask` has a 1-bit,
/// and packs them into the low bits of the result.
inline uint64_t _pext_u64(uint64_t value, uint64_t mask) {
  uint64_t result = 0;
  uint64_t resultBit = 1;
  while (mask != 0) {
    if (value & (mask & -mask)) {
      result |= resultBit;
    }
    resultBit <<= 1;
    mask &= mask - 1;
  }
  return result;
}

#endif // __aarch64__
