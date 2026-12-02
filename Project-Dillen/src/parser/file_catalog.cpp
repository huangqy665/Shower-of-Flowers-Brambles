#include "file_catalog.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <map>
#include <unordered_set>
#include <utility>

#include "path_pattern.hpp"

namespace dillen::parser {

namespace {

bool HasHigherPrecedence(
    const SourceLayer& first,
    const SourceLayer& second
)
{
    return first.priority > second.priority
        || (first.priority == second.priority
            && first.id > second.id);
}

bool PathIsInside(
    std::string_view path,
    std::string_view root
)
{
    return path == root
        || (path.size() > root.size()
            && path.compare(0, root.size(), root) == 0
            && path[root.size()] == '/');
}

std::uint64_t HashBytes(std::string_view bytes)
{
    std::uint64_t hash = 1469598103934665603ULL;
    for (unsigned char byte : bytes)
    {
        hash ^= byte;
        hash *= 1099511628211ULL;
    }
    return hash;
}

bool ReadFileBytes(const std::filesystem::path& path, std::string& output)
{
    output.clear();
    std::ifstream stream(path, std::ios::binary);
    if (!stream) return false;
    std::array<char, 64 * 1024> buffer;
    while (stream)
    {
        stream.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        output.append(buffer.data(), static_cast<std::size_t>(stream.gcount()));
    }
    return stream.eof() && !stream.bad();
}

bool IncludedByLayer(
    const SourceLayer& layer,
    std::string_view relativePath
)
{
    return layer.includePatterns.empty()
        || std::any_of(
            layer.includePatterns.begin(),
            layer.includePatterns.end(),
            [relativePath](const std::string& pattern)
            {
                return MatchPathPattern(pattern, relativePath);
            }
        );
}

std::string MountedVirtualPath(
    const SourceLayer& layer,
    std::string_view relativePath
)
{
    if (layer.virtualPrefix.empty())
    {
        return std::string(relativePath);
    }
    std::string mounted = layer.virtualPrefix;
    mounted.push_back('/');
    mounted.append(relativePath);
    return mounted;
}

const SourceLayer* FindLayer(
    const std::vector<SourceLayer>& layers,
    SourceLayerId id
)
{
    const auto iterator = std::find_if(
        layers.begin(),
        layers.end(),
        [id](const SourceLayer& layer)
        {
            return layer.id == id;
        }
    );
    return iterator == layers.end() ? nullptr : &(*iterator);
}

}

struct FileCatalogSnapshot::Impl
{
    struct CachedFile
    {
        std::string bytes;
    };

    struct DirectoryFile
    {
        std::filesystem::path physicalSuffix;
        std::string relativePath;
    };

    explicit Impl(FileCatalogSnapshotOptions requested) : options(requested)
    {
        options.maxCachedBytes = std::min<std::size_t>(options.maxCachedBytes, 32 * 1024 * 1024);
        options.maxCachedFiles = std::min<std::size_t>(options.maxCachedFiles, 4096);
        options.maxDirectoryBytes = std::min<std::size_t>(options.maxDirectoryBytes, 8 * 1024 * 1024);
    }

    static std::filesystem::path Key(const std::filesystem::path& path)
    {
        std::error_code error;
        auto absolute = std::filesystem::absolute(path, error);
        return error ? std::filesystem::path{} : absolute;
    }

    bool Read(
        const std::filesystem::path& path,
        std::string& bytes
    )
    {
        const auto key = Key(path);
        auto cached = files.find(key);
        if (cached != files.end())
        {
            stats.cachedBytes -= cached->second.bytes.capacity();
            bytes = std::move(cached->second.bytes);
            files.erase(cached);
            if (options.collectStats)
            {
                ++stats.filesReused;
                stats.bytesReused += bytes.size();
            }
            return true;
        }
        const bool succeeded = ReadFileBytes(path, bytes);
        if (options.collectStats)
        {
            ++stats.filesRead;
            stats.bytesRead += bytes.size();
        }
        return succeeded;
    }

    // A cached copy only; a miss reads nothing.
    bool Take(
        const std::filesystem::path& path,
        std::string& bytes
    )
    {
        const auto key = Key(path);
        auto cached = files.find(key);
        if (cached == files.end()) return false;
        stats.cachedBytes -= cached->second.bytes.capacity();
        bytes = std::move(cached->second.bytes);
        files.erase(cached);
        if (options.collectStats)
        {
            ++stats.filesReused;
            stats.bytesReused += bytes.size();
        }
        return true;
    }

    // A read made outside the cache, counted as Read would have.
    void CountRead(std::size_t bytes) noexcept
    {
        if (!options.collectStats) return;
        ++stats.filesRead;
        stats.bytesRead += bytes;
    }

    void Store(
        const std::filesystem::path& path,
        std::string bytes
    )
    {
        if (bytes.capacity() > options.maxCachedBytes
            || options.maxCachedFiles == 0)
        {
            return;
        }
        const auto key = Key(path);
        if (key.empty()) return;
        const auto previous = files.find(key);
        if (previous != files.end())
        {
            stats.cachedBytes -= previous->second.bytes.capacity();
            files.erase(previous);
        }
        while (!files.empty()
            && (bytes.capacity() > options.maxCachedBytes - stats.cachedBytes
                || files.size() >= options.maxCachedFiles))
        {
            stats.cachedBytes -= files.begin()->second.bytes.capacity();
            files.erase(files.begin());
        }
        const auto capacity = bytes.capacity();
        files.emplace(key, CachedFile{std::move(bytes)});
        stats.cachedBytes += capacity;
        stats.peakCachedBytes = std::max(stats.peakCachedBytes, stats.cachedBytes);
    }

    template<class Visitor>
    void VisitDirectory(
        const SourceLayer& layer,
        DiagnosticBag& diagnostics,
        const Visitor& visit
    )
    {
        const auto key = Key(layer.root);
        const auto cached = directories.find(key);
        if (cached != directories.end())
        {
            if (options.collectStats) ++stats.directoriesReused;
            for (const auto& file : cached->second)
            {
                visit(layer.root / file.physicalSuffix, file.relativePath);
            }
            return;
        }
        if (options.collectStats) ++stats.directoriesEnumerated;
        std::vector<DirectoryFile> listing;
        std::size_t listingBytes = sizeof(listing)
            + key.native().capacity() * sizeof(std::filesystem::path::value_type);
        const std::size_t available = options.maxDirectoryBytes - stats.directoryBytes;
        bool capture = !key.empty() && directories.size() < 64
            && listingBytes <= available;
        bool complete = true;
        std::error_code error;
        std::vector<std::filesystem::directory_iterator> pending;
        pending.emplace_back(layer.root, error);
        if (error) complete = false;
        const std::filesystem::directory_iterator end;
        while (!pending.empty())
        {
            if (pending.back() == end)
            {
                pending.pop_back();
                continue;
            }
            const std::filesystem::directory_entry entry = *pending.back();
            error.clear();
            pending.back().increment(error);
            if (error)
            {
                complete = false;
                diagnostics.Warning(
                    "file_catalog.enumeration_error",
                    "failed while enumerating source layer " + layer.name
                );
                pending.pop_back();
            }
            error.clear();
            if (!entry.is_regular_file(error))
            {
                if (error)
                {
                    complete = false;
                    continue;
                }
                const bool directory = entry.is_directory(error);
                if (error)
                {
                    complete = false;
                    continue;
                }
                if (directory)
                {
                    const bool symlink = entry.is_symlink(error);
                    if (error) complete = false;
                    else if (!symlink)
                    {
                        std::filesystem::directory_iterator child(entry.path(), error);
                        if (error)
                        {
                            complete = false;
                            if (error != std::errc::permission_denied)
                            {
                                diagnostics.Warning(
                                    "file_catalog.enumeration_error",
                                    "failed while enumerating source layer " + layer.name
                                );
                            }
                        }
                        else pending.push_back(std::move(child));
                    }
                }
                continue;
            }
            const auto relative = std::filesystem::relative(entry.path(), layer.root, error);
            if (error)
            {
                complete = false;
                diagnostics.Warning(
                    "file_catalog.relative_path_failed",
                    "could not create virtual path for " + entry.path().u8string()
                );
                continue;
            }
            const auto relativePath = relative.generic_u8string();
            if (capture)
            {
                DirectoryFile file{
                    entry.path().lexically_relative(layer.root), relativePath
                };
                const auto capacity = listing.size() == listing.capacity()
                    ? std::max<std::size_t>(1, listing.capacity() * 2)
                    : listing.capacity();
                const auto addedBytes = (capacity - listing.capacity()) * sizeof(DirectoryFile)
                    + file.physicalSuffix.native().capacity()
                        * sizeof(std::filesystem::path::value_type)
                    + file.relativePath.capacity() + 1;
                if (file.physicalSuffix.empty() || listing.size() >= 65536
                    || addedBytes > available - listingBytes)
                {
                    capture = false;
                    std::vector<DirectoryFile>().swap(listing);
                }
                else
                {
                    listing.reserve(capacity);
                    listingBytes += addedBytes;
                    listing.push_back(std::move(file));
                }
            }
            visit(entry.path(), relativePath);
        }
        if (complete && capture)
        {
            directories.emplace(key, std::move(listing));
            stats.directoryBytes += listingBytes;
        }
    }

    FileCatalogSnapshotOptions options;
    FileCatalogSnapshotStats stats;
    std::map<std::filesystem::path, CachedFile> files;
    std::map<std::filesystem::path, std::vector<DirectoryFile>> directories;
};

FileCatalogSnapshot::FileCatalogSnapshot(FileCatalogSnapshotOptions options)
    : impl_(std::make_unique<Impl>(options))
{
}

FileCatalogSnapshot::~FileCatalogSnapshot() = default;

FileCatalogSnapshotStats FileCatalogSnapshot::Stats() const noexcept
{
    return impl_->stats;
}

void FileCatalogSnapshot::Clear()
{
    impl_ = std::make_unique<Impl>(impl_->options);
}

FileCatalog::FileCatalog(
    CatalogOptions options,
    std::shared_ptr<FileCatalogSnapshot> snapshot
)
    : options_(options), snapshot_(std::move(snapshot))
{
}

std::uint64_t ComputeSourceFingerprint(std::string_view bytes) noexcept
{
    const std::uint64_t fingerprint = HashBytes(bytes);
    return fingerprint == 0 ? 1 : fingerprint;
}

void FileCatalog::SetParallelFor(ParallelFor parallelFor)
{
    parallelFor_ = std::move(parallelFor);
}

void FileCatalog::RunParallel(
    std::size_t count,
    const std::function<void(std::size_t)>& task
) const
{
    if (parallelFor_ && count > 1)
    {
        parallelFor_(count, task);
        return;
    }
    for (std::size_t index = 0; index < count; ++index) task(index);
}

void ParseWorkspace::Clear()
{
    files.clear();
    sourceMap = {};
}

bool FileCatalog::AddLayer(SourceLayer layer)
{
    if (built_
        || layer.id == 0
        || layer.name.empty()
        || layer.root.empty()
        || std::any_of(
            layers_.begin(),
            layers_.end(),
            [&layer](const SourceLayer& item)
            {
                return item.id == layer.id;
            }))
    {
        return false;
    }
    for (std::string& replacePath : layer.replacePaths)
    {
        replacePath = NormalizeVirtualPath(
            replacePath,
            options_.caseInsensitivePaths
        );
    }
    layer.virtualPrefix = NormalizeVirtualPath(
        layer.virtualPrefix,
        options_.caseInsensitivePaths
    );
    for (std::string& includePattern : layer.includePatterns)
    {
        includePattern = NormalizeVirtualPath(
            includePattern,
            options_.caseInsensitivePaths
        );
    }
    layers_.push_back(std::move(layer));
    return true;
}

void FileCatalog::ClearLayers()
{
    layers_.clear();
    files_.clear();
    built_ = false;
}

bool FileCatalog::Build(
    const TemplateRegistry& templates,
    DiagnosticBag& diagnostics
)
{
    files_.clear();
    built_ = false;
    if (!templates.IsFrozen())
    {
        diagnostics.Fatal(
            "file_catalog.templates_not_frozen",
            "template registry must be frozen before catalog construction"
        );
        return false;
    }

    std::vector<SourceLayer> orderedLayers = layers_;
    std::sort(
        orderedLayers.begin(),
        orderedLayers.end(),
        [](const SourceLayer& first, const SourceLayer& second)
        {
            if (first.priority != second.priority)
            {
                return first.priority < second.priority;
            }
            return first.id < second.id;
        }
    );

    FileCatalogSnapshot::Impl uncached({0, 0, 0, false});
    auto& snapshot = snapshot_ ? *snapshot_->impl_ : uncached;

    for (const SourceLayer& layer : orderedLayers)
    {
        std::error_code error;
        if (!std::filesystem::is_directory(layer.root, error))
        {
            diagnostics.Error(
                "file_catalog.layer_missing",
                "source layer root is not a readable directory: "
                    + layer.root.u8string()
            );
            continue;
        }

        // Enumeration records files in visit order and keeps its own
        // diagnostics apart, with how many came before each file, so the bag
        // receives everything in the order a one-file-at-a-time pass made it.
        struct Candidate
        {
            std::filesystem::path physicalPath;
            std::string virtualPath;
            std::size_t enumerationBefore = 0;
            std::string bytes;
            bool cached = false;
            bool read = false;
            std::uintmax_t size = 0;
            std::uint64_t fingerprint = 0;
            SourceEncoding encoding = SourceEncoding::Unknown;
            std::optional<TemplateMatch> match;
        };
        DiagnosticBag enumeration;
        std::vector<Candidate> candidates;
        snapshot.VisitDirectory(layer, enumeration, [&](
            const std::filesystem::path& physicalPath,
            const std::string& relativeName
        )
        {
            const std::string relativePath = NormalizeVirtualPath(
                relativeName,
                options_.caseInsensitivePaths
            );
            if (!IncludedByLayer(layer, relativePath))
            {
                return;
            }
            Candidate candidate;
            candidate.physicalPath = physicalPath;
            candidate.virtualPath = MountedVirtualPath(layer, relativePath);
            candidate.enumerationBefore = enumeration.All().size();
            candidates.push_back(std::move(candidate));
        });

        // Chunks bound how many files' bytes are held at once. Within one,
        // cache hits are taken in order (the cache is not shared with the
        // workers), the rest is read, hashed and classified on the workers,
        // and the results are recorded in order.
        constexpr std::size_t kChunk = 1024;
        std::size_t emitted = 0;
        for (std::size_t chunk = 0; chunk < candidates.size(); chunk += kChunk)
        {
            const std::size_t chunkEnd = std::min(candidates.size(), chunk + kChunk);
            for (std::size_t index = chunk; index < chunkEnd; ++index)
                candidates[index].cached = snapshot.Take(candidates[index].physicalPath, candidates[index].bytes);
            RunParallel(chunkEnd - chunk, [&](std::size_t offset)
            {
                Candidate& candidate = candidates[chunk + offset];
                std::error_code sizeError;
                candidate.size = std::filesystem::file_size(candidate.physicalPath, sizeError);
                if (sizeError) candidate.size = 0;
                candidate.read = candidate.cached || ReadFileBytes(candidate.physicalPath, candidate.bytes);
                if (!candidate.read) return;
                candidate.fingerprint = HashBytes(candidate.bytes);
                candidate.encoding = DetectSourceEncoding(candidate.bytes);
                const std::string_view probe(
                    candidate.bytes.data(),
                    std::min(options_.probeBytes, candidate.bytes.size())
                );
                candidate.match = templates.Match(candidate.virtualPath, probe);
            });
            for (std::size_t index = chunk; index < chunkEnd; ++index)
            {
                Candidate& candidate = candidates[index];
                for (; emitted < candidate.enumerationBefore; ++emitted)
                    diagnostics.Append(enumeration.All()[emitted]);
                if (!candidate.cached) snapshot.CountRead(candidate.bytes.size());
                CatalogFile file;
                file.virtualPath = std::move(candidate.virtualPath);
                file.physicalPath = candidate.physicalPath;
                file.sourceLayer = layer.id;
                file.sourceLayerName = layer.name;
                file.sourcePriority = layer.priority;
                file.size = candidate.size;
                if (!candidate.read)
                {
                    file.disposition = CatalogDisposition::ReadError;
                    diagnostics.Error(
                        "file_catalog.read_failed",
                        "could not read " + file.physicalPath.u8string()
                    );
                }
                else
                {
                    file.fingerprint = candidate.fingerprint;
                    file.encoding = candidate.encoding;
                    file.match = candidate.match;
                    if (file.match)
                    {
                        snapshot.Store(file.physicalPath, std::move(candidate.bytes));
                    }
                }
                candidate.bytes = std::string{};
                files_.push_back(std::move(file));
            }
        }
        for (; emitted < enumeration.All().size(); ++emitted)
            diagnostics.Append(enumeration.All()[emitted]);
    }

    for (CatalogFile& file : files_)
    {
        if (file.disposition == CatalogDisposition::ReadError)
        {
            continue;
        }
        const SourceLayer* ownLayer = FindLayer(layers_, file.sourceLayer);
        if (ownLayer == nullptr)
        {
            continue;
        }
        for (const SourceLayer& layer : layers_)
        {
            if (!HasHigherPrecedence(layer, *ownLayer))
            {
                continue;
            }
            const auto replace = std::find_if(
                layer.replacePaths.begin(),
                layer.replacePaths.end(),
                [&file](const std::string& path)
                {
                    return PathIsInside(file.virtualPath, path);
                }
            );
            if (replace != layer.replacePaths.end())
            {
                file.disposition = CatalogDisposition::HiddenByReplacePath;
                file.displacedByLayer = layer.id;
                break;
            }
        }
    }

    std::sort(
        files_.begin(),
        files_.end(),
        [](const CatalogFile& first, const CatalogFile& second)
        {
            if (first.virtualPath != second.virtualPath)
            {
                return first.virtualPath < second.virtualPath;
            }
            if (first.sourcePriority != second.sourcePriority)
            {
                return first.sourcePriority > second.sourcePriority;
            }
            if (first.sourceLayer != second.sourceLayer)
            {
                return first.sourceLayer > second.sourceLayer;
            }
            return first.physicalPath.generic_u8string()
                < second.physicalPath.generic_u8string();
        }
    );

    std::size_t groupBegin = 0;
    while (groupBegin < files_.size())
    {
        std::size_t groupEnd = groupBegin + 1;
        while (groupEnd < files_.size()
            && files_[groupEnd].virtualPath
                == files_[groupBegin].virtualPath)
        {
            ++groupEnd;
        }

        CatalogFile* winner = nullptr;
        for (std::size_t index = groupBegin;
            index < groupEnd;
            ++index)
        {
            CatalogFile& candidate = files_[index];
            if (candidate.disposition
                    == CatalogDisposition::HiddenByReplacePath
                || candidate.disposition == CatalogDisposition::ReadError)
            {
                continue;
            }
            if (winner == nullptr)
            {
                winner = &candidate;
                candidate.disposition = candidate.match
                    ? CatalogDisposition::Active
                    : CatalogDisposition::Unclassified;
            }
            else
            {
                candidate.disposition = CatalogDisposition::ShadowedByFile;
                candidate.displacedByLayer = winner->sourceLayer;
            }
        }
        groupBegin = groupEnd;
    }

    built_ = true;
    return !diagnostics.HasErrors();
}

bool FileCatalog::Parse(
    const ParserRegistry& parsers,
    ParseWorkspace& workspace,
    DiagnosticBag& diagnostics
) const
{
    workspace.Clear();
    if (!built_)
    {
        diagnostics.Fatal(
            "file_catalog.not_built",
            "file catalog must be built before parsing"
        );
        return false;
    }
    if (!parsers.IsFrozen())
    {
        diagnostics.Fatal(
            "file_catalog.parsers_not_frozen",
            "parser registry must be frozen before parsing"
        );
        return false;
    }

    workspace.files.reserve(ActiveClassifiedFileCount());
    FileCatalogSnapshot::Impl uncached({0, 0, 0, false});
    auto& snapshot = snapshot_ ? *snapshot_->impl_ : uncached;

    // Source ids follow catalog order, including files that then fail.
    struct Pending
    {
        const CatalogFile* file = nullptr;
        SourceId sourceId = kInvalidSourceId;
        std::string bytes;
        bool cached = false;
        bool read = false;
        bool unchanged = true;
        std::shared_ptr<const SourceBuffer> source;
        DiagnosticBag before;
        DiagnosticBag parse;
        std::ptrdiff_t slot = -1;
    };
    std::vector<Pending> pending;
    SourceId nextSource = 1;
    for (const CatalogFile& file : files_)
    {
        if (file.disposition != CatalogDisposition::Active || !file.match)
        {
            continue;
        }
        Pending item;
        item.file = &file;
        item.sourceId = nextSource++;
        pending.push_back(std::move(item));
    }
    for (Pending& item : pending)
        item.cached = snapshot.Take(item.file->physicalPath, item.bytes);
    RunParallel(pending.size(), [&](std::size_t index)
    {
        Pending& item = pending[index];
        item.read = item.cached || ReadFileBytes(item.file->physicalPath, item.bytes);
        if (!item.read) return;
        if (snapshot_ && HashBytes(item.bytes) != item.file->fingerprint)
        {
            item.unchanged = false;
            return;
        }
        item.source = std::make_shared<const SourceBuffer>(
        item.sourceId,
        item.file->virtualPath,
        item.file->physicalPath.u8string(),
        std::move(item.bytes),
        item.file->encoding
        );
    });

    // Registration is ordered: identity conflicts depend on what came first.
    bool succeeded = true;
    for (Pending& item : pending)
    {
        const CatalogFile& file = *item.file;
        if (!item.cached) snapshot.CountRead(item.source ? item.source->Bytes().size() : item.bytes.size());
        if (!item.read)
        {
            item.before.Error(
                "file_catalog.source_read_failed",
                "could not read " + file.physicalPath.u8string()
            );
            succeeded = false;
            continue;
        }
        if (!item.unchanged)
        {
            item.before.Error(
                "file_catalog.source_changed",
                "source changed after catalog construction: " + file.physicalPath.u8string()
            );
            succeeded = false;
            continue;
        }
        ParsedFile parsed;
        parsed.catalog = file;
        parsed.source = std::move(item.source);

        workspace.files.push_back(std::move(parsed));
        ParsedFile& stored = workspace.files.back();
        if (workspace.sourceMap.RegisterDocument(stored.source->Identity())
            != source::SourceDocumentRegisterResult::Added)
        {
            item.before.Fatal(
                "file_catalog.source_identity_conflict",
                "source identity conflicts with another workspace document: "
                    + stored.catalog.virtualPath
            );
            succeeded = false;
            continue;
        }
        item.slot = static_cast<std::ptrdiff_t>(workspace.files.size() - 1);
    }

    // Each document is parsed into a bag of its own, then the bags join the
    // caller's in catalog order with the result's diagnostic range moved to
    // match. A parser can ask the bag whether anything has failed yet, so
    // once a document has an error every later one is parsed again, in
    // order, against the caller's bag -- the answer a single pass would give.
    RunParallel(pending.size(), [&](std::size_t index)
    {
        Pending& item = pending[index];
        if (item.slot < 0) return;
        ParsedFile& stored = workspace.files[static_cast<std::size_t>(item.slot)];
        stored.result = parsers.Parse(stored.source, *stored.catalog.match, item.parse);
    });
    bool replay = false;
    for (Pending& item : pending)
    {
        for (const auto& diagnostic : item.before.All()) diagnostics.Append(diagnostic);
        if (item.before.HasErrors()) replay = true;
        if (item.slot < 0) continue;
        ParsedFile& stored = workspace.files[static_cast<std::size_t>(item.slot)];
        if (replay)
        {
            stored.result = parsers.Parse(stored.source, *stored.catalog.match, diagnostics);
        }
        else
        {
            const std::size_t base = diagnostics.All().size();
            stored.result.diagnosticBegin += base;
            stored.result.diagnosticEnd += base;
            for (const auto& diagnostic : item.parse.All()) diagnostics.Append(diagnostic);
            if (item.parse.HasErrors()) replay = true;
        }
        succeeded = stored.result.success && succeeded;
    }
    return succeeded && !diagnostics.HasErrors();
}

bool FileCatalog::IsBuilt() const noexcept
{
    return built_;
}

const std::vector<SourceLayer>& FileCatalog::Layers() const noexcept
{
    return layers_;
}

const std::vector<CatalogFile>& FileCatalog::Files() const noexcept
{
    return files_;
}

std::size_t FileCatalog::ActiveClassifiedFileCount() const noexcept
{
    return static_cast<std::size_t>(std::count_if(
        files_.begin(),
        files_.end(),
        [](const CatalogFile& file)
        {
            return file.disposition == CatalogDisposition::Active
                && file.match.has_value();
        }
    ));
}

std::string FileCatalog::NormalizeVirtualPath(
    std::string_view path,
    bool caseInsensitive
)
{
    std::string normalized;
    normalized.reserve(path.size());
    bool lastWasSlash = false;
    for (char character : path)
    {
        char output = character == '\\' ? '/' : character;
        if (output == '/')
        {
            if (lastWasSlash)
            {
                continue;
            }
            lastWasSlash = true;
        }
        else
        {
            lastWasSlash = false;
            if (caseInsensitive)
            {
                output = static_cast<char>(std::tolower(
                    static_cast<unsigned char>(output)
                ));
            }
        }
        normalized.push_back(output);
    }
    while (normalized.compare(0, 2, "./") == 0)
    {
        normalized.erase(0, 2);
    }
    while (!normalized.empty() && normalized.back() == '/')
    {
        normalized.pop_back();
    }
    return normalized;
}

}
