# gyldan-store design

Status: 16 November 2026. Design for implementation, not an implemented or
benchmarked API. [REQUIREMENTS.md](REQUIREMENTS.md) is authoritative. Names of
new types and methods below are proposed; their required behavior is traced to
the requirements. Implementation context is this document, the requirements,
the applicable [coding rules](../../dev-docs/CPP_CODING_STANDARDS.md), and only
the store-related rows in the [contract record](../../dev-docs/DEPENDENCY_CONTRACTS.md).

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

`ObjectType` is eight bytes of plain data made from a name of one to eight
characters (STORE-18). Equal names give equal identities, different names
including different lengths give different identities, and zero bytes mean
`none`, which no name produces. Empty and overlong names have separate named
refusals, evaluated at compile time for constant names. Representation cannot
depend on registration order, process addresses or hash iteration. Each stored
type supplies its name; the checking binding separately records its type and
size and distinguishes wrong-type from wrong-size access (STORE-19). The
accepted character repertoire needs confirmation before freezing the encoding;
see [remaining coordination](#remaining-coordination).

## References and access

Runtime references are freely copyable values. Stored references are fields of
`base::StoreObject` objects, default-valid in zero bytes, with no owning address
embedded in their representation. The stored field cannot be copied as an
ordinary C++ value. A structure moves its meaning by extracting a runtime
reference and assigning that value through the destination's transaction.

The reference's encoding is private to the binding. A structure may test null
and equality of runtime values but cannot inspect an address, ordinal, object
ID or bit packing. Every stored reference is one eight-byte word (STORE-33).
For bindings whose memory can be kept in a file the word is big-endian; every
stored numeric field uses base's fixed-order big-endian types. No byte-order
flag is recorded or checked. Structures obtain these types from the store
instead of implementing a second codec. The generation binding owns its
segment-pointer packing inside that required word.

| Operation | Semantic result and lifetime |
| --- | --- |
| Copied `readonly(tx)` | Read lease on the version selected by `tx`; no payload copy. Null, removed or invisible reference is a named fault. |
| Copied `writable(tx)` | Write lease on the open transaction's version. First request clones it and changes its private binding once; later requests return the same version. |
| Copied `create(tx, initialize)` | Zero-filled owned storage, initialization, then a runtime reference and write lease. Failure exposes no reference. |
| Copied `remove(tx)` | Null is a named fault; a non-null missing object returns absent without change. Otherwise the open state loses it and already published states retain it. |
| Fixed `readonly(tx)` | Read lease on the same immutable allocation; a null fixed reference gives an empty lease/null address. Checking bindings refuse a reference created after the supplied transaction with the copied-reference no-object reason; unchecked bindings need not test that. |
| Fixed `writable(tx)` | Write lease only if this open transaction created the allocation and the binding permits its mutation. |
| Fixed `create` / byte allocation | Zero-filled aligned bytes with a typed size. Typed initialization completes before the initialized object is exposed. |
| Fixed `copy(tx, source)` | A new allocation equal to the source byte for byte, including stored reference words, which retain their meaning; the source is unchanged (STORE-28). |
| Stored `get`, `assign`, `clear` | Obtain or change its runtime meaning through a transaction-bound owner lease; assignment requires the holder to be owned by the open transaction. |

### Available targets and cold segment attachment

STORE-13 distinguishes ordinary reads from admitting an existing segment to
this store's own segment-space provider or mapped open. A target is available
only when its mapping and the provider's existing required first-use validation
are complete there; a mapping held by another open does not suffice. Once every
segment needed for resolution is admitted, checked and unchecked reads allocate
nothing, format no diagnostic text and search no container that grows with the
database. The plain and test bindings have no segment-admission path and keep
this guarantee on every successful read.

A provider may attach an existing unmapped segment or finish its required
first-use validation as part of the first read that reaches it. Only the
allocation, resource and validation work required for that admission is
excepted; arbitrary first-read caches and repeated per-read admission overhead
are not. Callers need no explicit preparation call, and the generic store
imposes no eager mapping of unrelated database units. Opening a handle maps all
currently existing segments in that selected handle's working set; an already
open session attaches segments created by later growth when a read reaches
them. Mapping at open does not mean body validation has completed: MAP-41's
existing deferred first-use body CRC may run on the first read of an already
mapped segment. This does not add an eager checksum scan of every handle segment
or alter the provider's existing validation policy. Admission preserves the
transaction selected by the read and the existing lock-free/no-wait writer
rules, with no layout or publication change.

Runtime and stored copied/fixed references, `readonly` operations and access
wrappers propagate the original attachment or first-use validation exception in
both checking forms. A wrapper must not claim unconditional `noexcept` where
target resolution can perform admission, swallow the failure, or convert it
into a reference fault or store-allocation refusal. Named provider damage errors,
including checksum failure, remain distinct from genuine I/O failures. The
consuming storage boundary receives that exception; the higher binding owns
any translation, including Python's boundary. Store needs no files dependency
or provider error type import. Pure extraction of a runtime reference from an
already available stored word does not admit its target and may keep its
existing `noexcept` guarantee.

Pure runtime null/equality tests do not reach an object and need no transaction.
A named copied-reference type change preserves identity without resolving the
object (STORE-9). The reference family can be named for an incomplete type;
`StoreObject` constraints apply to access/allocation operations, permitting a
stored self-reference. Checked typed access still diagnoses the actual stored
type and extent after a named conversion.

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
transaction. A borrowed object or field result can be retained for the lifetime
STORE-15 grants it: a published read remains valid and unchanged while that
published transaction and store are held. An open read remains valid until
that object is next obtained for writing, removed, or the transaction ends,
even if obtaining writable access does not mutate it. An expired borrow cannot
substitute for resolving the runtime reference again. A write lease is invalid
at publication, abandonment, removal or replacement of its object.

### Reconciling checked use with the example signatures

STORE-23 and STORE-41 require detection of use after transaction completion.
The proposed `T&`/`T*` returns in the requirements cannot alone detect an
arbitrary later native load or store through an escaped alias. The design uses
policy-neutral `ReadLease<T>` and `WriteLease<T>` types in both checked and
unchecked bindings. Every lease operation in the checked binding validates
its owner, lifetime token, object identity, type, extent and access mode before
granting access. The unchecked specialization removes those checks without
changing the structure source.

Proposed mutable access uses a scoped callback (`lease.with_object(...)`) or a
field accessor. Its callback may not save a writable pointer/reference/view
or return one; result constraints reject those mutable aliases. Capturing one
into arbitrary external C++ state cannot be proven absent by ordinary type
traits, so targeted source checks and review enforce that boundary. This does
not prohibit STORE-15 read-only borrows or the in-place `const Value&` in
STORE-17: a read lease can expose that read-only result with its transaction's
documented lifetime. A structure's public view must preserve that lifetime,
including after its temporary cursor advances or is destroyed when its own
requirements grant this. The store cannot intercept arbitrary native memory
access; conformance provokes stale mutable use through supported lease
operations. Exact lease/callback syntax remains an integration proposal, not
a requirement for callback-only reading.

### Object layout and cloning

`base::StoreObject` is the single structural admissibility rule. Its standard
layout/trivial destruction constraints alone do not reflect all members or
prove that no raw address is present; base owns that admissibility problem.
A proposed binding mechanism, `ObjectLayout<T>`, can describe deterministic
initialization and semantic cloning for scalar fields, stored references and
fixed arrays where the binding needs it. It is not a new universal requirement
that every admissible caller type declare a schema. Prefer supported/default
binding routes where they meet the same lifetime and byte contracts; add a
field policy only when its need is demonstrated, without redefining StoreObject.

Copied-object initialization/cloning uses a lawful binding-specific field or
representation protocol rather than invoking deleted stored-field C++ copy
operations. Fixed-object copy additionally preserves the entire representation
byte for byte as STORE-28 requires. Its destination is in the same store, so
the copied stored words retain their reference meanings; no relocation-specific
rewrite may change those bytes. The binding must establish valid C++ object
lifetimes independently of the byte equality requirement. The per-type clone is
deterministic and nonthrowing after its preparation checks. A structure supplies
its own node layout; the store owns the protocol.

### Values held by structures

Store defines the single `HeldValue<Value, S>` concept and associated held/read
forms (STORE-16/17). Plain values are held as themselves and read in place;
fixed runtime references are held in the corresponding stored form on every
store; copied runtime references are accepted only on a CopyingStore and held
in its stored form. Reference recognition takes precedence even if its runtime
type also satisfies `PlainValue`. Reads return a runtime reference by value,
and writes use transaction-aware assignment into an owned holder. Null
references follow the same route. B+ tree, grow-list and radix-map reuse this
policy instead of introducing their own admissibility or value codec.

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

Every allocation entry point, including fixed copy and first copied-object
write, implements STORE-29 identically. Refuse zero size, size above the
binding's declared largest object, alignment above 4096 bytes and no room with
four distinct reasons. Support every requested alignment up to 4096, and reject
no other object size. Validate and reserve backing plus bookkeeping before
advancing logical placement: a refused allocation exposes nothing and leaves
the next allocation at the same position. The test binding exposes configurable
largest size and no-room state. The plain binding chooses and publishes its
capacity limit; this is configuration, not a new cross-provider minimum.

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

Failure of a compound structure operation may leave earlier successful,
unreachable allocations or semantically identical prepared
copies in the open transaction. The logical root/content is unchanged; the
allocation cursor is not promised to rewind. This does not relax STORE-29:
each allocation refusal itself changes no placement. Standalone structure tests may
inspect that unchanged state and continue. The native engine must abandon the
whole unpublished commit after any failure while applying a normalized record,
then retry from its published allocation mark. Otherwise unjournaled allocation
holes could violate ENG-21 byte-identical replay. Engine record construction
occurs before that application. This distinction must not be hidden behind a
claim of byte-for-byte sub-operation rollback.

### Publication-boundary sealing

STORE-21 and TABLE-22 reuse an object's same mutable copy throughout one open
transaction; RADIX-21 similarly reuses a newly made fixed node. GEN-90 through
GEN-96 support this: rollover stops allocating in the earlier segment but does
not seal it. Owned objects remain mutable until publication, which seals every
completed segment below the new published mark. Rewind and abandonment leave
the unpublished ranges, including rolled-into whole segments, reusable. Store
does not add a pin/reservation API for this behavior. Native integration tests
copy an object, roll over, mutate the same copy, then publish or abandon and
retry; the latter reproduces clean allocation placement.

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
  physical block pointer. A fixed read indexes the allocation directory; only
  the checking binding additionally tests its creation visibility. Both paths have a constant bound independent of history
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
Each binding exposes `checking` as store's common `Checking` constant, with
the plain binding unchecked and the test binding checked. Reusable conformance
selects checking-only cases through that constant, not consumer-specific flags.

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
| Fixed reference created after the supplied transaction | Checked fixed resolve returns the same no-object reason; null fixed reads remain valid |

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

The exported `StoreWorld` concept is defined once here (STORE-44): it names
an AllocationStore and supplies `begin`, `publish`, `abandon` and `latest` to
open, finish and hold transactions. Copying tests add the CopyingStore
capability. Structure model tests use this same world contract instead of
parallel lifecycle concepts. Test controls remain optional fixture extensions;
conformance must be runnable on an external conforming world without this
repository's private directory or counters.

| Requirement | Design mechanism | Acceptance evidence to produce |
| --- | --- | --- |
| STORE-1, STORE-2 | Associated capability types; opaque runtime refs | Compile a small fixed-only structure on AllocationStore and copied-node structure on both supplied bindings without concrete storage names. |
| STORE-3, STORE-4, STORE-5 | Separate stored/runtime families; zero-null; base concepts and field policy | Compile-time copy constraints; zero-filled stored refs read null; reject address-bearing declared layouts and forbidden object lifetime types. |
| STORE-6, STORE-7, STORE-8 | Transaction-bound leases and copy ownership/lifetime metadata | Reject missing tx and invalid owner/lifetime; check provenance to the provider's representational capability. Verify first/repeated writes, strictly rising published numbers and narrow exhaustion. |
| STORE-9 | Named identity-preserving type conversion | Convert a reference to another type and back; checked read under the wrong type reports its named fault. |
| STORE-10, STORE-11 | Snapshot-specific directory lookup and private writer state | Read all previously published versions after create/change/remove; open tx sees its own changes and returns actual stored object views. |
| STORE-12, STORE-13 | Immutable directories, bounded admitted-target reads and narrow provider admission exception | Retained snapshot reader beside writer; current-provider admitted reads allocate/format nothing and perform no database-growing search; unmapped and mapped-but-unverified cases preserve selected transaction and original damage/I/O exceptions through actual runtime/stored references in both checking forms. |
| STORE-14, STORE-15 | Distinct copied-null/copied-absent faults, fixed-null behavior and lease lifetimes | Refuse copied null read/write/remove and invisible read/write; absent remove changes nothing; checked future fixed read refuses. Retained published reads survive unrelated allocations and later publications unchanged. |
| STORE-16, STORE-17 | One store-owned HeldValue policy and held/read forms | Compile accepted/rejected values on both capabilities; prefer stored-reference representation over PlainValue; round-trip null and non-null refs and read plain data in place. |
| STORE-18, STORE-19 | Eight-byte ObjectType and independent stored extent diagnostics | One/eight-character names, named empty/overlong rejection including constant evaluation, length-distinct names and no named zero identity; wrong type and size have separate faults. Encoding repertoire must be resolved before this fixture can cover the full accepted domain. |
| STORE-20, STORE-21 | Open-only write lease; install one first-write copy | Exact one payload copy and one binding update per object/tx, then repeated writes return same copy. |
| STORE-22, STORE-23 | Owner-bound prepared slots; lifetime-checked leases | Published-holder assignment and post-publish/abandon lease access report named faults; source checks cover raw alias escapes within their stated limits. |
| STORE-24 | Private reserve/zero/init/expose sequence | Throw at every initializer step; no returned ref or reachable object; successful creation sees zero-filled bytes. |
| STORE-25 | Private absent binding; retained earlier directory | Removed object absent in open/later states but intact in every earlier state; repeated remove returns absent. |
| STORE-26, STORE-27 | Fixed creation lifetime and abandoned-state isolation | Fixed writes outside creator refused; later begin cannot see abandoned objects; old snapshots byte-unchanged. |
| STORE-28 | Exact fixed representation copy with lawful binding lifetime | Copy an object containing stored references and explicit padding; compare every byte, verify reference meanings and unchanged source, including allocation failure. |
| STORE-29 | Shared allocation refusals and reserve-before-placement | Exercise zero, over-limit size, alignment above 4096 and no room through every allocating entry point, including first copied write; compare next successful position to a control run. |
| STORE-30, STORE-31 | Logical positions, explicit order, zero padding | Two worlds with different native addresses receive identical call sequences/fault schedules; compare canonical bytes and placement; consumers compare their call traces. |
| STORE-32 | Checked/unchecked policy with common leases | Same structure test source instantiated on both policies; no structure-specific checking branches. |
| STORE-33 | Required eight-byte stored words and fixed-order numeric fields | Assert word sizes and zero-null; compare canonical big-endian bytes in file-capable bindings without storing/checking a byte-order flag. |
| STORE-40 | Simple private snapshot directories; retained payloads | Full conformance; report begin cost separately from object/read costs; no reclamation before destruction. |
| STORE-41 | Stable counters, relocation, Nth-failure policy | Provoke every listed detection; move every copy; fail each creation point in a multi-object operation; repeat test seed and trace exactly. |
| STORE-42, STORE-43 | Dependency-isolated headers and typed suites | Build store and each structure's isolated tests without generations/files/object-table; dependency inspection confirms only base in production. |
| STORE-44 | Exported StoreWorld and reusable typed suites | A tiny external world supplies only store and four lifecycle operations, runs capability-appropriate conformance and a consumer model test without private binding dependencies. |

An allocator instrumentation guard must wrap only the operation being measured,
after fixture and expected-value construction. For admitted-target read checks,
complete mapping and required validation in this provider's fixture setup, then
instrument each actual read; this testing separation is not an API prewarming
requirement.
Error-message formatting is instrumented separately to avoid a test that simply
forgets diagnostic work.

Provider integration separately starts with an existing unmapped target and
reads it through actual runtime and stored fixed references, and through copied
references where the binding provides them. Run both checking forms. Repeat
with a target already mapped but not yet verified: the first access performs
the provider's required body CRC, and the next access meets the ordinary read
bound without repeated validation. A second-open fixture maps the same segment
elsewhere and proves that this provider still performs its own admission.
Admission success may perform only the required attachment/validation work and
must return the object selected by the original transaction.

Inject attachment allocation/resource failure, body-checksum damage and a
genuine provider I/O failure separately. Assert that `readonly`, reference
adapters and lease construction preserve the original exception and its named
reason, keeping damage distinct from I/O. Use provider-defined sentinels in an
isolated world; provider and upper storage/Python integration own their real
error-type and translation checks. No files dependency enters these reusable
conformance headers. No fixture requires a caller preparation API or a new eager
handle-wide checksum scan. Plain/test worlds continue to assert allocation-free
successful reads without an admission exemption.
The no-wait reader test is a concurrency correctness check, not a wall-clock
performance threshold. Failure tests distinguish compound-operation logical
atomicity from the mandatory no-placement-change allocation refusal. Native integration additionally compares
successful record replay after an abandoned failed application.

A two-table fixture deliberately allocates the same numeric ID in both tables.
It verifies the supplied checking binding's domain rejection and separately
documents the object-table adapter's table-local interpretation. Generic
conformance must not demand a hidden origin bit from an ID-only reference.

## Implementation sequence and handoff

1. Agree the capability/lease/field-clone fixture with one tiny fixed-only and
   one copied-object example. Confirm names with generations/object-table and
   the B+ tree, grow-list and radix-map authors before freezing signatures.
2. Confirm the ObjectType accepted-name domain, then implement semantic types,
   fixed-size reference families, HeldValue policies, lawful cloning and
   allocation-refusal atomicity with compile-time rejection tests. Implement
   the StoreWorld concept and a minimal plain fixed-allocation world before
   adding copied references.
3. Implement plain snapshot directories, first-write copying, removal,
   publication and abandonment. Run the copying suite and retained-snapshot
   concurrency checks.
4. Add checking policies, relocation, failure injection, deterministic images
   and precise counters. Provoke every named check and verify lazy diagnostics.
5. Export the two typed conformance suites. Run the same small structure
   unchanged across plain/checking worlds; consumers then run their full tests.
6. Validate native generation integration at rollover, failure and replay
   boundaries using publication-boundary sealing. Separately verify each
   provider's unmapped and mapped-but-unverified admission success/failure,
   distinct damage/I/O propagation, and subsequent cheap reads through both
   reference forms and checking policies before claiming end-to-end conformance.

Completion means all store requirements have their acceptance evidence, every
supplied policy passes the appropriate suite, reference signatures agree with
providers/consumers, no production dependency cycle exists, and the source
checks have run on the actual new code. Documentation alone does not meet those
runtime completion criteria.

## Remaining coordination

Shared reasons for allocation-free reads and copy counts are in
[cost and verification](../../dev-docs/DESIGN_RATIONALE.md#cost-and-verification).

Remaining API questions are the exact lease/prepared-slot/field-policy and
StoreWorld spellings, owned by store with its direct consumers. Sealing timing
is settled by GEN-90 through GEN-96; it is an integration check, not an open
requirement decision.

STORE-18 leaves the accepted name character repertoire unspecified. Eight
bytes cannot encode every arbitrary eight-byte sequence plus shorter names
and a reserved no-type value injectively. The practical impact is ambiguity
in the complete name domain and persistent type encoding. Store's requirement
owner must define that domain or approve an encoding-compatible restriction;
the design does not silently limit names or use a collision-prone hash.
This blocks freezing the complete ObjectType encoding, not the independent
transaction/reference work. No source or dependency change is authorized by
this finding.
