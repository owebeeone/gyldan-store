#pragma once

#include <cstdint>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <gyldan/base/byte_quantity.h>

namespace gyldan::store {

enum class Checking { unchecked, checked };
enum class Removal { removed, absent };
enum class Availability { available, no_room };
enum class CopyPlacement { ordinary, relocate };
enum class ReferenceFault {
    null_reference,
    no_object,
    other_type,
    other_size,
    holder_not_own,
    used_after_transaction,
    wrong_transaction,
    other_alignment
};
enum class AllocationFault { zero_size, too_large, alignment_too_large, no_room };
enum class TransactionFault {
    writer_active,
    wrong_store,
    not_open,
    number_exhausted,
    allocation_in_progress
};
enum class ObjectTypeFault { empty_name, name_too_long, zero_in_name };

template <class Reason> class Fault : public std::logic_error {
  public:
    explicit Fault(Reason reason)
        : std::logic_error("gyldan-store contract refused"), reason_(reason) {}

    Reason fault() const noexcept {
        return reason_;
    }

  private:
    Reason reason_;
};

using InvalidReference = Fault<ReferenceFault>;
using AllocationRefused = Fault<AllocationFault>;
using InvalidTransaction = Fault<TransactionFault>;
using InvalidObjectType = Fault<ObjectTypeFault>;

class ObjectType : public base::TypedNumber<ObjectType, std::uint64_t> {
  public:
    static constexpr ObjectType none() noexcept {
        return ObjectType(0);
    }

    static constexpr ObjectType named(std::string_view name) {
        if (name.empty()) {
            throw InvalidObjectType(ObjectTypeFault::empty_name);
        }
        if (name.size() > sizeof(std::uint64_t)) {
            throw InvalidObjectType(ObjectTypeFault::name_too_long);
        }
        std::uint64_t word = 0;
        for (const char character : name) {
            const auto byte = static_cast<unsigned char>(character);
            if (byte == 0) {
                throw InvalidObjectType(ObjectTypeFault::zero_in_name);
            }
            word = (word << 8) | byte;
        }
        return ObjectType(word);
    }

    constexpr bool is_none() const noexcept {
        return raw() == 0;
    }

  private:
    friend struct base::NumberAccess;

    constexpr explicit ObjectType(std::uint64_t value) noexcept : TypedNumber(value) {}

    static constexpr ObjectType from_representation(std::uint64_t value) noexcept {
        return ObjectType(value);
    }
};

template <base::UnsignedRepresentation R>
class BasicTransactionNumber : public base::TypedNumber<BasicTransactionNumber<R>, R> {
  public:
    static constexpr BasicTransactionNumber initial() noexcept {
        return BasicTransactionNumber(0);
    }

    constexpr BasicTransactionNumber next() const {
        if (this->raw() == std::numeric_limits<R>::max()) {
            throw InvalidTransaction(TransactionFault::number_exhausted);
        }
        return BasicTransactionNumber(static_cast<R>(this->raw() + R{1}));
    }

  private:
    friend struct base::NumberAccess;

    constexpr explicit BasicTransactionNumber(R value) noexcept
        : base::TypedNumber<BasicTransactionNumber<R>, R>(value) {}

    static constexpr BasicTransactionNumber from_representation(R value) noexcept {
        return BasicTransactionNumber(value);
    }
};

using TransactionNumber = BasicTransactionNumber<std::uint64_t>;

template <class Tag> class Quantity : public base::TypedNumber<Quantity<Tag>, std::uint64_t> {
  public:
    static constexpr Quantity of(std::uint64_t count) noexcept {
        return Quantity(count);
    }

  private:
    friend struct base::NumberAccess;

    constexpr explicit Quantity(std::uint64_t value) noexcept
        : base::TypedNumber<Quantity<Tag>, std::uint64_t>(value) {}

    static constexpr Quantity from_representation(std::uint64_t value) noexcept {
        return of(value);
    }
};
using ElementIndex = Quantity<struct ElementIndexTag>;
using CreationOrdinal = Quantity<struct CreationOrdinalTag>;
using OperationCount = Quantity<struct OperationCountTag>;

struct AllocationLimits {
    base::ByteCount largest_object;
    base::ByteCount capacity;

    static constexpr AllocationLimits host() noexcept {
        return {base::ByteCount::bytes(std::numeric_limits<std::size_t>::max()),
                base::ByteCount::bytes(std::numeric_limits<std::size_t>::max())};
    }

    static constexpr AllocationLimits bounded(base::ByteCount largest,
                                              base::ByteCount capacity) noexcept {
        return {largest, capacity};
    }
};

struct Counters {
    OperationCount reads = OperationCount::of(0);
    OperationCount write_requests = OperationCount::of(0);
    OperationCount first_copies = OperationCount::of(0);
    OperationCount repeated_writes = OperationCount::of(0);
    OperationCount creation_attempts = OperationCount::of(0);
    OperationCount creations = OperationCount::of(0);
    OperationCount removal_requests = OperationCount::of(0);
    OperationCount removals = OperationCount::of(0);
    OperationCount assignments = OperationCount::of(0);
};
} // namespace gyldan::store
