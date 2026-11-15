# gyldan-store design

Status: 16 November 2026. Design for implementation, not an implemented or
benchmarked API. [REQUIREMENTS.md](REQUIREMENTS.md) is authoritative. Names of
new types and methods below are proposed; their required behavior is traced to
the requirements. Read the workspace [design brief](../../dev-docs/DESIGN_BRIEF.md)
and [contract record](../../dev-docs/DEPENDENCY_CONTRACTS.md) with this document.

## Responsibility and boundary

This repository owns the contract between a data structure and its storage,
two ordinary-memory implementations of that contract, and reusable conformance
tests. It owns neither a database model nor a production persistence mechanism.
Its only production dependency is [gyldan-base](../../gyldan-base/dev-docs/REQUIREMENTS.md).
GoogleTest and [gyldan-testing](../../gyldan-testing/dev-docs/REQUIREMENTS.md)
are test dependencies; their helpers do not enter the store headers.

An implementation agent may add this repository's headers, tests and build
metadata within its implementation task. It must not add dependencies on
generations, object-table, radix-map, files or the engine. The plain binding's
private snapshot bookkeeping is deliberately simple test machinery; it is not
the reusable production object-ID adapter owned by gyldan-object-table.

Explicit exclusions are segments, tier relationships, mapped bytes, writer
locks, durability, publication to another process, model roots, reclamation,
and application data structures. Named roots remain deferred: the first engine
keeps its roots through gyldan-generations, not through an extension invented
here. Nothing is reclaimed by the plain store until it is destroyed.

## Two capabilities, one transaction vocabulary

`AllocationStore` supplies fixed objects. `CopyingStore` extends it with stable
references to copied objects. A structure takes one traits parameter `S`, and
obtains its types through that parameter. The split is behavioral, not a runtime
mode or an inheritance dependency on a concrete implementation.

| Capability | Required associated types and operations | Users |
| --- | --- | --- |
| Both | `transaction`, `published`, `TransactionNumber`, `ObjectType`, byte-count/alignment types, read/write access leases, fixed runtime/stored reference families, fixed allocation and initialization | All structures; generations implements this allocation subset |
| Copying only | Runtime/stored copied-reference families, create, first-write copy, remove | B+ tree and grow-list; object-table provides the production adapter |
| Test binding administration | `latest`, `begin`, `publish`, `abandon`; operation counters and fault policy in the checking binding | Tests and assembly code, never a structure's algorithm |

Allocation-only conformance does not demand copied references or removal.
Copying conformance includes the allocation suite. This makes GEN-4 and
TABLE-1 executable requirements rather than requiring generations to implement
an object table and thereby introducing a dependency cycle.

`TransactionNumber` belongs here: it is a typed, bounded unsigned quantity
with named initial/next operations and checked exhaustion. Generations adapts
its generation number to this vocabulary without allowing bare integers to
cross the structure interface. Published numbers rise strictly. An abandoned
candidate may use the same proposed number as a later candidate, so checked
access also carries a distinct runtime lifetime token; a number alone cannot
make a stale borrow valid again.

`ObjectType` is a stable symbolic type identity, paired with an object byte
size and alignment. Its representation and registration cannot depend on
registration order, process addresses or hash iteration. A compile-time schema
tag supplied by each stored object type is the proposed registration route.
Duplicate tags with incompatible layouts fail validation.

## References and access

Runtime references are freely copyable values. Stored references are fields of
`base::StoreObject` objects, default-valid in zero bytes, with no owning address
embedded in their representation. The stored field cannot be copied as an
ordinary C++ value. A structure moves its meaning by extracting a runtime
reference and assigning that value through the destination's transaction.

The reference's encoding is private to the binding. A structure may test null
and equality of runtime values but cannot inspect an address, ordinal, object
ID or bit packing. An eight-byte stored form is proposed for the supplied
bindings; structures must use `sizeof` their associated stored type rather than
hard-code that proposal. The generation binding separately owns its required
one-word segment-pointer representation.

| Operation | Semantic result and lifetime |
| --- | --- |
| Copied `readonly(tx)` | Read lease on the version selected by `tx`; no payload copy. Null, removed or invisible reference is a named fault. |
| Copied `writable(tx)` | Write lease on the open transaction's version. First request clones it and changes its private binding once; later requests return the same version. |
| Copied `create(tx, initialize)` | Zero-filled owned storage, initialization, then a runtime reference and write lease. Failure exposes no reference. |
| Copied `remove(tx)` | Named removed/absent result. The open state loses it; already published states retain it. |
| Fixed `readonly(tx)` | Read lease on the same immutable allocation; a null fixed reference gives an empty lease. |
| Fixed `writable(tx)` | Write lease only if this open transaction created the allocation and the binding permits its mutation. |
| Fixed `create` / byte allocation | Zero-filled aligned bytes with a typed size. Typed initialization completes before the initialized object is exposed. |
| Stored `get`, `assign`, `clear` | Obtain or change its runtime meaning through a transaction-bound owner lease; assignment requires the holder to be owned by the open transaction. |

Pure runtime null/equality tests do not reach an object and need no transaction.
A stored field is always reached through its containing object's lease. The
requirements' bare `get()` spelling is therefore a representation extraction
inside an already validated owner access, not a way to read arbitrary store
memory without a transaction. A direct standalone spelling, if supplied, is
`get(tx)`; structures must not depend on an unvalidated stored-field address.

The transaction selects the snapshot and validates the provenance available in
the reference and owner. The supplied checking store retains a domain token and
diagnoses foreign transactions as STORE-41 requires. A provider whose runtime
reference is only a table-local numeric ID cannot infer the origin of that ID
when another table has the same number; this is the object-table contract's
explicit representation boundary, not a promise of universal origin detection.
A caller may
retain a runtime reference after commit and use it with a suitable later
transaction. A caller may not retain a borrowed object or field view as a
substitute for resolving that reference again. A published read lease is valid
only while its published state and store lifetime are valid. A write lease is
invalid at publication, abandonment, removal or replacement of its object.
Read leases from an open transaction are invalidated by a mutation of that
object; algorithms resolve again when necessary.

### Reconciling checked use with the example signatures

STORE-23 and STORE-41 require detection of use after transaction completion.
The proposed `T&`/`T*` returns in the requirements cannot alone detect an
arbitrary later native load or store through an escaped alias. The design uses
policy-neutral `ReadLease<T>` and `WriteLease<T>` types in both checked and
unchecked bindings. Every lease operation in the checked binding validates
its owner, lifetime token, object identity, type, extent and access mode before
granting access. The unchecked specialization removes those checks without
changing the structure source.

Proposed object access uses a scoped callback (`lease.with_object(...)`) or a
field accessor. The callback may not save a pointer/reference/view to the
object or return one. Public results are owning runtime values or leases,
never an unchecked borrowed address. Returning a reference, pointer or span
from the callback is rejected by its result constraints. Capturing such an
alias into arbitrary external C++ state cannot be proven absent by ordinary
type traits; targeted source checks and code review enforce that part of the
contract. This is an honest boundary of C++ checking, not a claim that the
store can intercept arbitrary memory access. Conformance provokes stale use
through supported lease operations. The exact lease syntax is an integration
proposal shared with the structure, generations and object-table designs.

### Object layout and cloning

`base::StoreObject` is the single structural admissibility rule. Its standard
layout/trivial destruction constraints alone do not reflect all members or
prove that no raw address is present. Stored objects therefore declare a
layout/field policy, proposed as `ObjectLayout<T>`, that supplies deterministic
initialization and semantic cloning in addition to the stable type tag.
It enumerates fixed scalar fields, stored references and fixed-length arrays.
It cannot introduce a second conflicting definition of `StoreObject`.

Clone into zero-filled destination storage. Copy fixed-order scalar meanings
through their accessors and reference meanings through validated load/assign;
do not invoke deleted C++ copy constructors or `memcpy` whole objects containing
position-sensitive/noncopyable stored references. Preserve explicit padding as
zero. Byte blobs are copied as byte blobs. For reference-free values known to
be safely byte-copyable, the layout may use a byte-copy implementation.
The per-type clone is deterministic and nonthrowing after its preparation
checks. A structure supplies its own node layout; the store owns the protocol.

## Transactions, visibility and failure

Each concrete store has an initial immutable published state. `begin()` admits
one open writer, assigns its next candidate number and creates a private state
based on the latest publication. A second begin is refused immediately by a
named state error. This is local state enforcement, not a lock primitive.
Clients serialize writer calls; readers may retain immutable published states
while the writer changes its private state.

State transitions are `published -> open -> published` or `published -> open ->
abandoned`. There is no mutation of an already published state and no reopening
of a consumed transaction. Publishing validates the candidate and installs one
completed immutable snapshot pointer with release ordering; taking `latest`
uses acquire ordering. Existing snapshots never consult the latest pointer
again. The plain store's owner outlives transactions, references used for access
and leases; destruction with outstanding access is an invalid lifetime.

Creation is a private state machine: reserve bytes and bookkeeping, zero-fill,
initialize, then expose/register the object. On initialization failure, discard
the candidate registration. Its bytes may remain unreachable until store
destruction. They cannot be found through any returned reference. A fixed byte
allocation returns an owned range for initialization; making that range visible
from a root or another object is the caller's later installation step.

First-write copying reserves and initializes the destination before changing
the transaction's version binding. A failed clone leaves the old binding
intact. A successful clone is tagged with the open transaction's lifetime and
number. The next write resolves directly to it. Removal changes only private
state; it never destroys storage visible from a published state.

### Failure-free installation after preparation

Structures need a strong logical guarantee for an operation containing several
allocations: a failed insertion/append must leave the existing structure
unchanged. The shared protocol is:

1. Read and validate the affected nodes, fields, reference targets and input.
2. Allocate every new object/fixed blob and request every needed first-write
   copy. Prepare type-compatible writable leases and slot assignments. Finish
   all potentially throwing user comparisons/conversions here too.
3. Install prepared scalar/reference changes without allocation, new lookups,
   user callbacks or throwing checks; then return the new runtime root.

The proposed `PreparedWrite` / prepared-slot token binds a checked holder lease,
field range, transaction lifetime and already validated target. Installation
is `noexcept` while the preparation's lifetime remains valid. Mutating a slot
through the ordinary checked API outside this path may still raise a named
fault. This is a protocol for existing operations, not generic transaction
savepoints. `remove` requires any fallible private-directory preparation before
its installation; tree algorithms may simply detach obsolete nodes instead of
removing their allocated objects.

Failure may leave unreachable allocations or semantically identical prepared
copies in the open transaction. The logical root/content is unchanged; the
allocation cursor is not promised to rewind. Standalone structure tests may
inspect that unchanged state and continue. The native engine must abandon the
whole unpublished commit after any failure while applying a normalized record,
then retry from its published allocation mark. Otherwise unjournaled allocation
holes could violate ENG-21 byte-identical replay. Engine record construction
occurs before that application. This distinction must not be hidden behind a
claim of byte-for-byte sub-operation rollback.

### Sealing compatibility requiring a shared interpretation

STORE-21 and TABLE-22 require reuse of an object's same mutable copy throughout
one open transaction; RADIX-21 similarly reuses a newly made fixed node.
GEN-90 through GEN-92 prohibit writes into an earlier sealed segment after
rollover. A later operation in the same transaction can therefore need to
modify its own copy after an intervening allocation rolled over its segment.
Those strict readings cannot all hold together. Preflight alone does not solve
the later-operation case.

This store contract requires mutation leases to remain usable for owned objects
until transaction completion, subject to explicit removal/lifetime invalidation.
The generations provider must reconcile its allocation closure and irreversible
sealing schedule with that contract. The proposed integration direction is to
distinguish closure to further allocation from sealing after the transaction's
mutation work is complete; the workspace contract record owns the interpretation
and its requirement-confirmation status. This document does not silently relax
GEN-90 or introduce a new store pin/reservation capability. The plain/checking
bindings and isolated data-structure implementation are independent of this
provider-specific decision; native multi-segment integration must test it.

## Supplied plain binding

The plain binding is a correctness and isolated-performance baseline, not a
replacement for generations or the production object table.

- Allocate zero-filled, aligned object blocks in ordinary process memory.
  Assign deterministic logical allocation positions in call order. Stored
  references encode logical positions rather than native addresses.
- Maintain a private dense directory from a logical allocation position to its
  metadata and physical block. The directory is addressed by fixed-width
  indices, with direct page/index arithmetic, not a map/tree search. Its pages
  never move once published. It is internal test-binding bookkeeping; no
  object-ID abstraction or copying-store adapter is exported from it.
- A published state owns an immutable flat version directory for copied-object
  positions and an allocation visibility limit for fixed objects. `begin`
  copies the version directory into a private writer directory. This O(N)
  preparation is deliberate simplicity; it does not copy payload objects.
- A copied read indexes the selected state's directory once, then follows its
  physical block pointer. A fixed read indexes the allocation directory and
  checks visibility. Both paths have a constant bound independent of history
  and perform no container search or memory allocation.
- The first copied write allocates a new payload block, clones fields and
  changes its private directory cell. The metadata records its owning
  transaction. Subsequent writes follow that same cell without allocating or
  copying. Removing sets its private cell to absent.
- Publishing retains the completed directory and payload blocks. Abandoning
  drops visibility of the private directory and all its new objects. Physical
  storage remains retained as required; the next transaction starts from the
  latest published state, never from abandoned bindings.

The dense directories may grow only on begin/write paths. Their native pointers,
allocator bookkeeping, diagnostic counters and lifetime records are runtime
metadata, never stored object payload. STORE-30 compares the exact canonical
object bytes, stored-reference words and logical placement produced by the
same calls/configuration. It does not compare unrelated malloc addresses.
Padding is zeroed and native pointers never enter those bytes. Persistent
providers must additionally produce identical actual persisted bytes; this
distinction is not permission to exclude nondeterministic payload from checks.

An allocation's logical position, transaction numbers, initialization values
and fault schedule are deterministic inputs. Abandoned/failed calls are part of
that call sequence. Store destruction frees retained runtime resources; it
does not need to call payload destructors because StoreObject excludes them.

## Checking binding

Use the same behavioral algorithms with compile-time checking policies and
explicit instrumentation. Do not copy the structure implementations or add
conditional branches to them. The checking metadata records owner store,
transaction lifetime, type tag, byte size, alignment, creation/last-copy number,
visibility, and lease generation. Counters are keyed by stable type tags.

Expose deterministic test controls: fail the Nth creation (including a
first-write copy allocation), force every copy to occupy a different physical
block, query counts, and inspect a canonical logical byte image/call trace.
Counts distinguish reference read, first-write copy, repeated writable access,
creation, removal and stored-field assignment; allocating a test directory is
not falsely counted as a copied data-structure node.

| Fault | Detection boundary |
| --- | --- |
| No transaction or a published transaction used for writing | Compile-time operation constraints; explicit runtime checks for erased test paths |
| Transaction from another store / expired lifetime | Lease/reference resolution before object access |
| Assignment into published or foreign-owned holder | Preparing the destination slot, including byte range containment |
| Wrong object type, extent or alignment | Typed resolve/lease construction; no diagnostic text on success |
| Stale write lease after commit, abandon, removal or forced relocation | Lease operation checks its retained lifetime and version token |
| Mutation of a fixed object outside its creating transaction | Writable-lease construction |
| Null/absent copied reference | Copied resolve; removal of absent reference returns its named result |

Unreachable allocation metadata remains private after failure; it is not an
alternate way to make an object visible. A deliberately forged reference or a
callback that violates the no-escape rule is invalid caller behavior, not an
ordinary input the unchecked binding promises to diagnose.

All failures have named reasons. Proposed families are `TransactionFault`,
`ReferenceFault`, `AllocationFault` and `InvalidAccess`; shared corrupt-byte
reporting uses base's `Damaged` only where its meaning applies. Error text is
constructed only on the branch that raises the error. Exhausted number space,
size overflow, unsupported alignment and allocation failure are distinct;
there is no truncation or integer wraparound.

## Header and test structure

| Proposed path | Cohesive responsibility |
| --- | --- |
| `include/gyldan/store/types.h` | Transaction/type identities and named results/faults |
| `concepts.h` | AllocationStore and CopyingStore requirements, without binding implementations |
| `access.h` | Policy-neutral leases, prepared mutation and lifetime rules |
| `layout.h` | Per-object initialization/cloning protocol over base concepts |
| `plain_store.h` | Plain store facade and transaction state |
| `detail/plain_state.h` | Heap blocks, dense directories, publication and deterministic positions |
| `test_store.h` | Fault schedule, relocation and counters over the plain behavior |
| `testing/allocation_conformance.h` | Reusable allocation/fixed-reference typed tests |
| `testing/copying_conformance.h` | Reusable stable-reference/copy/removal typed tests |

These are header-only templates; no user-code preprocessor conditions select
behavior. Compiler/build configuration chooses standard support and sanitizers.
All new control-flow bodies are braced. The test-support source-check plan
must parse all relevant source files, including inactive platform selections,
rather than rely on a regex or one host compiler. Since this repository has no
platform implementation, it must not acquire one merely to run its own tests.

## Acceptance and requirement coverage

Tests use GoogleTest typed worlds. Each world supplies store construction,
transaction lifecycle and deterministic inspection through a fixture adapter;
structures depend only on their declared capability. Generations runs allocation
conformance on heap and mapped spaces; object-table runs both suites over plain
and checking allocation bindings. The reusable suites do not import those
consumers back into this repository.

| Requirement | Design mechanism | Acceptance evidence to produce |
| --- | --- | --- |
| STORE-1, STORE-2 | Associated capability types; opaque runtime refs | Compile a small fixed-only structure on AllocationStore and copied-node structure on both supplied bindings without concrete storage names. |
| STORE-3, STORE-4, STORE-5 | Separate stored/runtime families; zero-null; base concepts and field policy | Compile-time copy constraints; zero-filled stored refs read null; reject address-bearing declared layouts and forbidden object lifetime types. |
| STORE-6, STORE-7, STORE-8 | Transaction-bound leases and copy ownership/lifetime metadata | Reject missing tx and invalid owner/lifetime; check provenance to the provider's representational capability. Verify first/repeated writes, strictly rising published numbers and narrow exhaustion. |
| STORE-10, STORE-11 | Snapshot-specific directory lookup and private writer state | Read all previously published versions after create/change/remove; open tx sees its own changes and returns actual stored object views. |
| STORE-12, STORE-13 | Immutable directories and bounded direct indexing | Retained snapshot reader beside writer; allocation counter around successful reads; trace proves no diagnostic formatting or history-dependent search. |
| STORE-20, STORE-21 | Open-only write lease; install one first-write copy | Exact one payload copy and one binding update per object/tx, then repeated writes return same copy. |
| STORE-22, STORE-23 | Owner-bound prepared slots; lifetime-checked leases | Published-holder assignment and post-publish/abandon lease access report named faults; source checks cover raw alias escapes within their stated limits. |
| STORE-24 | Private reserve/zero/init/expose sequence | Throw at every initializer step; no returned ref or reachable object; successful creation sees zero-filled bytes. |
| STORE-25 | Private absent binding; retained earlier directory | Removed object absent in open/later states but intact in every earlier state; repeated remove returns absent. |
| STORE-26, STORE-27 | Fixed creation lifetime and abandoned-state isolation | Fixed writes outside creator refused; later begin cannot see abandoned objects; old snapshots byte-unchanged. |
| STORE-30, STORE-31 | Logical positions, explicit order, zero padding | Two worlds with different native addresses receive identical call sequences/fault schedules; compare canonical bytes and placement; consumers compare their call traces. |
| STORE-32 | Checked/unchecked policy with common leases | Same structure test source instantiated on both policies; no structure-specific checking branches. |
| STORE-40 | Simple private snapshot directories; retained payloads | Full conformance; report begin cost separately from object/read costs; no reclamation before destruction. |
| STORE-41 | Stable counters, relocation, Nth-failure policy | Provoke every listed detection; move every copy; fail each creation point in a multi-object operation; repeat test seed and trace exactly. |
| STORE-42, STORE-43 | Dependency-isolated headers and typed suites | Build store and each structure's isolated tests without generations/files/object-table; dependency inspection confirms only base in production. |

An allocator instrumentation guard must wrap only the operation being measured,
after fixture and expected-value construction. Error-message formatting is
instrumented separately to avoid a test that simply forgets diagnostic work.
The no-wait reader test is a concurrency correctness check, not a wall-clock
performance threshold. Failure tests distinguish unchanged logical data from
optional physical cursor rewind. Native integration additionally compares
successful record replay after an abandoned failed application.

A two-table fixture deliberately allocates the same numeric ID in both tables.
It verifies the supplied checking binding's domain rejection and separately
documents the object-table adapter's table-local interpretation. Generic
conformance must not demand a hidden origin bit from an ID-only reference.

## Implementation sequence and handoff

1. Agree the capability/lease/field-clone fixture with one tiny fixed-only and
   one copied-object example. Confirm names with generations/object-table and
   the B+ tree, grow-list and radix-map authors before freezing signatures.
2. Implement semantic types, reference families, layouts and compile-time
   rejection tests. Implement a minimal plain fixed-allocation world and the
   allocation suite before adding copied references.
3. Implement plain snapshot directories, first-write copying, removal,
   publication and abandonment. Run the copying suite and retained-snapshot
   concurrency checks.
4. Add checking policies, relocation, failure injection, deterministic images
   and precise counters. Provoke every named check and verify lazy diagnostics.
5. Export the two typed conformance suites. Run the same small structure
   unchanged across plain/checking worlds; consumers then run their full tests.
6. Validate native generation integration at rollover, failure and replay
   boundaries using the coordinated sealing interpretation before claiming
   end-to-end conformance.

Completion means all store requirements have their acceptance evidence, every
supplied policy passes the appropriate suite, reference signatures agree with
providers/consumers, no production dependency cycle exists, and the source
checks have run on the actual new code. Documentation alone does not meet those
runtime completion criteria.

## Remaining coordination

Shared reasons for allocation-free reads and copy counts are in
[cost and verification](../../dev-docs/DESIGN_RATIONALE.md#cost-and-verification).

Remaining integration questions are the exact lease/prepared-slot/field-policy
spellings and the generations sealing interpretation described above. Their
owners are store plus the consuming authors for API spelling, and generations
with the workspace coordinator for sealing. Neither question licenses changing
the authoritative requirements or external dependencies in this task.
