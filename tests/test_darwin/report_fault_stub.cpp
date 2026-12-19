// Host stub for the runtime's crash report (game/game_runner.cpp is not part of the darwin / objc device tests):
// darwin_signals.cpp calls game::report_fault for a fatal signal a guest handler did not settle (MACHLATOR_TRACE_SIGNALS
// only). The tests never turn that on; the stub only keeps them linking.
#include "../../runtime/game/game_runner.hpp"

namespace machlator::game {
void report_fault(int /*sig*/, void* /*info_raw*/, void* /*uctx_raw*/, const char* /*follow_up*/) {}
}  // namespace machlator::game
