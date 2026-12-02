#include "source_diagnostic.hpp"

#include <sstream>
#include <utility>

namespace dillen::source {

void SourceDiagnosticBag::Report(
    SourceDiagnosticSeverity severity,
    std::string code,
    std::string message,
    SourceSpan span
)
{
    if (severity == SourceDiagnosticSeverity::Error
        || severity == SourceDiagnosticSeverity::Fatal)
    {
        ++errorCount_;
    }
    diagnostics_.push_back({
        severity,
        std::move(code),
        std::move(message),
        span,
        {}
    });
}

void SourceDiagnosticBag::Append(SourceDiagnostic diagnostic)
{
    if (diagnostic.severity == SourceDiagnosticSeverity::Error
        || diagnostic.severity == SourceDiagnosticSeverity::Fatal)
    {
        ++errorCount_;
    }
    diagnostics_.push_back(std::move(diagnostic));
}

void SourceDiagnosticBag::Note(
    std::string code,
    std::string message,
    SourceSpan span
)
{
    Report(
        SourceDiagnosticSeverity::Note,
        std::move(code),
        std::move(message),
        span
    );
}

void SourceDiagnosticBag::Warning(
    std::string code,
    std::string message,
    SourceSpan span
)
{
    Report(
        SourceDiagnosticSeverity::Warning,
        std::move(code),
        std::move(message),
        span
    );
}

void SourceDiagnosticBag::Error(
    std::string code,
    std::string message,
    SourceSpan span
)
{
    Report(
        SourceDiagnosticSeverity::Error,
        std::move(code),
        std::move(message),
        span
    );
}

void SourceDiagnosticBag::Fatal(
    std::string code,
    std::string message,
    SourceSpan span
)
{
    Report(
        SourceDiagnosticSeverity::Fatal,
        std::move(code),
        std::move(message),
        span
    );
}

bool SourceDiagnosticBag::HasErrors() const noexcept
{
    return errorCount_ != 0;
}

std::size_t SourceDiagnosticBag::ErrorCount() const noexcept
{
    return errorCount_;
}

const std::vector<SourceDiagnostic>& SourceDiagnosticBag::All() const noexcept
{
    return diagnostics_;
}

void SourceDiagnosticBag::Clear()
{
    diagnostics_.clear();
    errorCount_ = 0;
}

std::string FormatSourceDiagnostic(
    const SourceDiagnostic& diagnostic,
    std::string_view virtualPath
)
{
    std::ostringstream output;
    if (!virtualPath.empty())
    {
        output << virtualPath;
    }
    if (diagnostic.span.IsKnown())
    {
        if (!virtualPath.empty())
        {
            output << ':';
        }
        output << diagnostic.span.begin.line
               << ':'
               << diagnostic.span.begin.column;
    }
    if (!virtualPath.empty() || diagnostic.span.IsKnown())
    {
        output << ": ";
    }
    output << diagnostic.code << ": " << diagnostic.message;
    return output.str();
}

}
