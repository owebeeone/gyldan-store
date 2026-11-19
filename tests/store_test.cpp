#include <array>
#include <atomic>
#include <cstring>
#include <memory>
#include <new>
#include <thread>
#include <type_traits>
#include <utility>
#include <gyldan/testing/reason.h>
#include <gyldan/testing/worlds.h>
#include <gyldan/store/testing/allocation_conformance.h>
#include <gyldan/store/testing/copying_conformance.h>
#include <gyldan/store/testing/shared_store.h>
#include "allocation_probe.h"

namespace gs = gyldan::store;
namespace gb = gyldan::base;
namespace gt = gyldan::testing;

template <class S> struct Node {
    static constexpr gs::ObjectType store_type = gs::ObjectType::named("node");
    typename S::template stored_ref<Node> next;
    typename S::template stored_fixed_ref<std::byte> bytes;
    gb::Fixed<gb::WireU64> value{};
    typename S::template stored_ref<Node> children[3];
};

namespace gyldan::store {
template <class S>
struct ObjectLayout<::Node<S>, S> : MemberLayout<::Node<S>, S, &::Node<S>::next, &::Node<S>::bytes,
                                                 &::Node<S>::value, &::Node<S>::children> {};
} // namespace gyldan::store

struct PlainWorld : gs::BasicWorld<gs::PlainStore> {
    static constexpr std::string_view name = "Plain";
};

struct CheckedWorld : gs::BasicWorld<gs::TestStore> {
    static constexpr std::string_view name = "Checked";
};

using Worlds = gt::WorldList<PlainWorld, CheckedWorld>;

// An external allocation-only facade: no copied-reference aliases at all.
struct FixedOnly {
    using Inner = gs::PlainStore;
    using transaction = Inner::transaction;
    using published = Inner::published;
    using byte_count = Inner::byte_count;
    using byte_offset = Inner::byte_offset;
    using alignment = Inner::alignment;
    using transaction_number = Inner::transaction_number;
    using object_type = Inner::object_type;
    static constexpr gs::Checking checking = Inner::checking;
    template <class T> using fixed_ref = Inner::fixed_ref<T>;
    template <class T> using stored_fixed_ref = Inner::stored_fixed_ref<T>;
    Inner inner;

    published latest() const {
        return inner.latest();
    }

    transaction begin() {
        return inner.begin();
    }

    published publish(transaction &&tx) {
        return inner.publish(std::move(tx));
    }

    void abandon(transaction &&tx) {
        inner.abandon(std::move(tx));
    }
};

struct FixedWorld : gs::BasicWorld<FixedOnly> {
    static constexpr std::string_view name = "FixedOnly";
};

static_assert(gs::AllocationStore<FixedOnly> && !gs::CopyingStore<FixedOnly>);
static_assert(gs::StoreWorld<FixedWorld>);
static_assert(gs::HeldValue<FixedOnly::fixed_ref<std::byte>, FixedOnly>);
static_assert(!gs::HeldValue<gs::PlainStore::ref<std::byte>, FixedOnly>);
static_assert(gs::HeldValue<gb::Fixed<gb::WireU64>, FixedOnly>);

struct SharedWorld : gs::BasicWorld<gs::testing::SharedStore> {
    static constexpr std::string_view name = "Shared";
};

static_assert(gs::AllocationStore<SharedWorld::store> && !gs::CopyingStore<SharedWorld::store>);
using AllocationWorlds = gt::WorldList<PlainWorld, CheckedWorld, FixedWorld, SharedWorld>;

namespace gyldan::store::testing {
INSTANTIATE_TYPED_TEST_SUITE_P(Providers, AllocationConformance, ::AllocationWorlds,
                               gt::WorldNames);
INSTANTIATE_TYPED_TEST_SUITE_P(Providers, CopyingConformance, ::Worlds, gt::WorldNames);
} // namespace gyldan::store::testing

template <class World> class Fields : public ::testing::Test {};

GYLDAN_WORLD_TESTS(Fields, Worlds);

TYPED_TEST(Fields, ReferencesArraysPreparedWritesAndClone) {
    using S = typename TypeParam::store;
    using N = Node<S>;
    using Ref = typename S::template ref<N>;
    static_assert(sizeof(typename S::template stored_ref<N>) == 8);
    static_assert(sizeof(typename S::template stored_fixed_ref<N>) == 8);
    static_assert(!std::is_copy_constructible_v<typename S::template stored_ref<N>>);
    static_assert(!gb::StoreObject<Ref>);
    static_assert(gb::StoreObject<N>);
    static_assert(std::same_as<gs::Held<S, Ref>, typename S::template stored_ref<N>>);
    S store;
    auto tx = store.begin();
    Ref target;
    auto holder = Ref::create(tx, [&](N &object) {
        target = Ref::create(tx, [](N &child) { child.value = std::uint64_t{99}; }).ref;
        object.next.store(tx, target);
    });
    holder.object.slot(&N::children).element(gs::ElementIndex::of(2)).store(target);
    auto prepared = holder.object.slot(&N::next).prepare(Ref::null());
    std::move(prepared).install();
    EXPECT_TRUE(holder.ref.read(tx).next.load(tx).is_null());
    holder.object.slot(&N::next).store(target);
    auto original = store.publish(std::move(tx));
    EXPECT_EQ(holder.ref.read(original).next.read(original).value.value(), 99U);
    auto writer = store.begin();
    holder.ref.write(writer).slot(&N::next).store(Ref::null());
    EXPECT_TRUE(holder.ref.read(writer).next.load(writer).is_null());
    EXPECT_EQ(holder.ref.read(writer).children[2].read(writer).value.value(), 99U);
    EXPECT_EQ(holder.ref.read(original).next.load(original), target);
    using Fixed = typename S::template fixed_ref<N>;
    auto copied = Fixed::copy(writer, holder.ref.read(original));
    EXPECT_EQ(std::memcmp(copied.ref.read(writer), &holder.ref.read(original), sizeof(N)), 0);
    EXPECT_EQ(copied.ref.read(writer)->next.read(writer).value.value(), 99U);
}

struct Item {
    static constexpr gs::ObjectType store_type = gs::ObjectType::named("item");
    gb::Fixed<gb::WireU64> value{};
};

struct WrongTag {
    static constexpr auto store_type = gs::ObjectType::named("wrong");
    gb::Fixed<gb::WireU64> value{};
};

struct WrongSize {
    static constexpr auto store_type = Item::store_type;
    gb::Fixed<gb::WireU64> values[2]{};
};

using Checked = gs::TestStore;
using CheckedRef = Checked::ref<Item>;
using CheckedBytes = Checked::fixed_ref<std::byte>;
using gt::reason_of;

struct FallibleLayoutItem {
    static constexpr gs::ObjectType store_type = gs::ObjectType::named("fallible");
    gb::Fixed<gb::WireU64> value{};
};

namespace gyldan::store {
template <class S> struct ObjectLayout<::FallibleLayoutItem, S> {
    static inline bool fail_construct = false;
    static inline bool fail_clone = false;
    static inline typename S::transaction *allocate_in = nullptr;

    static void construct(ObjectMemory<::FallibleLayoutItem> memory) {
        if (std::exchange(fail_construct, false)) {
            throw std::bad_alloc();
        }
        allocate_during_preparation();
        std::construct_at(LayoutAccess::address(memory));
    }

    static void clone(ObjectMemory<::FallibleLayoutItem> memory,
                      const ::FallibleLayoutItem &source) {
        if (std::exchange(fail_clone, false)) {
            throw std::bad_alloc();
        }
        allocate_during_preparation();
        std::construct_at(LayoutAccess::address(memory), source);
    }

  private:
    static void allocate_during_preparation() {
        if (auto *tx = std::exchange(allocate_in, nullptr)) {
            using Bytes = typename S::template fixed_ref<std::byte>;
            (void)Bytes::allocate(*tx, base::ByteCount::of<::FallibleLayoutItem>(),
                                  base::Alignment::word());
        }
    }
};
} // namespace gyldan::store

template <class World> class LayoutRefusal : public ::testing::Test {};

GYLDAN_WORLD_TESTS(LayoutRefusal, Worlds);

TYPED_TEST(LayoutRefusal, SameWriterAllocationDuringPreparationIsRefused) {
    using S = typename TypeParam::store;
    using Item = FallibleLayoutItem;
    using Layout = gs::ObjectLayout<Item, S>;
    using Copied = typename S::template ref<Item>;
    using Fixed = typename S::template fixed_ref<Item>;

    const auto size = gb::ByteCount::of<Item>();
    const auto capacity = gb::ByteCount::bytes(2 * sizeof(Item));
    S store(gs::AllocationLimits::bounded(size, capacity));
    S other;
    auto tx = store.begin();
    auto other_tx = other.begin();
    const Item source{gb::Fixed<gb::WireU64>{std::uint64_t{42}}};

    Layout::allocate_in = &tx;
    EXPECT_EQ(reason_of(&gs::InvalidTransaction::fault, [&] { Copied::create(tx, [](Item &) {}); }),
              gs::TransactionFault::allocation_in_progress);
    Layout::allocate_in = &tx;
    EXPECT_EQ(reason_of(&gs::InvalidTransaction::fault, [&] { Fixed::copy(tx, source); }),
              gs::TransactionFault::allocation_in_progress);
    if constexpr (S::checking == gs::Checking::checked) {
        EXPECT_TRUE(store.image().empty());
    }

    // The refused layout does not consume placement and does not leave the guard set.
    Layout::allocate_in = &other_tx;
    const auto created = Copied::create(tx, [](Item &object) { object.value = 17U; });
    const auto copied = Fixed::copy(tx, source);
    EXPECT_EQ(created.ref.read(tx).value.value(), 17U);
    EXPECT_EQ(copied.ref.read(tx)->value.value(), 42U);
    if constexpr (S::checking == gs::Checking::checked) {
        const auto image = store.image();
        ASSERT_EQ(image.size(), 2U);
        EXPECT_EQ(image[0].position, gb::ByteOffset::zero());
        EXPECT_EQ(image[1].position, gb::ByteOffset::at(sizeof(Item)));
        EXPECT_EQ(other.image().size(), 1U);
    }
}

TYPED_TEST(LayoutRefusal, RetriedCreationKeepsPlacementAndStoredIdentities) {
    using S = typename TypeParam::store;
    using Item = FallibleLayoutItem;
    using Copied = typename S::template ref<Item>;
    using Fixed = typename S::template fixed_ref<Item>;

    struct Links {
        typename S::template stored_ref<Item> copied;
        typename S::template stored_fixed_ref<Item> fixed;
    };

    using Holder = typename S::template fixed_ref<Links>;
    const auto limits = gs::AllocationLimits::bounded(
        gb::ByteCount::of<Links>(), gb::ByteCount::bytes(2 * sizeof(Item) + sizeof(Links)));

    S control(limits);
    auto baseline = control.begin();
    const auto expected_fixed = Fixed::create(baseline).ref;
    const auto expected_copied = Copied::create(baseline, [](Item &) {}).ref;
    const auto expected = Holder::create(baseline, [&](Links &links) {
                              links.fixed.store(baseline, expected_fixed);
                              links.copied.store(baseline, expected_copied);
                          }).ref;

    S store(limits);
    auto tx = store.begin();
    gs::ObjectLayout<Item, S>::fail_construct = true;
    EXPECT_EQ(reason_of(&gs::AllocationRefused::fault, [&] { Fixed::create(tx); }),
              gs::AllocationFault::no_room);
    const auto fixed = Fixed::create(tx).ref;
    gs::ObjectLayout<Item, S>::fail_construct = true;
    EXPECT_EQ(reason_of(&gs::AllocationRefused::fault, [&] { Copied::create(tx, [](Item &) {}); }),
              gs::AllocationFault::no_room);
    const auto copied = Copied::create(tx, [](Item &) {}).ref;
    const auto actual = Holder::create(tx, [&](Links &links) {
                            links.fixed.store(tx, fixed);
                            links.copied.store(tx, copied);
                        }).ref;

    EXPECT_EQ(std::memcmp(actual.read(tx), expected.read(baseline), sizeof(Links)), 0);
}

TYPED_TEST(LayoutRefusal, FixedCopyLeavesSourceAndRoomForRetry) {
    using S = typename TypeParam::store;
    using Item = FallibleLayoutItem;
    using Fixed = typename S::template fixed_ref<Item>;

    const auto size = gb::ByteCount::of<Item>();
    S store(gs::AllocationLimits::bounded(size, size));
    auto tx = store.begin();
    Item source{gb::Fixed<gb::WireU64>{std::uint64_t{42}}};
    gs::ObjectLayout<Item, S>::fail_clone = true;
    EXPECT_EQ(reason_of(&gs::AllocationRefused::fault, [&] { Fixed::copy(tx, source); }),
              gs::AllocationFault::no_room);
    EXPECT_EQ(source.value.value(), 42U);
    const auto copied = Fixed::copy(tx, source);
    EXPECT_EQ(copied.ref.read(tx)->value.value(), 42U);
}

TYPED_TEST(LayoutRefusal, FirstWriteKeepsSourceVersionAndRoomForRetry) {
    using S = typename TypeParam::store;
    using Item = FallibleLayoutItem;
    using Ref = typename S::template ref<Item>;

    const auto size = gb::ByteCount::of<Item>();
    const auto limits = gs::AllocationLimits::bounded(size, gb::ByteCount::bytes(2 * sizeof(Item)));
    S store(limits);
    auto tx = store.begin();
    const auto ref = Ref::create(tx, [](Item &object) { object.value = std::uint64_t{42}; }).ref;
    const auto published = store.publish(std::move(tx));
    auto writer = store.begin();
    gs::ObjectLayout<Item, S>::fail_clone = true;
    EXPECT_EQ(reason_of(&gs::AllocationRefused::fault, [&] { ref.write(writer); }),
              gs::AllocationFault::no_room);
    EXPECT_EQ(&ref.read(writer), &ref.read(published));
    ref.write(writer).with_object([](Item &object) { object.value = std::uint64_t{53}; });
    EXPECT_EQ(ref.read(writer).value.value(), 53U);
    EXPECT_EQ(ref.read(published).value.value(), 42U);
}

TEST(ObjectTypes, AcceptedNamesAndAllRefusals) {
    constexpr auto tag = gs::ObjectType::named("leaf");
    EXPECT_EQ(gb::NumberAccess::raw(tag), 0x6c656166U);
    EXPECT_NE(tag, gs::ObjectType::none());
    EXPECT_EQ(reason_of(&gs::InvalidObjectType::fault, [] { gs::ObjectType::named(""); }),
              gs::ObjectTypeFault::empty_name);
    EXPECT_EQ(reason_of(&gs::InvalidObjectType::fault, [] { gs::ObjectType::named("123456789"); }),
              gs::ObjectTypeFault::name_too_long);
    EXPECT_EQ(reason_of(&gs::InvalidObjectType::fault,
                        [] { gs::ObjectType::named(std::string_view("a\0b", 3)); }),
              gs::ObjectTypeFault::zero_in_name);
    using Tiny = gs::BasicTransactionNumber<std::uint8_t>;
    const auto last = gb::NumberAccess::make<Tiny>(255);
    EXPECT_EQ(reason_of(&gs::InvalidTransaction::fault, [&] { last.next(); }),
              gs::TransactionFault::number_exhausted);
}

TEST(Checking, ReasonsLifetimeAndDomain) {
    Checked store;
    Checked other;
    auto tx = store.begin();
    EXPECT_EQ(reason_of(&gs::InvalidTransaction::fault, [&] { store.begin(); }),
              gs::TransactionFault::writer_active);
    auto made = CheckedRef::create(tx, [](Item &) {});
    EXPECT_EQ(reason_of(&gs::InvalidReference::fault, [&] { CheckedRef::null().read(tx); }),
              gs::ReferenceFault::null_reference);
    EXPECT_EQ(reason_of(&gs::InvalidReference::fault, [&] { CheckedRef::null().write(tx); }),
              gs::ReferenceFault::null_reference);
    EXPECT_EQ(reason_of(&gs::InvalidReference::fault, [&] { made.ref.as<WrongTag>().read(tx); }),
              gs::ReferenceFault::other_type);
    EXPECT_EQ(reason_of(&gs::InvalidReference::fault, [&] { made.ref.as<WrongSize>().read(tx); }),
              gs::ReferenceFault::other_size);
    auto other_tx = other.begin();
    EXPECT_EQ(reason_of(&gs::InvalidReference::fault, [&] { made.ref.read(other_tx); }),
              gs::ReferenceFault::wrong_transaction);
    EXPECT_EQ(reason_of(&gs::InvalidTransaction::fault, [&] { other.publish(std::move(tx)); }),
              gs::TransactionFault::wrong_store);
    auto slot = made.object.slot(&Item::value);
    store.publish(std::move(tx));
    EXPECT_EQ(
        reason_of(&gs::InvalidReference::fault, [&] { made.object.with_object([](Item &) {}); }),
        gs::ReferenceFault::used_after_transaction);
    EXPECT_EQ(
        reason_of(&gs::InvalidReference::fault, [&] { slot.prepare(gb::Fixed<gb::WireU64>{}); }),
        gs::ReferenceFault::used_after_transaction);
    EXPECT_EQ(reason_of(&gs::InvalidTransaction::fault, [&] { made.ref.read(tx); }),
              gs::TransactionFault::not_open);
}

TEST(Checking, StoredHolderOwnershipAndAbortedEpoch) {
    using N = Node<Checked>;
    using NR = Checked::ref<N>;
    Checked store;
    auto tx = store.begin();
    auto holder = NR::create(tx, [](N &) {});
    Checked::stored_ref<N> stack_field;
    EXPECT_EQ(reason_of(&gs::InvalidReference::fault, [&] { stack_field.store(tx, holder.ref); }),
              gs::ReferenceFault::holder_not_own);
    auto abandoned = holder.ref;
    auto lease = holder.object;
    store.abandon(std::move(tx));
    auto replacement = store.begin();
    NR::create(replacement, [](N &) {});
    EXPECT_EQ(reason_of(&gs::InvalidReference::fault, [&] { abandoned.read(replacement); }),
              gs::ReferenceFault::no_object);
    EXPECT_EQ(reason_of(&gs::InvalidReference::fault, [&] { lease.with_object([](N &) {}); }),
              gs::ReferenceFault::used_after_transaction);
}

TEST(Checking, AllocationFaultsPlacementAndFailedFirstCopy) {
    Checked store(
        gs::AllocationLimits::bounded(gb::ByteCount::bytes(128), gb::ByteCount::bytes(512)));
    auto tx = store.begin();
    EXPECT_EQ(reason_of(&gs::AllocationRefused::fault,
                        [&] {
                            CheckedBytes::allocate(tx, gb::ByteCount::zero(),
                                                   gb::Alignment::word());
                        }),
              gs::AllocationFault::zero_size);
    EXPECT_EQ(reason_of(&gs::AllocationRefused::fault,
                        [&] {
                            CheckedBytes::allocate(tx, gb::ByteCount::bytes(129),
                                                   gb::Alignment::word());
                        }),
              gs::AllocationFault::too_large);
    EXPECT_EQ(reason_of(&gs::AllocationRefused::fault,
                        [&] {
                            CheckedBytes::allocate(tx, gb::ByteCount::bytes(1),
                                                   gb::Alignment::bytes(8192));
                        }),
              gs::AllocationFault::alignment_too_large);
    auto first = CheckedRef::create(tx, [](Item &object) { object.value = std::uint64_t{12}; });
    auto before = store.publish(std::move(tx));
    auto writer = store.begin();
    store.fail_creation(gs::CreationOrdinal::of(1));
    const auto image = store.image();
    EXPECT_EQ(reason_of(&gs::AllocationRefused::fault, [&] { first.ref.write(writer); }),
              gs::AllocationFault::no_room);
    EXPECT_EQ(store.image(), image);
    EXPECT_EQ(&first.ref.read(writer), &first.ref.read(before));
    store.clear_failure();
    store.set_copy_placement(gs::CopyPlacement::relocate);
    first.ref.write(writer).with_object([](Item &object) { object.value = std::uint64_t{33}; });
    EXPECT_NE(&first.ref.read(writer), &first.ref.read(before));
    first.ref.write(writer);
    EXPECT_EQ(gb::NumberAccess::raw(store.counts(Item::store_type).first_copies), 1U);
    EXPECT_EQ(gb::NumberAccess::raw(store.counts(Item::store_type).repeated_writes), 1U);
    EXPECT_EQ(gb::NumberAccess::raw(store.image().back().position), sizeof(Item));
    store.set_no_room(gs::Availability::no_room);
    EXPECT_EQ(reason_of(&gs::AllocationRefused::fault,
                        [&] { CheckedRef::create(writer, [](Item &) {}); }),
              gs::AllocationFault::no_room);
    store.set_no_room(gs::Availability::available);
    EXPECT_EQ(first.ref.read(before).value.value(), 12U);
}

TEST(Checking, CapacityAndAlignmentAreLogical) {
    Checked store(gs::AllocationLimits::bounded(gb::ByteCount::bytes(1), gb::ByteCount::bytes(1)));
    auto tx = store.begin();
    CheckedBytes::allocate(tx, gb::ByteCount::bytes(1), gb::Alignment::word());
    EXPECT_EQ(reason_of(&gs::AllocationRefused::fault,
                        [&] {
                            CheckedBytes::allocate(tx, gb::ByteCount::bytes(1),
                                                   gb::Alignment::word());
                        }),
              gs::AllocationFault::no_room);
    Checked aligned;
    auto aligned_tx = aligned.begin();
    auto bytes =
        CheckedBytes::allocate(aligned_tx, gb::ByteCount::bytes(21), gb::Alignment::bytes(4096));
    EXPECT_EQ(reinterpret_cast<std::uintptr_t>(bytes.ref.read_bytes(aligned_tx).data()) % 4096, 0U);
}

TEST(Checking, FixedVisibilityAndOwnership) {
    using Fixed = Checked::fixed_ref<Item>;
    Checked store;
    const auto before = store.latest();
    auto tx = store.begin();
    auto made = Fixed::create(tx);
    EXPECT_EQ(reason_of(&gs::InvalidReference::fault, [&] { made.ref.read(before); }),
              gs::ReferenceFault::no_object);
    auto view = store.publish(std::move(tx));
    auto next = store.begin();
    EXPECT_EQ(reason_of(&gs::InvalidReference::fault, [&] { made.ref.write(next); }),
              gs::ReferenceFault::holder_not_own);
    EXPECT_EQ(made.ref.read(view)->value.value(), 0U);
}

TEST(Transactions, InitializerFailureMoveAndAutomaticAbandon) {
    Checked store;
    {
        auto tx = store.begin();
        EXPECT_THROW(CheckedRef::create(tx,
                                        [](Item &) {
                                            const volatile bool reject = true;
                                            if (reject) {
                                                throw std::runtime_error("initializer");
                                            }
                                        }),
                     std::runtime_error);
        auto moved = std::move(tx);
        auto made = CheckedRef::create(moved, [](Item &) {});
        EXPECT_EQ(made.ref.read(moved).value.value(), 0U);
    }
    auto fresh = store.begin();
    EXPECT_EQ(fresh.number(), gs::TransactionNumber::initial().next());
}

TEST(Snapshots, ConcurrentReaderAndWriter) {
    Checked store;
    auto tx = store.begin();
    auto ref = CheckedRef::create(tx, [](Item &object) { object.value = std::uint64_t{5}; }).ref;
    auto snapshot = store.publish(std::move(tx));
    std::atomic<bool> correct{true};
    std::thread reader([&] {
        for (unsigned iteration = 0; iteration < 12000; ++iteration) {
            if (ref.read(snapshot).value.value() != 5) {
                correct.store(false, std::memory_order_relaxed);
            }
        }
    });
    for (unsigned iteration = 0; iteration < 40; ++iteration) {
        auto writer = store.begin();
        ref.write(writer).with_object([](Item &object) { object.value = std::uint64_t{6}; });
        store.publish(std::move(writer));
    }
    reader.join();
    EXPECT_TRUE(correct.load());
    EXPECT_EQ(store.trace().completeness, gs::TraceCompleteness::truncated);
}

struct ObservedMemory {
    static inline bool refuse = false;

    static std::byte *allocate(gb::ByteCount bytes, gb::Alignment alignment) {
        if (refuse) {
            throw std::bad_alloc();
        }
        return gs::HostMemory::allocate(bytes, alignment);
    }

    static void deallocate(std::byte *pointer, gb::ByteCount bytes,
                           gb::Alignment alignment) noexcept {
        gs::HostMemory::deallocate(pointer, bytes, alignment);
    }
};

TEST(Snapshots, SuccessfulReadDoesNotAllocateOrAdmitPayload) {
    using S = gs::BasicStore<gs::Checking::checked, ObservedMemory>;
    using N = Node<S>;
    using NR = S::ref<N>;
    S store;
    auto tx = store.begin();
    auto target = NR::create(tx, [](N &node) { node.value = std::uint64_t{63}; });
    auto holder = NR::create(tx, [&](N &node) { node.next.store(tx, target.ref); });
    auto published = store.publish(std::move(tx));
    ObservedMemory::refuse = true;
    bool correct = true;
    begin_allocation_probe();
    for (unsigned index = 0; index < 10000; ++index) {
        const auto &node = holder.ref.read(published);
        auto reference = gs::read_held<S, NR>(published, node.next);
        if (reference.read(published).value.value() != 63) {
            correct = false;
        }
    }
    const auto count = end_allocation_probe();
    ObservedMemory::refuse = false;
    EXPECT_TRUE(correct);
    EXPECT_EQ(count, gt::AttemptCount::of(0));
}

TEST(Checking, MemoryPolicyFailurePreservesPlacementAndBinding) {
    using S = gs::BasicStore<gs::Checking::checked, ObservedMemory>;
    S store;
    auto tx = store.begin();
    ObservedMemory::refuse = true;
    EXPECT_EQ(
        reason_of(&gs::AllocationRefused::fault, [&] { S::ref<Item>::create(tx, [](Item &) {}); }),
        gs::AllocationFault::no_room);
    ObservedMemory::refuse = false;
    const auto first = S::ref<Item>::create(tx, [](Item &) {});
    EXPECT_EQ(gb::NumberAccess::raw(store.image().front().position), 0U);
    const auto published = store.publish(std::move(tx));
    auto writer = store.begin();
    ObservedMemory::refuse = true;
    EXPECT_EQ(reason_of(&gs::AllocationRefused::fault, [&] { first.ref.write(writer); }),
              gs::AllocationFault::no_room);
    ObservedMemory::refuse = false;
    EXPECT_EQ(&first.ref.read(writer), &first.ref.read(published));
}

struct FlatRecord {
    static constexpr auto store_type = Item::store_type;
    gb::Fixed<gb::WireU64> words[8]{};
};

struct alignas(64) AlignedRecord {
    static constexpr auto store_type = Item::store_type;
    gb::Fixed<gb::WireU64> words[8]{};
};

TEST(Checking, AlignmentReasonIsSeparateFromSizeAndType) {
    Checked store;
    auto tx = store.begin();
    const auto ref = Checked::ref<FlatRecord>::create(tx, [](FlatRecord &) {}).ref;
    EXPECT_EQ(reason_of(&gs::InvalidReference::fault, [&] { ref.as<AlignedRecord>().read(tx); }),
              gs::ReferenceFault::other_alignment);
}

TEST(Checking, DeterministicImagesAndStoredWordOrder) {
    auto populate = [](Checked &store) {
        using N = Node<Checked>;
        auto tx = store.begin();
        const auto target = Checked::ref<N>::create(tx, [](N &) {}).ref;
        const auto holder =
            Checked::ref<N>::create(tx, [&](N &node) { node.next.store(tx, target); }).ref;
        const auto &field = holder.read(tx).next;
        const auto *encoded = reinterpret_cast<const std::byte *>(&field);
        for (std::size_t byte = 0; byte < sizeof(field) - 1; ++byte) {
            EXPECT_EQ(encoded[byte], std::byte{0});
        }
        EXPECT_EQ(encoded[sizeof(field) - 1], std::byte{1});
        EXPECT_EQ(holder.read(tx).bytes.load(tx), Checked::fixed_ref<std::byte>::null());
        auto published = store.publish(std::move(tx));
        auto writer = store.begin();
        holder.write(writer).slot(&N::next).store(Checked::ref<N>::null());
        auto copy = Checked::fixed_ref<N>::copy(writer, holder.read(published));
        EXPECT_EQ(std::memcmp(copy.ref.read(writer), &holder.read(published), sizeof(N)), 0);
        store.publish(std::move(writer));
    };
    Checked left;
    Checked right;
    populate(left);
    populate(right);
    EXPECT_EQ(left.image(), right.image());
}

// This provider has no heap-store epoch, block or object directory. It proves
// the common lease/slot machinery uses only the provider-owned context seam.
struct IndependentLeaseProvider {
    struct lease_context {
        const bool *alive;

        void validate() const {
            if (!*alive) {
                throw gs::InvalidReference(gs::ReferenceFault::used_after_transaction);
            }
        }

        template <class Value> void validate_assignment(const Value &) const {}

        void assigned(const void *) const noexcept {}
    };
};

TEST(Providers, LeaseContextIsSubstitutable) {
    bool alive = true;
    Item object;
    auto lease = gs::LeaseAccess::object<Item, IndependentLeaseProvider>({&alive}, &object);
    auto slot = lease.slot(&Item::value);
    gb::Fixed<gb::WireU64> value{};
    value = std::uint64_t{34};
    std::move(slot.prepare(value)).install();
    EXPECT_EQ(object.value.value(), 34U);
    alive = false;
    EXPECT_EQ(reason_of(&gs::InvalidReference::fault, [&] { lease.with_object([](Item &) {}); }),
              gs::ReferenceFault::used_after_transaction);
}

TEST(Checking, AbandonRestoresAllocationCursorAndCountsByteWrites) {
    Checked store;
    auto tx = store.begin();
    CheckedRef::create(tx, [](Item &) {});
    store.publish(std::move(tx));
    auto abandoned = store.begin();
    CheckedBytes::allocate(abandoned, gb::ByteCount::bytes(57), gb::Alignment::word());
    store.abandon(std::move(abandoned));
    auto replacement = store.begin();
    auto bytes =
        CheckedBytes::allocate(replacement, gb::ByteCount::bytes(3), gb::Alignment::word());
    EXPECT_EQ(gb::NumberAccess::raw(store.image().back().position), sizeof(Item));
    bytes.ref.write_bytes(replacement).with_bytes([](auto span) { span.front() = std::byte{9}; });
    EXPECT_EQ(gb::NumberAccess::raw(store.counts(gs::ObjectType::none()).write_requests), 1U);
    EXPECT_EQ(bytes.ref.read_bytes(replacement).front(), std::byte{9});
}
