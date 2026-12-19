#pragma once

#include <atomic>
#include <cstddef>

namespace machlator::core {

// Memory the runtime backs when it is first touched (sparse placement heaps, graphics/metal heapmem): its addresses
// are reserved without access, and a SIGSEGV there (SEGV_ACCERR) goes to this hook first, from the runtime's crash
// handler on the faulting thread. true = the address is accessible now and the instruction runs again; false = not
// such memory, the fault goes on as a crash.
using MemoryFaultHook = bool (*)(void* addr);
inline std::atomic<MemoryFaultHook> g_memory_fault_hook{nullptr};

// The kernel does not fault on such memory when a system call writes into it (read() into a buffer there fails with
// EFAULT): the guest's read wrappers make the range accessible first.
using MemoryPrepareHook = void (*)(const void* addr, size_t len);
inline std::atomic<MemoryPrepareHook> g_memory_prepare_hook{nullptr};

inline void prepare_memory(const void* addr, size_t len) {
    if (auto h = g_memory_prepare_hook.load(std::memory_order_acquire); h && addr && len) h(addr, len);
}

}  // namespace machlator::core
