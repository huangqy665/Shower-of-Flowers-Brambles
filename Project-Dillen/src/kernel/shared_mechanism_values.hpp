#pragma once

#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

#include "shared_mechanism_value.hpp"

namespace dillen::kernel {

class SharedMechanismValues
{
public:
    using Values = std::vector<MechanismValue>;
    using Handles = std::vector<SharedMechanismValue>;

    class const_iterator
    {
    public:
        using iterator_category = std::random_access_iterator_tag;
        using value_type = MechanismValue;
        using difference_type = std::iterator_traits<Handles::const_iterator>::difference_type;
        using pointer = const MechanismValue*;
        using reference = const MechanismValue&;

        const_iterator() = default;
        explicit const_iterator(Handles::const_iterator iterator) : iterator_(iterator) {}
        reference operator*() const { return iterator_->Read(); }
        pointer operator->() const { return &iterator_->Read(); }
        reference operator[](difference_type offset) const { return iterator_[offset].Read(); }
        const_iterator& operator++() { ++iterator_; return *this; }
        const_iterator operator++(int) { auto previous = *this; ++*this; return previous; }
        const_iterator& operator--() { --iterator_; return *this; }
        const_iterator operator--(int) { auto previous = *this; --*this; return previous; }
        const_iterator& operator+=(difference_type offset) { iterator_ += offset; return *this; }
        const_iterator& operator-=(difference_type offset) { iterator_ -= offset; return *this; }
        const_iterator operator+(difference_type offset) const { auto result = *this; return result += offset; }
        const_iterator operator-(difference_type offset) const { auto result = *this; return result -= offset; }
        difference_type operator-(const const_iterator& other) const { return iterator_ - other.iterator_; }
        bool operator==(const const_iterator& other) const { return iterator_ == other.iterator_; }
        bool operator!=(const const_iterator& other) const { return iterator_ != other.iterator_; }
        bool operator<(const const_iterator& other) const { return iterator_ < other.iterator_; }
        bool operator>(const const_iterator& other) const { return iterator_ > other.iterator_; }
        bool operator<=(const const_iterator& other) const { return iterator_ <= other.iterator_; }
        bool operator>=(const const_iterator& other) const { return iterator_ >= other.iterator_; }
        friend const_iterator operator+(difference_type offset, const_iterator iterator) { return iterator += offset; }

    private:
        Handles::const_iterator iterator_;
    };

    SharedMechanismValues() = default;
    SharedMechanismValues(Values values);
    SharedMechanismValues(std::initializer_list<MechanismValue> values);

    const Values& Read() const;
    const Handles& ReadHandles() const noexcept;
    const SharedMechanismValue& Handle(std::size_t index) const { return ReadHandles().at(index); }
    bool empty() const noexcept { return ReadHandles().empty(); }
    std::size_t size() const noexcept { return ReadHandles().size(); }
    std::size_t capacity() const noexcept { return ReadHandles().capacity(); }
    const MechanismValue* data() const { return Read().data(); }
    const MechanismValue& at(std::size_t index) const { return Handle(index).Read(); }
    const MechanismValue& operator[](std::size_t index) const { return ReadHandles()[index].Read(); }
    const_iterator begin() const noexcept { return const_iterator(ReadHandles().begin()); }
    const_iterator end() const noexcept { return const_iterator(ReadHandles().end()); }
    void Set(std::size_t index, SharedMechanismValue value);
    const void* StorageIdentity() const noexcept { return values_.get(); }
    long StorageUseCount() const noexcept { return values_.use_count(); }
    std::size_t StorageBytes() const noexcept { return values_ ? sizeof(Storage) : 0; }
    std::shared_ptr<const Values> MaterializedValues() const noexcept;

private:
    struct Storage
    {
        explicit Storage(Handles values) : handles(std::move(values)) {}

        Handles handles;
        mutable std::once_flag materializeOnce;
        mutable std::shared_ptr<const Values> materialized;
    };

    std::shared_ptr<Storage> values_;
};

}
