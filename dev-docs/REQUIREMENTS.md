# gyldan-store: requirements

Status: 16 November 2026. Requirements, with proposed interfaces. A signature
marked *proposed* is a starting point for review, not a decision. This is the
repository most others are written against, so its interface is the first to
settle.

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
transaction.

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
  published transaction to the next. A structure built from fixed objects
  stamps its own nodes with it, to know which of them the open transaction
  made and may still change.

### Reading

- **STORE-10.** Reading a reference in a transaction gives the object as that
  transaction holds it, read-only, never a copy.
- **STORE-11.** A read in the open transaction sees that transaction's own
  changes: an object it created and its own copy of an object it changed. An
  object it removed is no longer there to read (STORE-14).
- **STORE-12.** A read in a published transaction takes no lock and never
  waits for the writer, and sees the same state whatever is published
  meanwhile.
- **STORE-13.** A successful read allocates no memory, builds no text and
  searches no container that grows with the size of the database. This is the
  cost every other gyldan repository multiplies.
- **STORE-14.** Every store refuses, with a named reason, reading, obtaining
  to change or removing through a null reference to a copied object. Every
  store also refuses, with another named reason, reading or obtaining to
  change through a reference that has no object in the transaction given: an
  object removed in that transaction or before it, or created after it. A
  fixed reference differs in one way: reading through a null one gives a null
  address.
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
  fails, no reference is handed out.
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

### What a store guarantees to the database above

- **STORE-30.** Where a store puts an object depends only on the sequence of
  calls made to it and on its configuration. It does not depend on time,
  addresses, thread timing or the order in which a hash container yields its
  entries. Two stores given the same calls hold the same bytes.
- **STORE-31.** A structure, for its part, makes the same calls for the same
  input. It never orders work by address or by hash order.
- **STORE-32.** Checking is a compile-time choice of the store, not of the
  structure. The same structure source runs on a checking store and on one
  that checks nothing.

### The two stores supplied here

- **STORE-40.** The **plain store** keeps objects in ordinary process memory
  and meets every requirement above, including that a published
  transaction keeps its own state. It is the simplest correct store, and the one a
  structure's speed is measured on.
- **STORE-41.** The **test store** meets the definition and also:
  - counts reads, writes, creations and removals, by object type;
  - can move an object every time it is copied, so that a stale reference is
    caught;
  - can fail the Nth creation, so that a structure's behaviour on failure is
    tested;
  - detects the faults of STORE-22 and STORE-23, an operation given no
    transaction or the wrong one, and a read of an object as a type it is
    not, each with its own named reason;
  - gives the same result for the same calls.
- **STORE-42.** Neither store uses a file, a lock, or anything of
  gyldan-generations.
- **STORE-43.** Each structure repository tests itself on these two stores
  and needs no other.

## Interface (proposed)

Namespace `gyldan::store`. A store is a traits class, `S` below. It supplies
two transaction types and the reference types.

```cpp
// S::transaction   the open transaction: reads and writes
// S::published     a published transaction: reads only
//   both offer:    TransactionNumber number() const noexcept;   // STORE-8
//
// S::ref<T>, S::stored_ref<T>               references to copied objects
// S::fixed_ref<T>, S::stored_fixed_ref<T>   references to fixed objects

template<class S> concept AllocationStore = /* transaction, published, fixed_ref, stored_fixed_ref */;
template<class S> concept CopyingStore    = AllocationStore<S> /* and ref, stored_ref */;
```

The reference to a copied object, `S::ref<T>`. Every operation that reaches an
object takes the transaction (STORE-6):

```cpp
template<class T>                                          // T need not be complete here (STORE-5);
class ref {                                                // each operation requires base::StoreObject<T>
public:
    constexpr ref() noexcept;                              // null
    static constexpr ref null() noexcept;
    constexpr bool is_null() const noexcept;
    friend constexpr bool operator==(ref, ref) noexcept;

    template<class U> constexpr ref<U> as() const noexcept;   // a named change of type (STORE-9)

    // Each of these throws InvalidReference for null; readonly and writable
    // also throw it when the transaction has no object (STORE-14).
    const T& readonly(const published&) const;             // STORE-12, STORE-15
    const T& readonly(const transaction&) const;           // STORE-11, STORE-15
    T&       writable(transaction&) const;                 // STORE-21

    template<std::invocable<T&> Initialise>
    static Created<ref, T> create(transaction&, Initialise&&);   // STORE-24

    Removal remove(transaction&) const;                    // STORE-25: absent if there is no object
};
```

The stored form, `S::stored_ref<T>`, is what an object holds. It offers the
same operations, so that a structure writes `leaf.next.readonly(tx)`, and it
is assigned only through the transaction (STORE-22):

```cpp
template<class T>                                          // as ref: T need not be complete here
class stored_ref {                                         // 8 bytes; zero is null
public:
    stored_ref() noexcept = default;
    stored_ref(const stored_ref&) = delete;
    stored_ref& operator=(const stored_ref&) = delete;

    ref<T> get() const noexcept;                           // the reference it holds

    void assign(transaction&, ref<T>);                     // the holder must be the transaction's own
    void clear(transaction&);                              // assign null

    const T& readonly(const published&) const;
    const T& readonly(const transaction&) const;
    T&       writable(transaction&) const;

    template<std::invocable<T&> Initialise>
    T&   create(transaction&, Initialise&&);               // create an object and assign its reference
    Removal remove(transaction&);                          // remove the object and clear
};
```

The reference to a fixed object, `S::fixed_ref<T>`:

```cpp
template<class T>
class fixed_ref {
public:
    constexpr fixed_ref() noexcept;                        // null
    constexpr bool is_null() const noexcept;
    friend constexpr bool operator==(fixed_ref, fixed_ref) noexcept;

    const T* readonly(const published&) const;             // null for null
    const T* readonly(const transaction&) const;
    T*       writable(transaction&) const;                 // STORE-26: only in the creating transaction

    // A new fixed object, zero-filled then value-initialised.
    static Allocated<fixed_ref, T> create(transaction&);
    // A new fixed object that is a byte-for-byte copy of `from` (STORE-28).
    static Allocated<fixed_ref, T> copy(transaction&, const T& from);
    // For fixed_ref<std::byte>: `size` zero-filled bytes at `alignment`, for
    // data whose size is known only when it is written.
    static Allocated<fixed_ref, T> allocate(transaction&, base::ByteCount size, base::Alignment alignment);

    template<class U> constexpr fixed_ref<U> as() const noexcept;   // a named change of type
};
// stored_fixed_ref<T>: get, assign(transaction&, fixed_ref<T>), clear(transaction&),
// readonly and writable, as stored_ref.
```

Results are named types, not pairs:

```cpp
template<class Ref, class T> struct Created   { Ref ref; T& object; };
template<class Ref, class T> struct Allocated { Ref ref; T* address; };
enum class Removal { removed, absent };
```

A refusal has a named reason (STORE-14, STORE-41):

```cpp
enum class ReferenceFault {
    null_reference,          // an operation through a null reference to a copied object
    no_object,               // the transaction given has no object for the reference
    // detected by a store built for checking:
    other_type,              // a read of an object as a type it is not
    holder_not_own,          // STORE-22
    used_after_transaction,  // STORE-23
    wrong_transaction,       // no transaction, or one that is not this store's open one
};
class InvalidReference : public std::logic_error {
public:
    ReferenceFault fault() const noexcept;
};
```

An object type names itself, so that a checking store can refuse a read as
another type, including a read through a reference whose type was changed
with `as` (STORE-9):

```cpp
struct Leaf {
    static constexpr store::ObjectType store_type = store::ObjectType::of("leaf");
    // ...
};
```

How a transaction is opened and published is not part of what a structure
sees. The plain store and the test store offer it as:

```cpp
class PlainStore {            // and TestStore, with the additions of STORE-41
public:
    published   latest() const;               // the newest published transaction
    transaction begin();                      // one open transaction at a time
    published   publish(transaction&&);       // it becomes the newest published transaction
    void        abandon(transaction&&);       // STORE-27
};
```

## Tests required

- A conformance suite that any store can be run against, covering STORE-6 to
  STORE-28. It is run here on the plain store and the test store, and by
  gyldan-generations and gyldan-object-table on theirs. It includes:
  - each refusal of STORE-14, by its named reason, and removal through a
    reference that has no object reporting absent (STORE-25);
  - a read's result still valid, and unchanged, after later transactions are
    published and after other objects are created and changed (STORE-15);
  - a copy of a fixed object equal to its original byte for byte, with the
    original unchanged (STORE-28);
  - a reference read as another type and back naming the same object
    (STORE-9).
- A compile-time check that an object can hold a stored reference to its own
  type (STORE-5).
- The test store's own detections: each fault of STORE-41 is provoked and is
  reported by its named reason, including a read as the wrong type through a
  reference whose type was changed (STORE-9).
- Determinism (STORE-30): the same calls twice give the same bytes.
- A check that a successful read on the plain store allocates nothing.

## Out of scope

- Segments, segment pointers, generations, publication to other processes:
  [gyldan-generations](../../gyldan-generations/dev-docs/REQUIREMENTS.md).
- A store that resolves a reference through a table of object ids:
  [gyldan-object-table](../../gyldan-object-table/dev-docs/REQUIREMENTS.md).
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
