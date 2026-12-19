// Host stubs for the runtime's per-shader warning collector (core/logger.cpp is not part of the corpus tool): the
// translator calls air_warnings_begin()/air_warnings_take() around every lowering (metal_shaders.cpp), and the corpus
// check reads the warnings from the log instead.
#include <string>
#include <vector>

#include "core/logger.hpp"

namespace machlator {
void air_warnings_begin() {}
std::vector<std::string> air_warnings_take() { return {}; }
}  // namespace machlator
