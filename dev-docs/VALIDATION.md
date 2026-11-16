# Store implementation validation

16 November 2026. First ordinary-memory implementation; no production
generation/file-provider integration is claimed.

## Plain-value preparation used by radix-map

Prepared plain writes now capture the exact object representation, preserving
padding independently of the source's later mutation and token moves. Runtime
reference captures still retain their ownership. The updated 54-check suite
passed Debug and Release on all seven platforms in
`~/.gci/runs/20261116-232957-7cxuipqo/summary.json`, manifest
`7410289529e412fc0f69e6596a9e4bc8e4ee40b6c2a5a00dc2bce4167cb5b81f`.
Clang ASan/UBSan passed the same suite in
`~/.gci/runs/20261116-234314-4p34d8me/summary.json`, same manifest.

## Shared-pointer test binding

The added `testing::SharedStore` is a genuinely allocation-only provider over
shared ownership; it does not reuse PlainStore's implementation. Runtime
handles/leases may pin allocations. Persistent fields are eight-byte IDs and
typed persistent payloads still require StoreObject. A separate SharedObject
heap helper tests nontrivial nonthrowing destructors without relaxing that rule.

The expanded suite passed **53 CTest checks in both Debug and Release on all
seven targets** listed below. This includes five allocation conformance cases
on the shared world; construction, last-owner destruction and constructor
failure; lawful exact cloning of reference-bearing objects; prepared array
slots; stale epochs and identity reuse; ownership/type checks; zero-allocation
reads; concurrent snapshot reads during publication; and byte-allocation
round-trips. Source and installed consumers use SharedStore without GoogleTest
linkage. New headers also compile individually with warnings treated as errors.

Full-matrix evidence:
`~/.gci/runs/20261116-225232-egm5jxk5/summary.json`, manifest
`7b23f98064d0d3d9da969f82f22d3ea3f6d6635ab75016c4fa30627157c10efa`.

Clang AddressSanitizer/UndefinedBehaviorSanitizer passed the same 53 checks:
`~/.gci/runs/20261116-225434-e9olh4co/summary.json`, manifest
`a72c33f854c23c17aa8606e3957c38b91e1a600947e06fc451aaacad0d45b0a4`.

The byte-reference conformance case also exposed and fixed an existing checked
store assignment issue: a variable-size byte allocation is an opaque handle,
not a typed one-byte object. Assignment now checks identity/domain/visibility;
typed reads still validate exact type/extent. No base admissibility rule changed.
Radix-map itself remains unimplemented; these are provider/support results.

## Original platform acceptance baseline

GCI ran the same working-source bundle, including explicit base and testing
dependencies, concurrently across these targets. All **37 CTest checks passed
in both Debug and Release** on every target, with warnings treated as errors
for the C++ suite, followed by package installation.

| GCI target | Actual environment/compiler |
| --- | --- |
| rpi | Native ARM64 Debian, GCC 14.2.0, zt-rpi |
| win11-x64-ntfs | Windows x64, MSVC 19.44.35228.0, Windows 11 |
| win10-x64-ntfs | Windows x64, MSVC 19.33.31630.0, Windows 10 |
| macos-arm | Native macOS ARM64, Apple Clang 21.0.0.21000099, macOS |
| macos-x86 | macOS x86_64 under Rosetta, same Apple Clang, macOS |
| wsl-gcc | WSL Linux x86_64, GCC 14.3.0, Windows 11 |
| wsl-clang | WSL Linux x86_64, Clang 18.1.8, Windows 11 |

The win11-x64-ntfs aliases select x64, not 32-bit builds. Rosetta testing does not
substitute for a separate physical Intel Mac.

Controller evidence: `~/.gci/runs/20261116-201430-t70bqooo/summary.json` and
per-target logs. Combined source manifest:
`0a03fb271ccf7e3278148ed26b901c1838cc22ae130806f33cc88ad93e6fafc4`.
Documentation written after a run changes a later source manifest without
changing its tested implementation.

Clang AddressSanitizer and UndefinedBehaviorSanitizer passed the same 37 checks
through GCI's sanitize preset. Evidence:
`~/.gci/runs/20261116-201527-q6f7kt11/summary.json`, manifest
`e81c1b693e5086cd17f29cbf2be05e29a51942d651cc9a9c46d7ad118e1a6405`.

## What the checks exercise

- Exported allocation conformance on plain, checking and an external
  allocation-only facade; exported copying conformance on both copying worlds.
- Immutable snapshots, first-write relocation, same-transaction reuse,
  absent removal, null behavior, automatic and explicit abandonment.
- Stored-field ownership, wrong store/type/size/alignment, future fixed
  references, stale leases/slots and candidate-number reuse after abandonment.
- Eight-byte big-endian stored words, incomplete self references, arrays,
  prepared writes and provider-independent lease contexts.
- Lawful object/field cloning, exact fixed copies including nonzero padding
  and noncopyable stored references, initializer exception propagation.
- All four allocation refusals, host-memory-policy refusal, failure before
  installing a first copy, unchanged failed-allocation placement and restored
  allocation cursor after abandonment.
- Deterministic logical images, typed counters, fixed-byte write counting and
  explicitly bounded traces.
- Concurrent immutable readers during repeated writer publication. A scoped
  global ordinary-allocation ABI probe plus a refusing payload-memory policy
  verifies 10,000 read/resolve sequences without allocation.
- Every public header compiled in isolation; shared lexical source checks;
  independent source and installed consumers, including multiple translation
  units and production use without GoogleTest linkage.

## Boundaries

This is deliberately a retained-memory provider, not a persistence or memory
reclamation implementation. Callback alias escape and prepared-token protocol
violations remain caller preconditions; arbitrary raw C++ writes cannot be
intercepted. Layout specializations must describe all nontrivial members.
Diagnostics are inspected quiescently; traces explicitly report truncation
after 4096 operations. Source checks are lexical guards, not a semantic proof.
The suite does not establish production segment admission, durability,
cross-process behavior or performance benchmarks. GitHub Actions was neither
triggered nor inspected.
