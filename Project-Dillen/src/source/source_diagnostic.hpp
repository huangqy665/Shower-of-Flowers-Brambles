#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "source_provenance.hpp"

namespace dillen::source {

enum class SourceDiagnosticSeverity
{
    Note,
    Warning,
    Error,
    Fatal
};

struct SourceDiagnosticRelatedLocation
{
    SourceSpan span;
    std::string message;
};

struct SourceDiagnostic
{
    SourceDiagnosticSeverity severity = SourceDiagnosticSeverity::Error;
    std::string code;
    std::string message;
    SourceSpan span;
    std::vector<SourceDiagnosticRelatedLocation> related;
};

class SourceDiagnosticBag
{
public:
    void Report(
        SourceDiagnosticSeverity severity,
        std::string code,
        std::string message,
        SourceSpan span = {}
    );
    void Note(
        std::string code,
        std::string message,
        SourceSpan span = {}
    );
    void Warning(
        std::string code,
        std::string message,
        SourceSpan span = {}
    );
    void Error(
        std::string code,
        std::string message,
        SourceSpan span = {}
    );
    void Fatal(
        std::string code,
        std::string message,
        SourceSpan span = {}
    );
    // Adds a diagnostic made elsewhere, related locations included -- how
    // work done on another thread into a bag of its own joins this one in
    // order.
    void Append(SourceDiagnostic diagnostic);

    bool HasErrors() const noexcept;
    std::size_t ErrorCount() const noexcept;
    const std::vector<SourceDiagnostic>& All() const noexcept;
    void Clear();

private:
    std::vector<SourceDiagnostic> diagnostics_;
    std::size_t errorCount_ = 0;
};

std::string FormatSourceDiagnostic(
    const SourceDiagnostic& diagnostic,
    std::string_view virtualPath = {}
);

}
