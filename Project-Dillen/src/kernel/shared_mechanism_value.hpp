#pragma once

#include <memory>
#include <utility>

#include "mechanism_value.hpp"

namespace dillen::kernel {

class SharedMechanismValue
{
public:
    SharedMechanismValue() = default;
    SharedMechanismValue(MechanismValue value)
    {
        if (value.IsScalar())
            scalar_ = std::move(value);
        else
        {
            owner_ = std::make_shared<MechanismValue>(std::move(value));
            view_ = owner_.get();
        }
    }

    explicit SharedMechanismValue(bool value) : SharedMechanismValue(MechanismValue(value)) {}
    explicit SharedMechanismValue(std::int64_t value) : SharedMechanismValue(MechanismValue(value)) {}
    explicit SharedMechanismValue(double value) : SharedMechanismValue(MechanismValue(value)) {}
    explicit SharedMechanismValue(std::string value) : SharedMechanismValue(MechanismValue(std::move(value))) {}
    explicit SharedMechanismValue(const char* value) : SharedMechanismValue(MechanismValue(value)) {}
    explicit SharedMechanismValue(MechanismReference value) : SharedMechanismValue(MechanismValue(value)) {}
    explicit SharedMechanismValue(MechanismValue::List value) : SharedMechanismValue(MechanismValue(std::move(value))) {}
    explicit SharedMechanismValue(MechanismValue::Object value) : SharedMechanismValue(MechanismValue(std::move(value))) {}

    const MechanismValue& Read() const noexcept { return owner_ ? *view_ : scalar_; }
    operator const MechanismValue&() const noexcept { return Read(); }
    MechanismValueKind Kind() const noexcept { return Read().Kind(); }
    bool IsScalar() const noexcept { return Read().IsScalar(); }

    MechanismValue Take()
    {
        if (!owner_) return std::exchange(scalar_, MechanismValue{});
        MechanismValue result = owner_.use_count() == 1 && view_ == owner_.get()
            ? std::move(*owner_) : MechanismValue(*view_);
        owner_.reset();
        view_ = nullptr;
        return result;
    }

    MechanismValue Extract() && { return Take(); }

    // A member read out of `owner`. Collections are structurally shared, so
    // copying the member is O(1) and the result owns its subtree outright:
    // storing it (a component field, a command payload) never keeps the rest
    // of the parent alive.
    static SharedMechanismValue Alias(
        const SharedMechanismValue& owner,
        const MechanismValue& child)
    {
        static_cast<void>(owner);
        return SharedMechanismValue(child);
    }

    const MechanismValue* OwnedValue() const noexcept { return owner_.get(); }
    const void* StorageIdentity() const noexcept { return owner_.get(); }
    long StorageUseCount() const noexcept { return owner_.use_count(); }

private:
    MechanismValue scalar_;
    std::shared_ptr<MechanismValue> owner_;
    const MechanismValue* view_ = nullptr;
};

inline bool operator==(const SharedMechanismValue& first, const SharedMechanismValue& second)
{
    return first.Read() == second.Read();
}

inline bool operator!=(const SharedMechanismValue& first, const SharedMechanismValue& second)
{
    return !(first == second);
}

inline bool operator==(const SharedMechanismValue& first, const MechanismValue& second)
{
    return first.Read() == second;
}

inline bool operator!=(const SharedMechanismValue& first, const MechanismValue& second)
{
    return !(first == second);
}

inline bool operator==(const MechanismValue& first, const SharedMechanismValue& second)
{
    return first == second.Read();
}

inline bool operator!=(const MechanismValue& first, const SharedMechanismValue& second)
{
    return !(first == second);
}

}
