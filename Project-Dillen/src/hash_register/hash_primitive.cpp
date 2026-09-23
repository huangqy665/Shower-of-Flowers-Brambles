#include "hash_primitive.hpp"

// Everything here is constexpr in the header, on purpose: an identity that a
// caller can fold at compile time is one the optimiser cannot get wrong at
// run time, and the whole surface is small enough to stay that way.
//
// This translation unit exists so the module is a library rather than a
// header drop -- a target CMake can name, the architecture guard can bound,
// and a link list can show. A header-only module would be reachable by
// anything that added an include directory, which is exactly the property
// this module is meant to remove.
namespace dillen::hash_register {

static_assert(
    HashSymbol("", "") != 0,
    "the zero guard has to survive the empty symbol"
);
static_assert(
    HashSymbol("a:", "b") != HashSymbol("b:", "a"),
    "the domain and the text must not be interchangeable"
);
static_assert(
    MixUnsigned(kFnvOffset, 1) != MixUnsigned(kFnvOffset, 256),
    "the fixed eight-byte width has to keep narrow values apart"
);

}
