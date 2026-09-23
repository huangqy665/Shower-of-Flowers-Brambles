#pragma once

#include "source_diagnostic.hpp"

namespace dillen::parser {

using DiagnosticSeverity = source::SourceDiagnosticSeverity;
using Diagnostic = source::SourceDiagnostic;
using DiagnosticBag = source::SourceDiagnosticBag;

inline std::string FormatDiagnostic(
    const Diagnostic& diagnostic,
    std::string_view virtualPath = {}
)
{
    return source::FormatSourceDiagnostic(diagnostic, virtualPath);
}

}
