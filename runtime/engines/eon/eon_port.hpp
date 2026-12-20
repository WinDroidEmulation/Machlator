#pragma once

#include <cstdint>

namespace machlator::engines::eon {

// Where address 0 of the Windows program's 4 GiB is in this process: its 32-bit pointer p is guest_base() + p. Right
// from the moment the program is mapped.
uint64_t guest_base();

}  // namespace machlator::engines::eon
