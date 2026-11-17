#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>

namespace gyldan::store::detail {
// Private, fixed-depth metadata lookup. Readers do no allocation, locking,
// rehashing or container search. Nodes live until the owning store dies.
// This is not the production object-table/radix-map provider.
template <class Value> class Directory {
    static constexpr unsigned digit_bits = 4;
    static constexpr unsigned last_shift = 60;
    static constexpr std::uint64_t mask = 15;

    struct Node {
        std::array<std::atomic<Node *>, 16> children{};
        std::array<std::atomic<Value *>, 16> values{};

        ~Node() {
            for (auto &child : children) {
                delete child.load(std::memory_order_relaxed);
            }
        }
    };

    Node root_;

  public:
    Directory() = default;
    Directory(const Directory &) = delete;
    Directory &operator=(const Directory &) = delete;

    void prepare(std::uint64_t key) {
        Node *node = &root_;
        for (unsigned shift = last_shift; shift != 0; shift -= digit_bits) {
            auto &link = node->children[static_cast<std::size_t>((key >> shift) & mask)];
            Node *next = link.load(std::memory_order_acquire);
            if (next == nullptr) {
                auto candidate = std::make_unique<Node>();
                next = candidate.release();
                link.store(next, std::memory_order_release);
            }
            node = next;
        }
    }

    void install(std::uint64_t key, Value *value) noexcept {
        Node *node = &root_;
        for (unsigned shift = last_shift; shift != 0; shift -= digit_bits) {
            node = node->children[static_cast<std::size_t>((key >> shift) & mask)].load(
                std::memory_order_acquire);
        }
        node->values[static_cast<std::size_t>(key & mask)].store(value, std::memory_order_release);
    }

    Value *find(std::uint64_t key) const noexcept {
        const Node *node = &root_;
        for (unsigned shift = last_shift; shift != 0; shift -= digit_bits) {
            node = node->children[static_cast<std::size_t>((key >> shift) & mask)].load(
                std::memory_order_acquire);
            if (node == nullptr) {
                return nullptr;
            }
        }
        return node->values[static_cast<std::size_t>(key & mask)].load(std::memory_order_acquire);
    }
};
} // namespace gyldan::store::detail
