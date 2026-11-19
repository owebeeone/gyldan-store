# Store API contract

Status: 16 November 2026. Names, signatures and lifetime rules for the first
ordinary-memory implementations. This resolves older examples in REQUIREMENTS.md
and DESIGN.md. See VALIDATION.md for tested scope; production provider integration
is separate. The object-type name domain was accepted by the owner on this date.

17 November addition: `FieldSlot::member(Member Owner::*)` derives a validated
slot for a subfield of a class-valued field. It preserves the original lease
context and requires Owner to be exactly the containing field type. This lets
a composed stored-root/reference facade prepare its private fields through
the ordinary Store tokens; it exposes no mutable address or new write path.

## Relationship to the macOS reference implementation

Keep the existing `read`, `write`, `create`, `remove`, `load`, `store`, `as`,
`is_null` and `null` vocabulary. Keep zero-null stored words, stable copied
references, snapshot-selected reads, first-write copying, zero-filled creation
and fixed byte-for-byte copying. Segment pointers remain a valid provider's
implementation; generic headers obtain their types from S and name no segment.

Required changes are limited to these boundaries:

| Reference implementation | Selected generic contract | Reason |
| --- | --- | --- |
| Concrete Snapshot/Commit and SegmentPtr types | Associated types of S | STORE-1/2; permit plain and generations-backed stores |
| Copied read returns `const T&` | Keep `const T&` | The published/open borrow lifetimes are already specified by STORE-15 |
| Fixed read returns `const T*` | Keep `const T*`, null for a null fixed reference | STORE-14; preserve ordinary in-place reading |
| Mutable `T&` result | `WriteLease<T, S>` with scoped mutable access | Supported checked accesses must diagnose stale transaction use under STORE-23 |
| Stored `load()` / `store(ref)` | `load(tx)` / `store(tx, ref)` | STORE-6/22 and checked transaction/holder validation |
| Remove absent object throws | Return `Removal::absent` | STORE-25; null copied-reference removal still throws |
| Concrete object-ID accessor | Provider-specific; not required by generic references | Structures must not depend on a reference's representation |

Read-only access does not acquire a mandatory callback or read-lease wrapper.
Do not add that deviation to the old read API merely for symmetry with writes.
There are no parallel `readonly`/`writable` or `get`/`assign` spellings in the
selected API. Those earlier examples map to `read`/`write` and `load`/`store`.

## Store vocabulary

Namespace: `gyldan::store`. S is the supplied store/traits facade and has:

```cpp
S::transaction                       // move-only open writer, readable while active
S::published                         // copyable immutable snapshot handle
S::byte_count                        // gyldan::base::ByteCount
S::byte_offset                       // gyldan::base::ByteOffset
S::alignment                         // gyldan::base::Alignment
S::transaction_number                // gyldan::store::TransactionNumber
S::object_type                       // gyldan::store::ObjectType
S::template fixed_ref<T>
S::template stored_fixed_ref<T>
S::checking                          // static constexpr store::Checking
// CopyingStore additionally supplies:
S::template ref<T>
S::template stored_ref<T>
```

`Checking` has `unchecked` and `checked` cases. All production providers use
the same store-owned `TransactionNumber` type; it provides `initial()` and a
checked `next()`, comparison, and no public raw integer accessor. Packing and
test inspection use base's named number-access route. A private narrow-number
unit fixture may test exhaustion without changing the production alias.

Both transaction types expose `TransactionNumber number() const`. Published
number access is nonthrowing; a moved/closed writer reports `not_open`.
Transaction lifetime identity is separate from its candidate number. A moved,
published or abandoned open transaction cannot be reused. Its destruction
abandons an active transaction without throwing; explicit `abandon` remains
available for deterministic lifecycle tests. Publication failure leaves the
transaction active and the last published state unchanged.

`AllocationStore<S>` requires the fixed capability only. `CopyingStore<S>`
extends it with copied references. Capability concepts do not require
begin/publish/latest methods: those belong to the test world's lifecycle
adapter, so a generations adapter can supply them without polluting structure
algorithms. Naming a reference family never requires T to be complete; access
and creation operations impose base's StoreObject constraint when instantiated.

The reusable heap-only `testing::SharedStore` supplies an independent checked
AllocationStore binding. Its runtime references use shared ownership and are
not literal types; generic structures must not require constexpr runtime
reference construction. Stored fixed references remain eight-byte zero-null
big-endian IDs, and persistent payloads retain StoreObject restrictions.
`testing::SharedObject<T>` separately tests heap-only constructors/nontrivial
nonthrowing destructors under NoVtableOrVirtualBase; it is not a stored payload.

## Copied runtime reference

The following declarations describe `S::ref<T>`. `transaction` and `published`
are S's associated types. Provider-private representation is omitted.

```cpp
constexpr ref() noexcept;                  // null
static constexpr ref null() noexcept;
constexpr bool is_null() const noexcept;
friend constexpr bool operator==(ref, ref) noexcept;
template<class U> constexpr typename S::template ref<U> as() const noexcept;

const T& read(const published&) const;
const T& read(const transaction&) const;
WriteLease<T, S> write(transaction&) const;

template<class Initialise>
    requires std::invocable<Initialise&, T&>
static Created<ref, T, S> create(transaction&, Initialise&&);

Removal remove(transaction&) const;
```

`read` and `write` refuse null or no-object with separate named reasons.
`write` installs one copy on the first request in this open transaction;
subsequent requests select the same copy. `remove` does not mutate the runtime
reference value. A non-null reference whose object is already absent returns
`Removal::absent` and makes no change; null removal raises `null_reference`.

Creation reserves storage/bookkeeping, zero-fills, establishes T's lifetime,
calls the initializer, and only then exposes the identity and write lease.
Initializer failure exposes no identity. The initializer may initialize the
object and its fields through the transaction; it must not publish, abandon,
remove its own candidate, or escape a mutable native alias. The callback's
return value is ignored, as with the reference implementation.

Types used for copied objects declare `static constexpr ObjectType store_type`.
Changing reference type with `as<U>` preserves identity, does not resolve an
object and does not bypass later checked type/extent validation.

## Stored references

`S::stored_ref<T>` and `S::stored_fixed_ref<T>` each occupy exactly eight bytes,
have a valid all-zero null representation, and delete ordinary copy/move
construction and assignment. Typed object cloning uses the binding's explicit
layout protocol instead. File-capable providers use the required big-endian
word; generic structures cannot access the representation.

Declarations for a stored copied reference:

```cpp
stored_ref() noexcept = default;
stored_ref(const stored_ref&) = delete;
stored_ref& operator=(const stored_ref&) = delete;

typename S::template ref<T> load(const published&) const;
typename S::template ref<T> load(const transaction&) const;
void store(transaction&, typename S::template ref<T>);
void clear(transaction&);

const T& read(const published&) const;
const T& read(const transaction&) const;
WriteLease<T, S> write(transaction&) const;
```

The stored fixed form has the corresponding `fixed_ref<T>` load/store and
`const T*` read results. `clear(tx)` means `store(tx, null())`. These operations
take transactions even when they only extract the word. `load` does not resolve
the referenced target or admit a segment. Checked extraction may reject an
invalid transaction/holder, so the generic signature is not unconditionally
`noexcept`. Once a provider has already checked the context, its private raw
word extraction can remain nonthrowing.

`store` and `clear` require the holder to be owned by that open transaction.
The binding finds/verifies the holder before changing the word. Creating a
target and assigning it are separate operations; the old speculative stored
`create`/`remove` conveniences are not part of the baseline contract. In
particular, removing an absent object must not unexpectedly clear a holder.

Runtime references may carry checking-only domain metadata. An eight-byte
stored reference does not acquire a hidden domain field; loading it interprets
the word in the holder's store. Conformance does not demand impossible origin
recovery from a bare ID word.

`fixed_ref<std::byte>` is an opaque allocation handle, including variable-size
byte allocations and erased typed allocations. Assigning such a reference
checks identity/domain/visibility rather than requiring a one-byte extent.
Subsequent typed access still performs exact type/extent checks.

## Fixed runtime reference and allocation results

Declarations for `S::fixed_ref<T>`:

```cpp
constexpr fixed_ref() noexcept;
static constexpr fixed_ref null() noexcept;
constexpr bool is_null() const noexcept;
friend constexpr bool operator==(fixed_ref, fixed_ref) noexcept;
template<class U> constexpr typename S::template fixed_ref<U> as() const noexcept;

const T* read(const published&) const;
const T* read(const transaction&) const;
WriteLease<T, S> write(transaction&) const;

static Created<fixed_ref, T, S> create(transaction&);
template<class Initialise>
    requires std::invocable<Initialise&, T&>
static Created<fixed_ref, T, S> create(transaction&, Initialise&&);
static Created<fixed_ref, T, S> copy(transaction&, const T& source);
```

Fixed null reads return a null address. Non-null reads return immutable data;
checked providers also refuse a reference created after the supplied view.
Fixed `write` is allowed only in the creating open transaction and refuses a
null reference. Fixed references have no remove operation. `copy` creates a new
fixed allocation equal in every byte, including padding and stored words;
source lifetime/visibility must be valid for the operation. Fixed typed access
is constrained by StoreObject without universally requiring a copied-object
type tag; byte allocations must remain usable as byte allocations.

For `S::fixed_ref<std::byte>` only:

```cpp
static AllocatedBytes<S> allocate(transaction&, typename S::byte_count, typename S::alignment);
std::span<const std::byte> read_bytes(const published&) const;
std::span<const std::byte> read_bytes(const transaction&) const;
ByteWriteLease<S> write_bytes(transaction&) const;
```

`read_bytes` reports the allocation's requested logical extent, not alignment
padding. A null fixed byte reference returns an empty view. Allocating zero
bytes remains an error; an empty view does not denote a zero-sized allocation.

Named result types:

```cpp
template<class Ref, class T, class S>
struct Created { Ref ref; WriteLease<T, S> object; };

template<class S>
struct AllocatedBytes {
    typename S::template fixed_ref<std::byte> ref;
    ByteWriteLease<S> object;
    typename S::byte_count size;
};

enum class Removal { removed, absent };
```

Retain generic helper spellings `read_object(view, fixed_ref)`,
`make_object<T>(tx)` and `copy_object(tx, const T&)` for fixed allocation. They
forward to the associated fixed reference operations, without naming a segment
pointer or generation. `read_object` returns `const T*`, preserving null.

## Mutable leases and prepared field writes

`WriteLease<T, S>` is a freely movable/copyable runtime access token, not stored
payload. No conversion, dereference or arrow operator exposes a mutable T.

The common helper is independent of the heap binding: providers supply
`S::lease_context` with `validate()`, `validate_assignment(value)` and nonthrowing
`assigned(field)`, and construct leases through the named `LeaseAccess`
boundary. No generic lease names the plain store's block/directory/epoch types.

```cpp
template<class F>
    requires std::same_as<std::invoke_result_t<F&, T&>, void>
void with_object(F&&) const;

template<class Field>
FieldSlot<S, Field> slot(Field T::* member) const;
```

Every supported checked lease operation validates the store/transaction,
object/version lifetime, type, extent and ownership. `with_object` supplies T&
only during the callback. The callback must not retain/return a mutable alias,
finish the transaction, remove/replace that object, or otherwise invalidate the
lease. Native C++ cannot prevent arbitrary captured pointer escapes; source
checks/review enforce that precondition, not a false claim of complete runtime
memory interception. Const read borrows retain STORE-15's existing lifetimes.

`ByteWriteLease<S>::with_bytes(F)` similarly supplies a temporary
`std::span<std::byte>` to a void-returning callback. It has no implicit mutable
span conversion. It provides the allocation's requested extent and applies the
same lifetime and no-escape rules.

`FieldSlot<S, Field>` represents a member within a validated write lease.
For a fixed array member it provides `element(ElementIndex)` returning the
element slot; bounds are checked during preparation. `ElementIndex` is a local
typed quantity using base's number-access conventions. This covers node arrays
without publishing an untyped mutable address.

For a scalar/stored-reference field, the slot's `value_type` is the corresponding
runtime value from the central held-value policy. Operations are:

```cpp
void store(const value_type&) const;       // checked immediate assignment
PreparedWrite<S, Field> prepare(const value_type&) const;
```

Preparation checks destination and target, captures the new value and completes
all fallible work. `PreparedWrite<S, Field>` is move-only and exposes:

```cpp
void install() && noexcept;
```

Installation consumes the prepared token and performs no allocation, resolution,
user callback or throwing check. Its explicit precondition is that its validated
transaction, holder version and field remain alive and unchanged since
preparation. Do not publish/abandon, remove/replace the holder, or reassign the
same field between preparation and installation. Violating that token protocol
is invalid caller behaviour; it is not an ordinary operation promised a named
exception from a `noexcept` install. Stale ordinary lease/slot preparation is
checked and refused normally. There is no generic savepoint or new transactional
batch manager in this API.

## Held values and object layout

Keep these template parameter orders consistently:

```cpp
HeldValue<Value, S>              // acceptance concept
Held<S, Value>
ReadValue<S, Value>
```

`ValueBinding<Value, S>` supplies held/read types and a read hook. Providers
specialize it, `RuntimeReferenceFamily` and `FieldValue` for their own reference
families. Recognize references before PlainValue. A runtime fixed reference maps to its
stored fixed form; a runtime copied reference maps to its stored copied form
only on CopyingStore. PlainValue maps to itself. Reading plain data returns
`const Value&` in place; reading a held reference returns its runtime form by
value. The operation is `read_held<S, Value>(tx, held)` and is not generically
`noexcept` because checked context validation can fail. Writing goes through
the holder's `FieldSlot::store` or `prepare`; structures do not invent another
held-value codec.

`ObjectLayout<T, S>` is the named customization for a binding that needs explicit
lifetime establishment/field cloning for a StoreObject. Its selected hooks are
`static void construct(ObjectMemory<T>)` and
`static void clone(ObjectMemory<T>, const T&)`. `ObjectMemory<T>` is a typed
uninitialized-storage token made by the provider; native address access is
confined to the provider's named `LayoutAccess` implementation boundary.
Hooks run during fallible preparation before registration/version installation.
They must establish valid T/subobject lifetimes and preserve deterministic
representations. The fixed-copy path must satisfy exact byte equality too.
PlainStore and TestStore refuse an allocation reentering the same writer
during this preparation. The caller's initializer runs after preparation and
may still create more objects in the same writer.
Provide a lawful default for supported trivial types; require a specialization
only when a default cannot meet those rules. Base's StoreObject rule is not
redefined, and no universal per-object schema is added merely for convenience.

## Store lifecycle and reusable test world

`PlainStore` and `TestStore` are concrete facades over the same behaviour with
different compile-time checking policies. Each exposes:

```cpp
explicit PlainStore(AllocationLimits = AllocationLimits::host());
published latest() const;
transaction begin();
published publish(transaction&&);
void abandon(transaction&&);
byte_count largest_object() const noexcept;
```

`AllocationLimits::bounded(largest_object, capacity)` accepts two named byte
counts. `host()` selects documented representable host limits; physical
exhaustion is `no_room`, not an invented additional maximum-object refusal.
No default numeric capacity is frozen by this API. Beginning with a writer
already active is a named state error. Failed publication consumes neither the
writer nor the old published state. Published transactions and their payload
borrows remain valid while the store and selected published transaction live.

The normative StoreWorld operations are static adapters:

```cpp
using store = /* AllocationStore facade */;
static std::unique_ptr<store> make_store();
static store::published latest(const store&);
static store::transaction begin(store&);
static store::published publish(store&, store::transaction&&);
static void abandon(store&, store::transaction&&);
```

`StoreWorld<World>` checks those exact result types and AllocationStore. Copying
conformance additionally requires CopyingStore; allocation-only providers are
never required to fabricate copied references. Factory ownership keeps a
nonmovable store at a stable runtime address and does not enter stored data.

Export GoogleTest typed-test patterns `AllocationConformance<World>` and
`CopyingConformance<World>` in the corresponding `gyldan/store/testing/` headers.
External worlds instantiate the exported patterns using GoogleTest's normal
typed-test mechanism. The suites use only the public capability/world contract.
TestStore-only counters/fault controls are exercised in separate tests, never
required of another provider's StoreWorld.

## Errors and test controls

Select `InvalidReference::fault()` returning `ReferenceFault` with cases
`null_reference`, `no_object`, `other_type`, `other_size`, `holder_not_own`,
`used_after_transaction`, `wrong_transaction`, and `other_alignment`.
Type identity is checked before extent, so a matching tag with wrong size
reports `other_size`. Failed borrowed mutable access reports lifetime failure
before any dereference.

`AllocationRefused::fault()` returns exactly STORE-29's `zero_size`, `too_large`,
`alignment_too_large`, or `no_room`. Arithmetic/transaction-number exhaustion
is not silently folded into these cases. `InvalidTransaction::fault()` has
`writer_active`, `wrong_store`, `not_open`, and `number_exhausted`. Reentering
a PlainStore or TestStore writer's allocation preparation reports
`allocation_in_progress`. Checked quantity arithmetic retains base's
existing overflow reason. Provider admission
exceptions pass through unchanged; no file-specific exception type is imported.

TestStore adds these administration operations:

```cpp
void fail_creation(CreationOrdinal);
void clear_failure() noexcept;
void set_no_room(Availability) noexcept;
void set_copy_placement(CopyPlacement) noexcept;
Counters counts(ObjectType) const noexcept;
CanonicalImage image() const;
CallTrace trace() const;
```

CreationOrdinal counts allocation
attempts starting at one from the point the schedule is armed, including fixed
copy and the first copied write. `Availability` is `available`/`no_room`;
`CopyPlacement` is `ordinary`/`relocate`. Counts distinguish attempts/successes
and payload copies from private metadata allocation. `Counters` has typed
members `reads`, `write_requests`, `first_copies`, `repeated_writes`,
`creation_attempts`, `creations`, `removal_requests`, `removals`, and
`assignments`. Counter quantity types use the base access convention; no public
integer getters are introduced. Counters are cumulative for one store lifetime;
arming a failure schedule resets its private attempt ordinal, not these totals.
`CanonicalImage` owns logical allocation records and their canonical byte
payloads, excluding native addresses/bookkeeping. `CallTrace` owns typed
operation records in deterministic call order, including outcomes. They are
detached snapshots and may allocate to construct. The in-memory trace retains
the first 4096 operations in a preallocated buffer and reports
`TraceCompleteness::truncated` on overflow, keeping successful reads allocation
free. Inspect diagnostics only while calls are quiescent. Inspection counts no logical
structure operation. These types are test administration, not structure inputs.

## Object-type name domain

The public spelling is fixed as `ObjectType::named(std::string_view)`,
`ObjectType::none()`, `is_none()`, and equality. T's copied-object declaration is
`static constexpr ObjectType store_type = ObjectType::named("leaf");`.

The accepted name domain is one to eight **nonzero bytes**, using
the macOS reference implementation's existing shift-by-eight/append packing. This preserves ordinary
name identities. It excludes the old collisions between a name and the same
name with leading zero bytes, and excludes names mapping to reserved zero.
`ObjectTypeFault` has `zero_in_name` beside `empty_name` and
`name_too_long`; constant-evaluated invalid names fail at compile time. Runtime
invalid names raise `InvalidObjectType` with the corresponding reason. Name
length counts bytes, not Unicode code points. No hash, registration table or
larger stored word is introduced. STORE-18 records this accepted domain.

## Implementation acceptance

First compile one fixed-only and one copying external world against these
signatures, including incomplete self-reference types and node array slots.
Exercise snapshot reads, repeated same-transaction writes, checked stale access,
transaction-aware stored assignment, prepared installation, absent removal,
fixed null reads, lawful fixed copies, exception propagation and every named
allocation refusal. Inspect dependency includes to keep only base in production.
Provider integration can reveal a necessary contract amendment; document it
explicitly rather than retaining parallel API spellings or importing concrete
generation types into the generic interface.
