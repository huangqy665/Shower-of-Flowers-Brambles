#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <tuple>
#include <utility>

#include "world_transaction.hpp"
#include "source_provenance.hpp"

namespace dillen::runtime {

struct ExecutionProfileRecord
{
    const char* stage = "";
    bool begin = false;
    std::uint64_t sequence = 0;
    std::uint64_t parent = 0;
    std::uint64_t subject = 0;
    std::uint64_t elapsedMicroseconds = 0;
    std::size_t commands = 0;
    std::uint64_t commandStorageBytes = 0;
    std::uint64_t payloadValues = 0;
    std::uint64_t payloadLogicalBytes = 0;
    std::size_t changes = 0;
    source::SourceLocation location{};
    std::uint64_t instructions = 0;
    std::size_t matches = 0;
    std::size_t replays = 0;
    std::size_t conflicts = 0;
};

using ExecutionProfileSink = std::function<void(const ExecutionProfileRecord&)>;

enum class SemanticProfileStage { Expression, Scope, Block };

struct SemanticProfileRecord
{
    SemanticProfileStage stage = SemanticProfileStage::Expression;
    source::SourceSpan source;
    std::uint64_t parent = 0;
    std::uint32_t kind = 0;
    std::uint64_t calls = 0;
    std::uint64_t inclusiveNanoseconds = 0;
    std::uint64_t selfNanoseconds = 0;
    std::uint64_t items = 0;
    std::size_t maximumItems = 0;
    std::uint64_t cacheHits = 0;
    bool overflow = false;
};

using SemanticProfileSink = std::function<void(const SemanticProfileRecord&)>;
class SemanticProfileSession;
class SemanticProfileSpan;
inline thread_local SemanticProfileSession* semanticProfileSession = nullptr;
inline thread_local SemanticProfileSpan* semanticProfileParent = nullptr;

class SemanticProfileSession
{
public:
    explicit SemanticProfileSession(SemanticProfileSink sink)
        : sink_(std::move(sink)), previous_(semanticProfileSession), parent_(semanticProfileParent)
    {
        semanticProfileSession = sink_ ? this : nullptr;
        semanticProfileParent = nullptr;
    }
    ~SemanticProfileSession()
    {
        Flush();
        semanticProfileSession = previous_;
        semanticProfileParent = parent_;
    }
    SemanticProfileSession(const SemanticProfileSession&) = delete;
    SemanticProfileSession& operator=(const SemanticProfileSession&) = delete;
    void Flush()
    {
        if (semanticProfileParent) return;
        for (const auto& entry : records_)
            try { sink_(entry.second); } catch (...) {}
        if (dropped_)
        {
            SemanticProfileRecord overflow;
            overflow.overflow = true;
            overflow.calls = dropped_;
            try { sink_(overflow); } catch (...) {}
        }
        records_.clear();
        dropped_ = 0;
    }
    SemanticProfileRecord* Find(SemanticProfileStage stage,
        source::SourceSpan source, std::uint32_t kind, std::uint64_t parent)
    {
        const Key key{parent, stage, source.begin.source, source.begin.offset, kind};
        const auto existing = records_.find(key);
        if (existing != records_.end()) return &existing->second;
        if (records_.size() >= 65536) { ++dropped_; return nullptr; }
        auto& record = records_[key];
        record.stage = stage;
        record.source = source;
        record.kind = kind;
        record.parent = parent;
        return &record;
    }
private:
    using Key = std::tuple<std::uint64_t, SemanticProfileStage, source::SourceId, std::size_t, std::uint32_t>;
    SemanticProfileSink sink_;
    SemanticProfileSession* previous_;
    SemanticProfileSpan* parent_;
    std::map<Key, SemanticProfileRecord> records_;
    std::uint64_t dropped_ = 0;
};

inline thread_local const ExecutionProfileSink* executionProfileSink = nullptr;
inline thread_local std::uint64_t executionProfileSequence = 0;
inline thread_local std::uint64_t executionProfileParent = 0;

class SemanticProfileSpan
{
public:
    SemanticProfileSpan(SemanticProfileStage stage, source::SourceSpan source, std::uint32_t kind = 0)
    {
        if (!semanticProfileSession) return;
        record_ = semanticProfileSession->Find(stage, source, kind, executionProfileParent);
        if (!record_) return;
        parent_ = semanticProfileParent;
        semanticProfileParent = this;
        started_ = std::chrono::steady_clock::now();
    }
    ~SemanticProfileSpan()
    {
        if (!record_) return;
        const auto duration = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - started_).count());
        ++record_->calls;
        record_->inclusiveNanoseconds += duration;
        record_->selfNanoseconds += duration > children_ ? duration - children_ : 0;
        if (parent_) parent_->children_ += duration;
        semanticProfileParent = parent_;
    }
    SemanticProfileSpan(const SemanticProfileSpan&) = delete;
    SemanticProfileSpan& operator=(const SemanticProfileSpan&) = delete;
    void Observe(std::size_t items)
    {
        if (!record_) return;
        record_->items += items;
        if (items > record_->maximumItems) record_->maximumItems = items;
    }
    void CacheHit() { if (record_) ++record_->cacheHits; }
private:
    SemanticProfileRecord* record_ = nullptr;
    SemanticProfileSpan* parent_ = nullptr;
    std::chrono::steady_clock::time_point started_;
    std::uint64_t children_ = 0;
};

class ExecutionProfileSession
{
public:
    explicit ExecutionProfileSession(ExecutionProfileSink sink)
        : sink_(std::move(sink)), previous_(executionProfileSink),
          sequence_(executionProfileSequence), parent_(executionProfileParent)
    {
        executionProfileSink = sink_ ? &sink_ : nullptr;
        executionProfileSequence = 0;
        executionProfileParent = 0;
    }

    ~ExecutionProfileSession()
    {
        executionProfileSink = previous_;
        executionProfileSequence = sequence_;
        executionProfileParent = parent_;
    }

    ExecutionProfileSession(const ExecutionProfileSession&) = delete;
    ExecutionProfileSession& operator=(const ExecutionProfileSession&) = delete;

private:
    ExecutionProfileSink sink_;
    const ExecutionProfileSink* previous_;
    std::uint64_t sequence_;
    std::uint64_t parent_;
};

inline void MeasureProfileValue(const kernel::MechanismValue& value, ExecutionProfileRecord& record)
{
    ++record.payloadValues;
    record.payloadLogicalBytes += sizeof(kernel::MechanismValue);
    if (const auto* text = std::get_if<std::string>(&value.data))
        record.payloadLogicalBytes += text->size();
    else if (const auto* list = std::get_if<kernel::MechanismValue::List>(&value.data))
        for (const auto& member : *list) MeasureProfileValue(member, record);
    else if (const auto* object = std::get_if<kernel::MechanismValue::Object>(&value.data))
        for (const auto& member : *object)
        {
            record.payloadLogicalBytes += member.first.size();
            MeasureProfileValue(member.second, record);
        }
}

inline void MeasureProfileCommands(const std::vector<kernel::WorldCommand>& commands,
    ExecutionProfileRecord& record, std::size_t first = 0,
    std::size_t count = std::numeric_limits<std::size_t>::max())
{
    if (first > commands.size()) return;
    record.commands = count < commands.size() - first ? count : commands.size() - first;
    record.commandStorageBytes = commands.capacity() * sizeof(kernel::WorldCommand);
    for (std::size_t index = first; index < first + record.commands; ++index)
    {
        const auto& command = commands[index];
        if (const auto* field = std::get_if<kernel::ComponentSetFieldCommand>(&command.payload))
            MeasureProfileValue(field->value, record);
        else if (const auto* event = std::get_if<kernel::ScheduledEventScheduleCommand>(&command.payload))
            MeasureProfileValue(event->payload, record);
        else if (const auto* capability = std::get_if<kernel::InvokeCapabilityCommand>(&command.payload))
            MeasureProfileValue(capability->payload, record);
        else if (const auto* mechanism = std::get_if<kernel::MechanismCommand>(&command.payload))
        {
            if (const auto* set = std::get_if<kernel::MechanismSetFieldOperation>(&mechanism->operation))
                MeasureProfileValue(set->value, record);
            else if (const auto* add = std::get_if<kernel::MechanismAddFieldOperation>(&mechanism->operation))
                MeasureProfileValue(add->delta, record);
            else if (const auto* state = std::get_if<kernel::MechanismReplaceAlgorithmStateOperation>(&mechanism->operation))
                for (const auto& value : state->state) MeasureProfileValue(value, record);
        }
    }
}

class ExecutionProfileSpan
{
public:
    explicit ExecutionProfileSpan(const char* stage, std::uint64_t subject = 0)
        : sink_(executionProfileSink)
    {
        if (!sink_) return;
        record_.stage = stage;
        record_.subject = subject;
        record_.sequence = ++executionProfileSequence;
        record_.parent = executionProfileParent;
        record_.begin = true;
        Notify();
        executionProfileParent = record_.sequence;
        started_ = std::chrono::steady_clock::now();
    }

    ~ExecutionProfileSpan() { Finish(); }
    void PhaseResult(source::SourceLocation location, std::uint64_t instructions,
        std::size_t matches, std::size_t commands, std::size_t replays, std::size_t conflicts) noexcept
    {
        record_.location = location;
        record_.instructions = instructions;
        record_.matches = matches;
        record_.commands = commands;
        record_.replays = replays;
        record_.conflicts = conflicts;
    }
    ExecutionProfileSpan(const ExecutionProfileSpan&) = delete;
    ExecutionProfileSpan& operator=(const ExecutionProfileSpan&) = delete;

    void Finish(const std::vector<kernel::WorldCommand>* commands = nullptr, std::size_t changes = 0,
        std::size_t first = 0, std::size_t count = std::numeric_limits<std::size_t>::max())
    {
        if (!sink_ || finished_) return;
        record_.elapsedMicroseconds = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - started_).count());
        record_.begin = false;
        record_.changes = changes;
        if (commands) MeasureProfileCommands(*commands, record_, first, count);
        Notify();
        executionProfileParent = record_.parent;
        finished_ = true;
        if (semanticProfileSession && std::string_view(record_.stage) == "lower_effects")
            semanticProfileSession->Flush();
    }

private:
    void Notify() const noexcept
    {
        try { (*sink_)(record_); } catch (...) {}
    }

    const ExecutionProfileSink* sink_;
    ExecutionProfileRecord record_;
    std::chrono::steady_clock::time_point started_;
    bool finished_ = false;
};

}
