#pragma once

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <gyldan/base/store_object.h>

namespace gyldan::store {
struct LayoutAccess;

template <class T> class ObjectMemory {
    friend struct LayoutAccess;
    void *address_;

    explicit ObjectMemory(void *address) noexcept : address_(address) {}
};

// The named boundary at which providers and object-layout specializations
// establish C++ lifetimes. It is not a structure's mutable-access interface.
struct LayoutAccess {
    template <class T> static ObjectMemory<T> memory(void *address) noexcept {
        return ObjectMemory<T>(address);
    }

    template <class T> static T *address(ObjectMemory<T> memory) noexcept {
        return static_cast<T *>(memory.address_);
    }

    template <class Field>
    static void clone_field(Field &destination, const Field &source) noexcept {
        if constexpr (requires { destination.clone_word(source); }) {
            destination.clone_word(source);
        } else if constexpr (std::is_array_v<Field>) {
            for (std::size_t index = 0; index < std::extent_v<Field>; ++index) {
                clone_field(destination[index], source[index]);
            }
        } else {
            static_assert(std::is_trivially_copyable_v<Field>);
            std::memcpy(std::addressof(destination), std::addressof(source), sizeof(Field));
        }
    }
};

template <class T, class S> struct ObjectLayout {
    static void construct(ObjectMemory<T> memory) {
        static_assert(base::StoreObject<T>);
        std::construct_at(LayoutAccess::address(memory));
    }

    static void clone(ObjectMemory<T> memory, const T &source) {
        static_assert(
            base::StoreObject<T> && std::is_trivially_copyable_v<T>,
            "Nontrivial stored fields need an explicit ObjectLayout (MemberLayout is available)");
        std::memcpy(static_cast<void *>(LayoutAccess::address(memory)), std::addressof(source),
                    sizeof(T));
    }
};

// Opt-in layout for records with noncopyable stored references. List every
// nonoverlapping member, including arrays. Construct each subobject lawfully,
// then clone fields and padding independently; never byte-copy a nontrivial T.
template <class T, class S, auto... Members> struct MemberLayout {
    static void construct(ObjectMemory<T> memory) {
        ObjectLayout<T, void>::construct(memory);
    }

    static void clone(ObjectMemory<T> memory, const T &source) {
        construct(memory);
        T *destination = LayoutAccess::address(memory);
        (LayoutAccess::clone_field(destination->*Members, source.*Members), ...);

        struct Region {
            std::size_t first;
            std::size_t last;
        };

        const auto *origin = reinterpret_cast<const std::byte *>(std::addressof(source));
        auto *target = reinterpret_cast<std::byte *>(destination);
        std::array<Region, sizeof...(Members)> regions{Region{
            static_cast<std::size_t>(
                reinterpret_cast<const std::byte *>(std::addressof(source.*Members)) - origin),
            static_cast<std::size_t>(
                reinterpret_cast<const std::byte *>(std::addressof(source.*Members)) - origin) +
                sizeof(source.*Members)}...};
        std::sort(regions.begin(), regions.end(),
                  [](Region left, Region right) { return left.first < right.first; });
        std::size_t cursor = 0;
        for (const Region region : regions) {
            if (region.first < cursor) {
                throw std::logic_error("overlapping MemberLayout members");
            }
            std::memcpy(target + cursor, origin + cursor, region.first - cursor);
            cursor = region.last;
        }
        std::memcpy(target + cursor, origin + cursor, sizeof(T) - cursor);
    }
};
} // namespace gyldan::store
