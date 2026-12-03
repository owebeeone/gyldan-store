# gyldan-store

Header-only C++23 storage contract, ordinary-memory PlainStore, instrumented
TestStore and reusable GoogleTest conformance suites. Production depends only
on base. See [API](dev-docs/API.md), [design](dev-docs/DESIGN.md),
[requirements](dev-docs/REQUIREMENTS.md) and [validation](dev-docs/VALIDATION.md).

```cpp
#include <gyldan/store/store.h>
struct Item {
    static constexpr auto store_type = gyldan::store::ObjectType::named("item");
    gyldan::base::Fixed<gyldan::base::WireU64> value{};
};
gyldan::store::PlainStore store;
auto tx = store.begin();
auto item = gyldan::store::PlainStore::ref<Item>::create(tx, [](Item& object) {
    object.value = std::uint64_t{10};
}).ref;
auto before = store.publish(std::move(tx));
auto writer = store.begin();
item.write(writer).with_object([](Item& object) { object.value = std::uint64_t{20}; });
auto after = store.publish(std::move(writer));
// item.read(before).value.value() == 10
// item.read(after).value.value() == 20
```

## Interfaces

Take reference, transaction and stored-field types from S. `concepts.h` defines
AllocationStore, CopyingStore and StoreWorld without concrete stores; store.h
is the aggregate header. Type names are one to eight nonzero bytes. Stored
references occupy eight big-endian bytes, default to null and delete ordinary
copy/assignment. Use load(view), store(tx, ref) or validated field slots.

HeldValue<Value, S> is the acceptance concept; Held<S, Value> and
ReadValue<S, Value> select stored and read forms. Runtime references are
recognized before PlainValue. Other providers specialize the central
RuntimeReferenceFamily, ValueBinding and FieldValue policies.

Mutable access uses with_object, with_bytes or slot(&T::member). Array slots
accept ElementIndex. prepare(value) performs fallible checks; installing the
prepared token performs no fallible work. Do not invalidate or reassign the
destination between preparation and installation. Callback borrows must not
escape or finish their transaction. Checked operations diagnose stale leases;
C++ cannot intercept arbitrary escaped raw aliases.

Providers reuse leases through their own S::lease_context at the LeaseAccess
boundary. It supplies validate(), validate_assignment(value) and nonthrowing
assigned(field), with no heap-store types. ObjectLayout<T, S> establishes/clones
lifetimes. For noncopyable stored fields, specialize using
MemberLayout<T, S, &T::member, ...>, listing **all nonoverlapping members**.
It constructs fields lawfully and copies fields and padding separately.
Unusual layouts supply their own hooks. Fixed copies preserve every byte.

## In-memory providers

One writer begins with the latest immutable directory. First write copies;
repeated writes reuse that copy. Publish installs its root. Abandon drops it
and restores logical allocation placement/IDs for the next writer. Epochs are
separate from candidate numbers; a writer destructor abandons automatically.
Fixed objects are writable only in their creating transaction.

Dense snapshot directories and private fixed-depth metadata lookup are test
provider internals, not the production object-table/radix-map. BasicStore takes
a replaceable Memory policy. Logical placement depends on calls/limits, not
addresses. Both ordinary and relocation modes allocate distinct live copies.
The host maximum is the size representation's limit; physical exhaustion is
no_room. Failed allocation does not advance placement. Initializer/layout
callbacks may leave unreachable private work on failure, exposing no version.

Payloads, metadata and old roots remain until destruction. Keep the store alive
while using handles/borrows and serialize writer lifecycle calls. Published
snapshots support concurrent readers. Successful reads allocate nothing and
take no store lock. Checked counters are atomic; a preallocated trace retains
the first 4096 operations and reports TraceCompleteness::truncated on overflow.
Inspect images, traces and counter registries while calls are quiescent.
Plain compiles out type/holder/lease diagnostics; normal preconditions apply.
Persistence, generation integration, reclamation, cross-process synchronization,
named roots and query searching are outside this implementation.

## Shared-pointer allocation-only test world

`gyldan/store/testing/shared_store.h` supplies `testing::SharedStore`, a checked
AllocationStore with runtime shared ownership, immutable snapshot directories
and eight-byte stored fixed-reference IDs. It has no copied-reference aliases
and does not depend on PlainStore or a generations implementation. It can be
used with BasicWorld and the exported allocation conformance suite.

`testing::SharedObject<T>` constructs an actual T in aligned zero-filled
storage; shared aliasing ownership retains its typed destructor. Final release
calls destroy_at and frees the allocation. Its heap-only NoVtableOrVirtualBase
predicate allows nontrivial nonthrowing destructors. SharedStore itself still
requires base StoreObject for every typed persistent payload; shared_ptr fields
and resource-owning heap test objects never enter stored nodes. Runtime handles
and leases can extend allocation ownership beyond store destruction, but reads
still require a live store/view. All allocation records are retained at least
until store destruction, matching the ordinary-memory lifetime contract.

Stored variable-size byte references are allocation handles, so assignment
validates identity/domain rather than demanding a one-byte extent. Typed
access retains its exact type/extent validation.

## Build and test

```cmake
find_package(gyldan-store CONFIG REQUIRED)
target_link_libraries(my_target PRIVATE gyldan::store)
```

Install dependencies or supply their source root explicitly. Development
presets enable pinned GoogleTest fetching.

```console
cmake --preset debug -DGYLDAN_DEPENDENCY_ROOT=..
cmake --build --preset debug
ctest --preset debug
gyldan-gci --repo gyldan-store --dependency gyldan-base=gyldan-base --dependency gyldan-testing=gyldan-testing --platforms rpi,win11-x64-ntfs,win10-x64-ntfs,macos-arm,macos-x86,wsl-gcc,wsl-clang --parallel
```

### Default checking policy and `GYLDAN_TEST_UNCHECKED`

`gyldan/store/default_check.h` defines `store::default_check`, the checking
policy that storage templates select when a caller names none: generations'
stores, pointers and allocators, and object-table's `TableStore`. Non-Debug
configurations (such as Release) put `cmake/unchecked` ahead of `include/` on
the `gyldan::store` interface include path, selecting `Checking::unchecked` by
default, while Debug configurations see `include/gyldan/store/default_check.h`
(`Checking::checked`).

| CMake option | Default | Effect |
| --- | --- | --- |
| `GYLDAN_TEST_UNCHECKED` | `OFF` | Test targets build against unchecked default policies in all configurations. |
| `GYLDAN_TEST_CHECKED` | `OFF` | Test targets build against checked default policies in all configurations. |

These options are test-only overrides. When `GYLDAN_TEST_UNCHECKED` is on,
`gyldan_test_default_check()` puts `cmake/unchecked` first on the include path
of every test target in the calling directory, selecting `Checking::unchecked`
in all configurations (including Debug). When `GYLDAN_TEST_CHECKED` is on, it
puts `include/` first on the include path of every test target, selecting
`Checking::checked` in all configurations (including Release). Policies that a
test names explicitly do not change, so checked-only tests keep running
checked. `gyldan_unchecked_default(<target>)` selects the unchecked default for
one target regardless of the options.

The generations, object-table, mapped, engine, memory and shared tests
directories call `gyldan_test_default_check()`, and each of those members has a
`release-unchecked` preset that turns `GYLDAN_TEST_UNCHECKED` on:

```console
cmake --preset release-unchecked -DGYLDAN_DEPENDENCY_ROOT=..
cmake --build --preset release-unchecked
ctest --preset release-unchecked
```

With the default configuration, `debug` builds run checked and `release` builds
run unchecked (matching production Release builds). To force checked default
policies in a Release test build, pass `-DGYLDAN_TEST_CHECKED=ON`.

Conformance headers under gyldan/store/testing require both gyldan::store and
gyldan::testing. Instantiate AllocationConformance and, where supported,
CopyingConformance using ordinary GoogleTest typed-test registration.
