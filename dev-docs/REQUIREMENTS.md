# gyldan-store: requirements

Status: 16 November 2026. Requirements, with proposed interfaces. A signature
marked *proposed* is a starting point, not a decision. This is the repository
most others are written against, so its interface is the first to settle.

## Purpose

gyldan-store defines what a data structure may assume about the memory it
lives in, and nothing more. A B+ tree, a list or a map is written against
this definition, so it names no segment, no file, no generation and no
particular kind of pointer. The same structure then runs unchanged:

- in plain process memory, for its own tests;
- on immutable generations in heap segments, for a database in one process;
- on immutable generations in segment files, for a database shared by several
  processes.

The repository also supplies two small stores that meet the definition: one in
plain memory, and one for tests that watches what a structure does.

## Where it sits

- **Uses:** [gyldan-base](../../gyldan-base/dev-docs/REQUIREMENTS.md).
- **Used by:** gyldan-generations, gyldan-bplus-tree, gyldan-grow-list,
  gyldan-radix-map, gyldan-object-table and gyldan-engine. See
  [the repository map](../../dev-docs/repo-map.md).
- **Rules for the code:**
  [C++ coding standards](../../dev-docs/CPP_CODING_STANDARDS.md). Rules 3 and
  5 are the reason this repository exists.

## The model a store presents

A store holds **objects**. Its states are **transactions**. One transaction
at a time is **open**: it is being built by the one writer, starting as a copy
of the newest published transaction. A transaction that is **published** never
changes. A process that only reads holds a published transaction and sees
exactly that state for as long as it holds it.

All of this is said of one store. A database that has several parts written
independently has a store for each, and each store has its own open
transaction and its own transaction numbers. A number of one store says
nothing about a number of another.

There are two kinds of object, and a structure uses both.

| Kind | Changes after it is published? | Used for |
| --- | --- | --- |
| A **copied object** | Yes, by copy. Changing it in a transaction gives that transaction its own copy; every earlier transaction keeps the old one. Its reference stays the same | A tree node, a list's head |
| A **fixed object** | Never. It is written in the transaction that makes it and read from then on | A long key, a value's bytes, a chunk of list entries |

A reference to a copied object means "this object, as the transaction I am
working in holds it". That is what lets one node change without its
neighbours' links changing.

## Requirements

### What a structure is given

- **STORE-1.** A structure receives the store as one template parameter and
  takes every storage type from it. It names no concrete pointer, allocator
  or transaction.
- **STORE-2.** The reference to a copied object is a generic smart pointer
  supplied by the store. A structure does not know whether it is an address,
  an index, or an id resolved through a table.
- **STORE-3.** A reference has a runtime form, which is a value that copies
  freely, and a stored form, which is what an object holds. They are different
  types.
- **STORE-4.** A stored reference in zero-filled memory is null.
- **STORE-5.** Every object a structure places in the store satisfies
  `StoreObject` of gyldan-base: plain words, nothing to destroy, no address
  inside it. The operations on a reference require it, not the reference
  type. A reference type can therefore be named for a type that is not yet
  complete, so an object can hold a stored reference to its own type.
- **STORE-9.** A reference to a copied object offers a named change of type:
  the same reference, read as a reference to another type. One stored
  reference can then name an object whose type is known from elsewhere, such
  as a child that is a leaf at one level and a branch above it. A store built
  for checking still refuses a read as a type the object is not.
- **STORE-18.** An object's type names itself to the store with an **object
  type**: a value made from a name of one to eight nonzero bytes. Two names give
  equal object types exactly when the names are equal. Making one from an
  empty name, a longer one, or one containing a zero byte is refused with a
  distinct named reason for each, and at
  compile time where the name is a constant. There is one more value, no
  type, which is what zero-filled memory holds; no name gives it. An object
  type is plain data of eight bytes, so a store can record it with an object.
- **STORE-19.** A store built for checking records, with each copied object,
  its object type and its size. It refuses reading an object, or obtaining it
  to change, as another type, and as a type of another size, each with its
  own named reason. A store that checks nothing need record neither.

### Every operation names its transaction

- **STORE-6.** Every operation on a reference takes the transaction it is
  done in. That holds for all of them:
  - reading the object;
  - getting the object to change it;
  - creating an object;
  - removing an object;
  - assigning a reference held in an object, including assigning null.

  No operation on a reference works without a transaction. A process that only
  reads passes the published transaction it holds.
- **STORE-7.** The store records, for each object, the transaction that last
  changed it. That record is what STORE-21 and STORE-11 rest on: the store
  knows whether this transaction has already made its copy, and does no work
  the transaction has already done.
- **STORE-8.** Every transaction has a number, and numbers increase from one
  published transaction to the next. The number is a typed number that this
  repository defines, the same type on every store. The numbers are one
  store's own: the same number in two stores names two unrelated
  transactions. A structure built from fixed objects stamps each of its
  nodes with the number of the transaction that made it, to know which of
  them the open transaction made and may still change.

### Reading

- **STORE-10.** Reading a reference in a transaction gives the object as that
  transaction holds it, read-only, never a copy.
- **STORE-11.** A read in the open transaction sees that transaction's own
  changes: an object it created and its own copy of an object it changed. An
  object it removed is no longer there to read (STORE-14).
- **STORE-12.** A read in a published transaction takes no lock and never
  waits for the writer, and sees the same state whatever is published
  meanwhile.
- **STORE-13.** Once the segments needed by a read are available through
  this store's own provider, a successful read allocates no memory, builds
  no diagnostic text and searches no container that grows with the size of
  the database. Available means mapped in that provider's own segment space
  or mapped open, with its existing required first-use validation completed;
  another open's mapping is not sufficient. Both checked and unchecked stores
  may perform the allocation, resource and validation work required to admit
  an existing segment not yet available there. This includes a provider's
  existing deferred first-use body checksum after mapping. The exception
  permits no arbitrary first-read caches, repeated per-read admission work,
  or new eager checksum scan of every handle segment. A caller need not
  explicitly prepare every target before reading it. Admission failure
  propagates the provider's exception through runtime and stored references,
  `readonly` operations and their wrappers to the calling storage boundary;
  named damage errors remain distinct from genuine I/O failures. A higher
  binding owns translation at its boundary, including Python. gyldan-store
  imports no file-provider error type. This does not change STORE-12's locking
  rules, existing provider validation policy, or the transaction selected.
- **STORE-14.** Every store refuses, with a named reason, reading, obtaining
  to change or removing through a null reference to a copied object. Every
  store also refuses, with another named reason, reading or obtaining to
  change through a reference to a copied object that has no object in the
  transaction given: an object removed in that transaction or before it, or
  created after it. A fixed reference differs in two ways:
  - reading through a null one gives a null address;
  - a fixed object is never removed, so the only fixed reference with no
    object in a transaction is one to an object created after it. Reading
    through that one is refused, with the same named reason, by a store built
    for checking (STORE-32). A store that checks nothing is not required to
    look, because the look would be paid for by every read.
- **STORE-15.** What a read in a published transaction returns stays valid for
  as long as that transaction is held. What a read in the open transaction
  returns stays valid until that object is next obtained to change or is
  removed, or the transaction ends.

### Writing

- **STORE-20.** An object is changed only in the open transaction.
- **STORE-21.** Asking for a copied object to change gives the transaction's
  own copy. It is made on the first request in that transaction, and the
  store's table is changed then, once. Later requests in the same transaction
  return the same copy and change nothing. The reference does not change.
- **STORE-22.** Assigning a reference held in an object changes that object,
  so the object must be the open transaction's own. The assignment takes the
  transaction so that the store can hold it to that. A store built for
  checking refuses an assignment into an object that a published transaction
  can reach.
- **STORE-23.** An object obtained to change is used only within the
  transaction that gave it. A store built for checking detects its use after
  that transaction is published or abandoned.
- **STORE-24.** A new object is created in the open transaction: zero-filled,
  then initialised by the caller, then given its reference. If initialising
  fails, no reference is handed out. In PlainStore and TestStore, layout
  preparation refuses a nested allocation in the same writer with a named
  transaction fault. This does not restrict nesting in the caller's initializer
  or allocations in another store's writer.
- **STORE-25.** A copied object can be removed in the open transaction. Later
  transactions have no object for its reference; earlier ones still do.
  Removing through a reference that has no object in the open transaction
  changes nothing and reports that the object was absent.
- **STORE-26.** A fixed object is written only in the transaction that created
  it.
- **STORE-27.** A transaction that is abandoned leaves nothing that any other
  transaction, earlier or later, can see.
- **STORE-28.** A store offers, in the open transaction, a new fixed object
  that is a byte-for-byte copy of an existing one. The original is not
  changed, and the stored references in the copy name what those in the
  original name. This is how a structure built from fixed objects copies a
  published node to change it, since an object that holds stored references
  cannot be copied by assignment.
- **STORE-29.** A fixed object is aligned as its type asks. Bytes whose size
  is known only when they are written are aligned as the caller asks. Every
  store gives an alignment of up to 4096 bytes. Making room for an object is
  refused, with a named reason for each case, when:
  - the size asked for is zero;
  - the size is more than the largest object the store can hold;
  - the alignment asked for is stricter than 4096 bytes;
  - the store has no room left.

  Each store states the largest object it can hold, and refuses for size in
  no other case. The refusal is the same whichever call needed the room:
  creating a fixed or a copied object, copying a fixed object (STORE-28), or
  the first request to change a copied object (STORE-21). A refused call
  hands out no reference and changes nothing: the next object lands where it
  would have landed.

### What a structure holds for its user

- **STORE-16.** A value that a structure holds for its user, such as a tree's
  value, a list's entry or a map's value, is one of two things: plain data
  (`PlainValue` of gyldan-base), or a reference of the store. A reference to
  a fixed object can be held on any store; a reference to a copied object
  only on a store that offers copied objects. This repository says so once,
  as a concept. Every structure uses that concept and defines none of its
  own.
- **STORE-17.** A reference is held in its stored form. It is given to the
  structure, and read back from it, in its runtime form. Plain data is held
  as it is. The definition gives, for each kind of value, the form that is
  held and what a read returns, and the two operations every structure
  needs: reading a held value, and writing one in the open transaction, into
  an object that is the transaction's own (STORE-22). A null reference is a
  value like any other. A runtime reference is always held as a reference,
  even where its type would also pass as plain data.

### What a store guarantees to the database above

- **STORE-30.** Where a store puts an object depends only on the sequence of
  calls made to it and on its configuration. It does not depend on time,
  addresses, thread timing or the order in which a hash container yields its
  entries. Two stores given the same calls hold the same bytes.
- **STORE-31.** A structure, for its part, makes the same calls for the same
  input. It never orders work by address or by hash order.
- **STORE-32.** Checking is a compile-time choice of the store, not of the
  structure. The same structure source runs on a checking store and on one
  that checks nothing. Every store says which it is, as a compile-time
  constant of a type this repository defines, so that a test, and a store
  built on top of another, can ask and need no other repository to do so.
- **STORE-33.** Every number a structure keeps in an object is in one byte
  order on every machine: big-endian, through the fixed-order numbers of
  gyldan-base. The stored form of a reference is one word of eight bytes,
  and in a store whose memory can be kept in a file that word is big-endian
  too. No store records or checks a byte order.

### The two stores supplied here

- **STORE-40.** The **plain store** keeps objects in ordinary process memory
  and meets every requirement above, including that a published transaction
  keeps its own state. It is the simplest correct store, and the one a
  structure's speed is measured on. It is not built for checking: it refuses
  what every store must refuse (STORE-14, STORE-29) and detects nothing more.
- **STORE-41.** The **test store** meets the definition, is built for
  checking, and also:
  - counts reads, writes, creations and removals, by object type;
  - can move an object every time it is copied, so that a stale reference is
    caught;
  - can fail the Nth creation, so that a structure's behaviour on failure is
    tested;
  - can be given a largest size for an object, and can be told that it has
    no room left, so that each refusal of STORE-29 is provoked;
  - detects the faults of STORE-22 and STORE-23, an operation given no
    transaction or the wrong one, a read of an object as a type it is not or
    as a type of another size (STORE-19), and a read through a fixed
    reference to an object created after the transaction given (STORE-14),
    each with its own named reason;
  - gives the same result for the same calls.
- **STORE-42.** Neither store uses a file, a lock, or anything of
  gyldan-generations.
- **STORE-43.** Each structure repository tests itself on these two stores
  and needs no other.

### Tests another repository runs

- **STORE-44.** The conformance suite is supplied in a form another
  repository can run on a store of its own. It is a typed test over worlds
  (TEST-2 of gyldan-testing). A world names a store, and how a transaction on
  it is opened, published, abandoned and held: the four calls the plain store
  offers. This repository defines that world once, as a concept. A
  structure's test against a model that another repository runs takes the
  same world.

## Interface contract

[API.md](API.md) selects the public names, signatures, associated types,
mutable-lease/prepared-slot operations and reusable StoreWorld contract.
It supersedes the older illustrative signatures previously in this section.
The behavior requirements above remain authoritative.

The selected vocabulary preserves the macOS reference implementation's
`read`, `write`, `create`, `remove`, `load`, `store`, `as` and null operations.
Read-only results retain their existing const-reference/pointer forms; mutable
access uses checked-capable write leases. Stored extraction/assignment names
its transaction. The owner accepted one to eight nonzero bytes for object-type names; STORE-18
and API.md record that domain.

## Tests required

- A conformance suite that any store can be run against, written over a
  world (STORE-44), covering STORE-6 to STORE-29. It is run here on the
  plain store and the test store, and by gyldan-generations and
  gyldan-object-table on theirs. It asks the store whether it is built for
  checking (STORE-32), and provokes what only a checking store detects only
  on a store that says it is. It includes:
  - each refusal of STORE-14, by its named reason, and removal through a
    reference that has no object reporting absent (STORE-25);
  - on a checking store, a read through a fixed reference to an object
    created after the transaction given, refused by the same named reason
    (STORE-14);
  - the refusal of an object of zero size and of an alignment stricter than
    4096 bytes, each by its named reason, with the next object landing where
    it would have (STORE-29);
  - a read's result still valid, and unchanged, after later transactions are
    published and after other objects are created and changed (STORE-15);
  - a copy of a fixed object equal to its original byte for byte, with the
    original unchanged (STORE-28);
  - a reference read as another type and back naming the same object
    (STORE-9).
- A compile-time check that an object can hold a stored reference to its own
  type (STORE-5).
- What a structure holds (STORE-16, STORE-17):
  - compile-time checks that plain data and a fixed reference are accepted on
    any store, a reference to a copied object only on a store that offers
    them, and a type that is neither is refused;
  - a compile-time check that a runtime reference is held in its stored form
    and never as plain data;
  - a held reference written in a transaction and read back in its runtime
    form, a null one among them, and plain data read back in place.
- Object types (STORE-18): names of one and of eight characters accepted; an
  empty name and one of nine characters refused by name, and at compile time
  where the name is a constant; different names, among them two that differ
  only in length, give different types; no name gives the value zero-filled
  memory holds.
- The test store's own detections: each fault of STORE-41 is provoked and is
  reported by its named reason, including a read as the wrong type through a
  reference whose type was changed (STORE-9) and a read as a type of another
  size (STORE-19).
- The test store's limits: an object larger than the largest size it was
  given, and one asked for when it was told it has no room, are refused by
  their named reasons and change nothing (STORE-29).
- Determinism (STORE-30): the same calls twice give the same bytes.
- A check that a successful read on the plain store allocates nothing.
- STORE-13: reads of targets admitted by the current provider allocate
  nothing, build no diagnostic text and make no database-growing search.
  Providers with segment admission run separate unmapped-target success and
  failure cases, plus a mapped-but-unverified target whose first body checksum
  is followed by an ordinary cheap read. Another open mapping the same segment
  must not bypass the current provider's admission. Exercise actual runtime
  and stored references and their `readonly` wrappers in both checking forms;
  success preserves the selected transaction, and failure preserves the
  original provider exception, including named damage distinct from I/O.
  These tests require no caller preparation or new eager checksum scan and
  permit no unrelated first-read cache or repeated admission overhead.

## Out of scope

- Segments, segment pointers, generations, publication to other processes:
  [gyldan-generations](../../gyldan-generations/dev-docs/REQUIREMENTS.md).
- A store that resolves a reference through a table of object ids:
  [gyldan-object-table](../../gyldan-object-table/dev-docs/REQUIREMENTS.md).
- Tiers. The definition names no segment and no tier, so it has no reason
  for a reference that crosses from one tier into another. The store that
  has tiers, gyldan-generations, refuses that with a reason of its own.
- Any data structure.
- Reclaiming the space of objects no state can reach.

## Settled choices

Choices that need no further decision.

- **The plain store reclaims nothing** until it is destroyed.

## Deferred

Not in the first build. Each is an addition that can be made later without
undoing what is built first.

- **Named roots.** The first build's definition offers no fixed places for a
  database to keep the roots of its structures. gyldan-engine keeps them
  through gyldan-generations. Adding them is an addition to the definition;
  no structure uses roots.

Decisions that go with them, to be made then:

- **Whether named roots are part of the definition.** A database needs a few
  fixed places to keep the roots of its structures. If the definition offers
  them, gyldan-engine can be written against this repository alone. If it
  does not, the engine also uses gyldan-generations directly.

## Open decisions

None.
