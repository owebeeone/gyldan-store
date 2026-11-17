#pragma once

#include <array>
#include <cstddef>
#include <functional>
#include <memory>
#include <type_traits>
#include <utility>
#include <gyldan/store/layout.h>

namespace gyldan::store::testing {
namespace shared_detail {
inline constexpr std::size_t storage_alignment = 4096;
inline constexpr unsigned page_shift = 12;
} // namespace shared_detail

// Heap-only lifetime support. This is deliberately NOT the persistent
// StoreObject constraint; a nontrivial destructor is permitted here.
template <class T>
concept NoVtableOrVirtualBase = !std::is_polymorphic_v<T> && std::is_standard_layout_v<T>;

template <NoVtableOrVirtualBase T> class SharedObject {
    static_assert(std::is_nothrow_destructible_v<T>, "SharedObject destructors must not throw");

    struct Control {
        // A separate aligned page also lets the checking binding locate a
        // stored field's holder without scanning an allocation registry.
        static constexpr std::size_t alignment = alignof(T) > shared_detail::storage_alignment
                                                     ? alignof(T)
                                                     : shared_detail::storage_alignment;
        static constexpr std::size_t storage_size = ((sizeof(T) - 1) / alignment + 1) * alignment;
        alignas(alignment) std::array<std::byte, storage_size> storage{};

        template <class Construct> explicit Control(Construct &&construct) {
            std::invoke(std::forward<Construct>(construct),
                        LayoutAccess::memory<T>(storage.data()));
        }

        ~Control() {
            std::destroy_at(address());
        }

        Control(const Control &) = delete;
        Control &operator=(const Control &) = delete;

        T *address() noexcept {
            return std::launder(reinterpret_cast<T *>(storage.data()));
        }
    };

    std::shared_ptr<Control> control_;

    explicit SharedObject(std::shared_ptr<Control> control) noexcept
        : control_(std::move(control)) {}

    template <class Construct> static SharedObject build(Construct &&construct) {
        return SharedObject(std::make_shared<Control>(std::forward<Construct>(construct)));
    }

  public:
    template <class... Args> static SharedObject make(Args &&...args) {
        return build([&](ObjectMemory<T> memory) {
            std::construct_at(LayoutAccess::address(memory), std::forward<Args>(args)...);
        });
    }

    template <class S>
    static SharedObject construct_layout()
        requires base::StoreObject<T>
    {
        return build([](ObjectMemory<T> memory) { ObjectLayout<T, S>::construct(memory); });
    }

    template <class S>
    static SharedObject clone_layout(const T &source)
        requires base::StoreObject<T>
    {
        return build([&](ObjectMemory<T> memory) { ObjectLayout<T, S>::clone(memory, source); });
    }

    T *get() const noexcept {
        return control_->address();
    }

    std::shared_ptr<T> share() const noexcept {
        return std::shared_ptr<T>(control_, get());
    }
};
} // namespace gyldan::store::testing

namespace gyldan::base {
template <class T> struct holds_no_address<store::testing::SharedObject<T>> : std::false_type {};
} // namespace gyldan::base
