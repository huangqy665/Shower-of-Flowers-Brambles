#include "shared_mechanism_values.hpp"

#include <atomic>
#include <utility>

namespace dillen::kernel {

SharedMechanismValues::SharedMechanismValues(Values values)
{
    if (!values.empty() || values.capacity() != 0)
    {
        Handles handles;
        handles.reserve(values.capacity());
        for (auto& value : values) handles.emplace_back(std::move(value));
        values_ = std::make_shared<Storage>(std::move(handles));
    }
}

SharedMechanismValues::SharedMechanismValues(std::initializer_list<MechanismValue> values)
    : SharedMechanismValues(Values(values))
{
}

const SharedMechanismValues::Values& SharedMechanismValues::Read() const
{
    static const Values empty;
    if (!values_) return empty;
    std::call_once(values_->materializeOnce, [storage = values_.get()]
    {
        auto values = std::make_shared<Values>();
        values->reserve(storage->handles.size());
        for (const auto& value : storage->handles) values->push_back(value.Read());
        std::shared_ptr<const Values> materialized = std::move(values);
        std::atomic_store_explicit(&storage->materialized,
            std::move(materialized), std::memory_order_release);
    });
    return *std::atomic_load_explicit(&values_->materialized, std::memory_order_acquire);
}

const SharedMechanismValues::Handles& SharedMechanismValues::ReadHandles() const noexcept
{
    static const Handles empty;
    return values_ ? values_->handles : empty;
}

std::shared_ptr<const SharedMechanismValues::Values>
SharedMechanismValues::MaterializedValues() const noexcept
{
    return values_ ? std::atomic_load_explicit(&values_->materialized, std::memory_order_acquire)
        : std::shared_ptr<const Values>{};
}

void SharedMechanismValues::Set(std::size_t index, SharedMechanismValue value)
{
    static_cast<void>(Handle(index));
    if (values_.use_count() > 1 || MaterializedValues())
        values_ = std::make_shared<Storage>(values_->handles);
    values_->handles[index] = std::move(value);
}

}
