#pragma once

// Compatibility include for external clients and the architecture guard.
// All province identity data and RLE decoding now live in gpu_picking.hpp/cpp.
// This header contains no implementation and may be removed once callers
// have migrated to #include "gpu_picking.hpp".
#include "gpu_picking.hpp"
