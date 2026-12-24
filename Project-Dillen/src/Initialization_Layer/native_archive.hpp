#pragma once

#include "archive.hpp"

namespace dillen::parser {
struct NativeSourceDocument;
}

namespace dillen::authoring {
struct NativeAssemblySelection;
}

namespace dillen::initialization {

void Transfer(Archive& archive, parser::NativeSourceDocument& value);
void Transfer(Archive& archive, authoring::NativeAssemblySelection& value);

}
