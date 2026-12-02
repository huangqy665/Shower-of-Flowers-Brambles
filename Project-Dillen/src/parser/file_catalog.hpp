#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "diagnostic.hpp"
#include "parse_result.hpp"
#include "parser_registry.hpp"
#include "source_buffer.hpp"
#include "template.hpp"
#include "template_registry.hpp"

namespace dillen::parser {

using SourceLayerId = std::uint32_t;

enum class CatalogDisposition
{
    Active,
    Unclassified,
    ShadowedByFile,
    HiddenByReplacePath,
    ReadError
};

struct SourceLayer
{
    SourceLayerId id = 0;
    std::string name;
    std::filesystem::path root;
    int priority = 0;
    std::vector<std::string> replacePaths;
    std::string virtualPrefix;
    std::vector<std::string> includePatterns;
};

struct CatalogOptions
{
    bool caseInsensitivePaths = true;
    std::size_t probeBytes = 16 * 1024;
};

struct FileCatalogSnapshotOptions
{
    std::size_t maxCachedBytes = 32 * 1024 * 1024;
    std::size_t maxCachedFiles = 4096;
    std::size_t maxDirectoryBytes = 8 * 1024 * 1024;
    bool collectStats = false;
};

struct FileCatalogSnapshotStats
{
    std::uint64_t filesRead = 0;
    std::uint64_t bytesRead = 0;
    std::uint64_t filesReused = 0;
    std::uint64_t bytesReused = 0;
    std::uint64_t directoriesEnumerated = 0;
    std::uint64_t directoriesReused = 0;
    std::size_t cachedBytes = 0;
    std::size_t peakCachedBytes = 0;
    std::size_t directoryBytes = 0;
};

class FileCatalogSnapshot
{
public:
    explicit FileCatalogSnapshot(FileCatalogSnapshotOptions options = {});
    ~FileCatalogSnapshot();
    FileCatalogSnapshot(const FileCatalogSnapshot&) = delete;
    FileCatalogSnapshot& operator=(const FileCatalogSnapshot&) = delete;

    FileCatalogSnapshotStats Stats() const noexcept;
    void Clear();

private:
    friend class FileCatalog;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

struct CatalogFile
{
    std::string virtualPath;
    std::filesystem::path physicalPath;
    SourceLayerId sourceLayer = 0;
    std::string sourceLayerName;
    int sourcePriority = 0;
    std::uintmax_t size = 0;
    std::uint64_t fingerprint = 0;
    SourceEncoding encoding = SourceEncoding::Unknown;
    CatalogDisposition disposition = CatalogDisposition::Unclassified;
    std::optional<TemplateMatch> match;
    SourceLayerId displacedByLayer = 0;
};

struct ParsedFile
{
    CatalogFile catalog;
    std::shared_ptr<const SourceBuffer> source;
    ParseResult result;
};

struct ParseWorkspace
{
    std::vector<ParsedFile> files;
    source::SourceMap sourceMap;

    void Clear();
};

std::uint64_t ComputeSourceFingerprint(std::string_view bytes) noexcept;

// Runs task(index) for every index in [0, count), possibly on several threads,
// and returns when all have finished. The catalog combines the results in
// index order, so what it produces does not depend on how this runs them.
using ParallelFor = std::function<void(
    std::size_t count,
    const std::function<void(std::size_t)>& task
)>;

class FileCatalog
{
public:
    explicit FileCatalog(
        CatalogOptions options = {},
        std::shared_ptr<FileCatalogSnapshot> snapshot = {}
    );

    bool AddLayer(SourceLayer layer);
    void ClearLayers();
    // File reads, hashing, classification and parsing go through this;
    // unset runs them on the calling thread.
    void SetParallelFor(ParallelFor parallelFor);
    bool Build(
        const TemplateRegistry& templates,
        DiagnosticBag& diagnostics
    );
    bool Parse(
        const ParserRegistry& parsers,
        ParseWorkspace& workspace,
        DiagnosticBag& diagnostics
    ) const;
    bool IsBuilt() const noexcept;
    const std::vector<SourceLayer>& Layers() const noexcept;
    const std::vector<CatalogFile>& Files() const noexcept;
    std::size_t ActiveClassifiedFileCount() const noexcept;

    static std::string NormalizeVirtualPath(
        std::string_view path,
        bool caseInsensitive = true
    );

private:
    void RunParallel(
        std::size_t count,
        const std::function<void(std::size_t)>& task
    ) const;

    CatalogOptions options_;
    std::shared_ptr<FileCatalogSnapshot> snapshot_;
    ParallelFor parallelFor_;
    std::vector<SourceLayer> layers_;
    std::vector<CatalogFile> files_;
    bool built_ = false;
};

}
