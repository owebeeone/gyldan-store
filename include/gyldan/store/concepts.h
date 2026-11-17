#pragma once
#include <memory>
#include <utility>
#include <gyldan/store/types.h>

namespace gyldan::store {
template <class S>
concept AllocationStore = requires {
    typename S::transaction;
    typename S::published;
    typename S::byte_count;
    typename S::byte_offset;
    typename S::alignment;
    typename S::transaction_number;
    typename S::object_type;
    typename S::template fixed_ref<std::byte>;
    typename S::template stored_fixed_ref<std::byte>;
    { S::checking } -> std::convertible_to<Checking>;
};
template <class S>
concept CopyingStore = AllocationStore<S> && requires {
    typename S::template ref<std::byte>;
    typename S::template stored_ref<std::byte>;
};
template <class World>
concept StoreWorld = AllocationStore<typename World::store> &&
                     requires(typename World::store &store, const typename World::store &observed,
                              typename World::store::transaction &&tx) {
                         {
                             World::make_store()
                         } -> std::same_as<std::unique_ptr<typename World::store>>;
                         {
                             World::latest(observed)
                         } -> std::same_as<typename World::store::published>;
                         {
                             World::begin(store)
                         } -> std::same_as<typename World::store::transaction>;
                         {
                             World::publish(store, std::move(tx))
                         } -> std::same_as<typename World::store::published>;
                         { World::abandon(store, std::move(tx)) } -> std::same_as<void>;
                     };

template <class S> struct BasicWorld {
    using store = S;

    static std::unique_ptr<S> make_store() {
        return std::make_unique<S>();
    }

    static typename S::published latest(const S &store) {
        return store.latest();
    }

    static typename S::transaction begin(S &store) {
        return store.begin();
    }

    static typename S::published publish(S &store, typename S::transaction &&tx) {
        return store.publish(std::move(tx));
    }

    static void abandon(S &store, typename S::transaction &&tx) {
        store.abandon(std::move(tx));
    }
};
} // namespace gyldan::store
