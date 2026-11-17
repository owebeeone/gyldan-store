#pragma once
#include <cstring>
#include <gtest/gtest.h>
#include <gyldan/store/store.h>
#include <gyldan/testing/reason.h>

namespace gyldan::store::testing {
struct AllocationRecord {
    static constexpr ObjectType store_type = ObjectType::named("alloc");
    base::Fixed<base::WireU64> value{};
};

template <class World> class AllocationConformance : public ::testing::Test {
    static_assert(StoreWorld<World>);
};

TYPED_TEST_SUITE_P(AllocationConformance);

TYPED_TEST_P(AllocationConformance, ZeroCreationCopyAndNull) {
    using W = TypeParam;
    using S = typename W::store;
    using Ref = typename S::template fixed_ref<AllocationRecord>;
    auto store = W::make_store();
    auto tx = W::begin(*store);
    auto created = Ref::create(tx);
    EXPECT_EQ(created.ref.read(tx)->value.value(), 0U);
    EXPECT_EQ(Ref::null().read(tx), nullptr);
    created.object.with_object([](auto &object) { object.value = std::uint64_t{42}; });
    auto duplicate = Ref::copy(tx, *created.ref.read(tx));
    EXPECT_NE(duplicate.ref.read(tx), created.ref.read(tx));
    EXPECT_EQ(std::memcmp(duplicate.ref.read(tx), created.ref.read(tx), sizeof(AllocationRecord)),
              0);
    auto view = W::publish(*store, std::move(tx));
    EXPECT_EQ(created.ref.read(view)->value.value(), 42U);
    EXPECT_EQ(duplicate.ref.read(view)->value.value(), 42U);
}

TYPED_TEST_P(AllocationConformance, BytesAndRollback) {
    using W = TypeParam;
    using S = typename W::store;
    using Bytes = typename S::template fixed_ref<std::byte>;
    auto store = W::make_store();
    auto tx = W::begin(*store);
    auto bytes = Bytes::allocate(tx, base::ByteCount::bytes(19), base::Alignment::bytes(64));
    ASSERT_EQ(bytes.ref.read_bytes(tx).size(), 19U);
    for (const auto byte : bytes.ref.read_bytes(tx)) {
        EXPECT_EQ(byte, std::byte{});
    }
    bytes.object.with_bytes([](auto span) { span.back() = std::byte{37}; });
    auto published = W::publish(*store, std::move(tx));
    auto discarded = W::begin(*store);
    Bytes::allocate(discarded, base::ByteCount::bytes(91), base::Alignment::word());
    W::abandon(*store, std::move(discarded));
    EXPECT_EQ(bytes.ref.read_bytes(published).back(), std::byte{37});
    EXPECT_TRUE(Bytes::null().read_bytes(published).empty());
}

TYPED_TEST_P(AllocationConformance, NamedAllocationRefusals) {
    using W = TypeParam;
    using S = typename W::store;
    using Bytes = typename S::template fixed_ref<std::byte>;
    auto store = W::make_store();
    auto tx = W::begin(*store);
    EXPECT_EQ(gyldan::testing::reason_of(
                  &AllocationRefused::fault,
                  [&] { Bytes::allocate(tx, base::ByteCount::zero(), base::Alignment::word()); }),
              AllocationFault::zero_size);
    EXPECT_EQ(gyldan::testing::reason_of(&AllocationRefused::fault,
                                         [&] {
                                             Bytes::allocate(tx, base::ByteCount::bytes(1),
                                                             base::Alignment::bytes(8192));
                                         }),
              AllocationFault::alignment_too_large);
    auto bytes = Bytes::allocate(tx, base::ByteCount::bytes(1), base::Alignment::bytes(4096));
    EXPECT_EQ(reinterpret_cast<std::uintptr_t>(bytes.ref.read_bytes(tx).data()) % 4096, 0U);
}

struct PaddedRecord {
    std::byte prefix{};
    base::Fixed<base::WireU64> value{};
};

TYPED_TEST_P(AllocationConformance, CopyPreservesPadding) {
    using W = TypeParam;
    using S = typename W::store;
    using Ref = typename S::template fixed_ref<PaddedRecord>;
    auto store = W::make_store();
    auto tx = W::begin(*store);
    auto source = Ref::create(tx);
    source.object.with_object([](PaddedRecord &record) {
        auto *bytes = reinterpret_cast<std::byte *>(&record);
        for (std::size_t offset = sizeof(record.prefix); offset < offsetof(PaddedRecord, value);
             ++offset) {
            bytes[offset] = std::byte{0x7a};
        }
    });
    auto copy = Ref::copy(tx, *source.ref.read(tx));
    EXPECT_EQ(std::memcmp(copy.ref.read(tx), source.ref.read(tx), sizeof(PaddedRecord)), 0);
}

template <class S> struct ByteHolder {
    typename S::template stored_fixed_ref<std::byte> bytes;
};

TYPED_TEST_P(AllocationConformance, StoredByteAllocationRoundTrip) {
    using W = TypeParam;
    using S = typename W::store;
    using Bytes = typename S::template fixed_ref<std::byte>;
    using Holder = typename S::template fixed_ref<ByteHolder<S>>;
    auto store = W::make_store();
    auto tx = W::begin(*store);
    auto bytes = Bytes::allocate(tx, base::ByteCount::bytes(19), base::Alignment::word());
    bytes.object.with_bytes([](auto span) { span.back() = std::byte{47}; });
    auto holder = Holder::create(tx, [&](auto &object) { object.bytes.store(tx, bytes.ref); });
    auto view = W::publish(*store, std::move(tx));
    auto loaded = holder.ref.read(view)->bytes.load(view);
    EXPECT_EQ(loaded, bytes.ref);
    EXPECT_EQ(loaded.read_bytes(view).size(), 19U);
    EXPECT_EQ(loaded.read_bytes(view).back(), std::byte{47});
}

REGISTER_TYPED_TEST_SUITE_P(AllocationConformance, ZeroCreationCopyAndNull, BytesAndRollback,
                            NamedAllocationRefusals, CopyPreservesPadding,
                            StoredByteAllocationRoundTrip);
} // namespace gyldan::store::testing
