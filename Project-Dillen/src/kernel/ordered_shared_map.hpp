#pragma once

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace dillen::kernel {

struct SharedMapStorageEntry
{
    std::size_t nodeBytes = 0;
    std::size_t entryBytes = 0;
    bool nodeShared = false;
    bool entryShared = false;
};

template <class Key, class Value, class Compare = std::less<Key>>
class OrderedSharedMap
{
public:
    using key_type = Key;
    using mapped_type = Value;
    using value_type = std::pair<const Key, Value>;
    using size_type = std::size_t;

private:
    friend struct OrderedSharedMapProbe;

    struct Node
    {
        std::shared_ptr<value_type> entry;
        std::shared_ptr<Node> left;
        std::shared_ptr<Node> right;
        int height = 1;
    };

    using NodePtr = std::shared_ptr<Node>;

public:
    class const_iterator
    {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = typename OrderedSharedMap::value_type;
        using difference_type = std::ptrdiff_t;
        using pointer = const value_type*;
        using reference = const value_type&;

        const_iterator() = default;

        reference operator*() const { return *path_.back()->entry; }
        pointer operator->() const { return path_.back()->entry.get(); }

        const_iterator& operator++()
        {
            const Node* current = path_.back();
            path_.pop_back();
            PushLeft(current->right.get());
            return *this;
        }

        const_iterator operator++(int)
        {
            const_iterator previous = *this;
            ++*this;
            return previous;
        }

        bool operator==(const const_iterator& other) const noexcept
        {
            return Current() == other.Current();
        }

        bool operator!=(const const_iterator& other) const noexcept
        {
            return !(*this == other);
        }

    private:
        friend class OrderedSharedMap;

        const Node* Current() const noexcept
        {
            return path_.empty() ? nullptr : path_.back();
        }

        void PushLeft(const Node* node)
        {
            while (node != nullptr)
            {
                path_.push_back(node);
                node = node->left.get();
            }
        }

        std::vector<const Node*> path_;
    };

    OrderedSharedMap() = default;
    OrderedSharedMap(const OrderedSharedMap&) = default;
    OrderedSharedMap& operator=(const OrderedSharedMap&) = default;

    OrderedSharedMap(OrderedSharedMap&& other) noexcept
        : root_(std::move(other.root_)), size_(std::exchange(other.size_, 0))
    {
    }

    OrderedSharedMap& operator=(OrderedSharedMap&& other) noexcept
    {
        if (this != &other)
        {
            root_ = std::move(other.root_);
            size_ = std::exchange(other.size_, 0);
        }
        return *this;
    }

    OrderedSharedMap& operator=(const std::map<Key, Value, Compare>& entries)
    {
        OrderedSharedMap replacement;
        for (const auto& entry : entries)
            replacement.emplace(entry.first, entry.second);
        *this = std::move(replacement);
        return *this;
    }

    operator std::map<Key, Value, Compare>() const
    {
        return std::map<Key, Value, Compare>(begin(), end());
    }

    bool empty() const noexcept { return size_ == 0; }
    size_type size() const noexcept { return size_; }

    template <class Visitor>
    void InspectStorage(Visitor&& visitor, bool shared = false) const
    {
        InspectNode(root_, shared, visitor);
    }

    template <class Visitor>
    bool VisitAlignedChanges(const OrderedSharedMap& next, Visitor&& visitor) const
    {
        if (root_ == next.root_) return true;
        if (size_ != next.size_) return false;
        const Node* before = root_.get();
        const Node* after = next.root_.get();
        std::vector<std::pair<const Node*, const Node*>> path;
        path.reserve(before->height);
        for (;;)
        {
            while (before != after)
            {
                if (!before || !after) return false;
                if (before->entry != after->entry && (Compare{}(before->entry->first, after->entry->first)
                    || Compare{}(after->entry->first, before->entry->first))) return false;
                path.emplace_back(before, after);
                before = before->left.get();
                after = after->left.get();
            }
            if (path.empty()) return true;
            before = path.back().first;
            after = path.back().second;
            path.pop_back();
            if (before->entry != after->entry
                && !visitor(static_cast<const value_type&>(*before->entry), static_cast<const value_type&>(*after->entry)))
                return false;
            before = before->right.get();
            after = after->right.get();
        }
    }

    const_iterator begin() const
    {
        const_iterator result;
        result.PushLeft(root_.get());
        return result;
    }

    const_iterator end() const noexcept { return {}; }
    const_iterator cbegin() const { return begin(); }
    const_iterator cend() const noexcept { return end(); }

    const_iterator find(const Key& key) const
    {
        const_iterator result;
        const Node* node = root_.get();
        while (node != nullptr)
        {
            if (Compare{}(key, node->entry->first))
            {
                result.path_.push_back(node);
                node = node->left.get();
            }
            else if (Compare{}(node->entry->first, key))
            {
                node = node->right.get();
            }
            else
            {
                result.path_.push_back(node);
                return result;
            }
        }
        return end();
    }

    const Value* get(const Key& key) const
    {
        const Node* node = FindNode(key);
        return node == nullptr ? nullptr : &node->entry->second;
    }

    size_type count(const Key& key) const
    {
        return FindNode(key) == nullptr ? 0 : 1;
    }

    const Value& at(const Key& key) const
    {
        const Value* value = get(key);
        if (value == nullptr) throw std::out_of_range("OrderedSharedMap::at");
        return *value;
    }

    Value& at(const Key& key)
    {
        if (FindNode(key) == nullptr)
        {
            throw std::out_of_range("OrderedSharedMap::at");
        }
        return MutableValue(root_, key);
    }

    Value& operator[](const Key& key)
    {
        if (FindNode(key) == nullptr)
        {
            Insert(root_, std::make_shared<value_type>(key, Value{}));
            ++size_;
        }
        return MutableValue(root_, key);
    }

    template <class Mapped>
    std::pair<const_iterator, bool> emplace(const Key& key, Mapped&& value)
    {
        if (FindNode(key) != nullptr) return {find(key), false};
        Insert(root_, std::make_shared<value_type>(
            key, std::forward<Mapped>(value)));
        ++size_;
        return {find(key), true};
    }

    template <class Mapped>
    std::pair<const_iterator, bool> insert_or_assign(const Key& key, Mapped&& value)
    {
        if (FindNode(key) == nullptr)
            return emplace(key, std::forward<Mapped>(value));
        auto entry = std::make_shared<value_type>(key, std::forward<Mapped>(value));
        const Key& storedKey = entry->first;
        Replace(root_, std::move(entry));
        return {find(storedKey), false};
    }

    size_type erase(const Key& key)
    {
        if (FindNode(key) == nullptr) return 0;
        Erase(root_, key);
        --size_;
        return 1;
    }

    void clear() noexcept
    {
        root_.reset();
        size_ = 0;
    }

private:
    template <class Visitor>
    static void InspectNode(const NodePtr& node, bool inheritedShared, Visitor& visitor)
    {
        if (!node) return;
        const bool shared = inheritedShared || node.use_count() > 1;
        InspectNode(node->left, shared, visitor);
        visitor(static_cast<const value_type&>(*node->entry), SharedMapStorageEntry{
            sizeof(Node), sizeof(value_type), shared,
            shared || node->entry.use_count() > 1
        });
        InspectNode(node->right, shared, visitor);
    }

    const Node* FindNode(const Key& key) const
    {
        const Node* node = root_.get();
        while (node != nullptr)
        {
            if (Compare{}(key, node->entry->first))
                node = node->left.get();
            else if (Compare{}(node->entry->first, key))
                node = node->right.get();
            else
                return node;
        }
        return nullptr;
    }

    static void Detach(NodePtr& node)
    {
        if (node.use_count() != 1) node = std::make_shared<Node>(*node);
    }

    static int Height(const NodePtr& node) noexcept
    {
        return node ? node->height : 0;
    }

    static void UpdateHeight(Node& node) noexcept
    {
        node.height = 1 + std::max(Height(node.left), Height(node.right));
    }

    static void RotateLeft(NodePtr& node)
    {
        Detach(node->right);
        NodePtr promoted = std::move(node->right);
        node->right = std::move(promoted->left);
        UpdateHeight(*node);
        promoted->left = std::move(node);
        UpdateHeight(*promoted);
        node = std::move(promoted);
    }

    static void RotateRight(NodePtr& node)
    {
        Detach(node->left);
        NodePtr promoted = std::move(node->left);
        node->left = std::move(promoted->right);
        UpdateHeight(*node);
        promoted->right = std::move(node);
        UpdateHeight(*promoted);
        node = std::move(promoted);
    }

    static void Balance(NodePtr& node)
    {
        UpdateHeight(*node);
        const int balance = Height(node->left) - Height(node->right);
        if (balance > 1)
        {
            if (Height(node->left->left) < Height(node->left->right))
            {
                Detach(node->left);
                RotateLeft(node->left);
            }
            RotateRight(node);
        }
        else if (balance < -1)
        {
            if (Height(node->right->right) < Height(node->right->left))
            {
                Detach(node->right);
                RotateRight(node->right);
            }
            RotateLeft(node);
        }
    }

    static Value& MutableValue(NodePtr& node, const Key& key)
    {
        Detach(node);
        if (Compare{}(key, node->entry->first))
            return MutableValue(node->left, key);
        if (Compare{}(node->entry->first, key))
            return MutableValue(node->right, key);
        if (node->entry.use_count() != 1)
        {
            node->entry = std::make_shared<value_type>(*node->entry);
        }
        return node->entry->second;
    }

    static void Replace(NodePtr& node, std::shared_ptr<value_type> entry)
    {
        Detach(node);
        if (Compare{}(entry->first, node->entry->first))
            Replace(node->left, std::move(entry));
        else if (Compare{}(node->entry->first, entry->first))
            Replace(node->right, std::move(entry));
        else
            node->entry = std::move(entry);
    }

    static void Insert(NodePtr& node, std::shared_ptr<value_type> entry)
    {
        if (!node)
        {
            node = std::make_shared<Node>();
            node->entry = std::move(entry);
            return;
        }
        Detach(node);
        if (Compare{}(entry->first, node->entry->first))
            Insert(node->left, std::move(entry));
        else
            Insert(node->right, std::move(entry));
        Balance(node);
    }

    static std::shared_ptr<value_type> RemoveFirst(NodePtr& node)
    {
        Detach(node);
        if (!node->left)
        {
            auto entry = node->entry;
            NodePtr replacement = std::move(node->right);
            node = std::move(replacement);
            return entry;
        }
        auto entry = RemoveFirst(node->left);
        Balance(node);
        return entry;
    }

    static void Erase(NodePtr& node, const Key& key)
    {
        Detach(node);
        if (Compare{}(key, node->entry->first))
            Erase(node->left, key);
        else if (Compare{}(node->entry->first, key))
            Erase(node->right, key);
        else if (node->left && node->right)
            node->entry = RemoveFirst(node->right);
        else
        {
            NodePtr replacement = node->left
                ? std::move(node->left) : std::move(node->right);
            node = std::move(replacement);
            return;
        }
        Balance(node);
    }

    NodePtr root_;
    size_type size_ = 0;
};

}
