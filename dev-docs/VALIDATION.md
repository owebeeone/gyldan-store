# Store implementation validation

16 November 2026. First ordinary-memory implementation; no production
generation/file-provider integration is claimed.

## Platform results

GCI ran the same working-source bundle, including explicit base and testing
dependencies, concurrently across these targets. All **37 CTest checks passed
in both Debug and Release** on every target, with warnings treated as errors
for the C++ suite, followed by package installation.

| GCI target | Actual environment/compiler |
| --- | --- |
| rpi | Native ARM64 Debian, GCC 14.2.0, zt-rpi |
| win-x86 | Windows x64, MSVC 19.44.35228.0, zt-dabeest |
| win-x86-magenta | Windows x64, MSVC 19.33.31630.0, zt-magenta |
| macos-arm | Native macOS ARM64, Apple Clang 21.0.0.21000099, zt-macbook |
| macos-x86 | macOS x86_64 under Rosetta, same Apple Clang, zt-macbook |
| wsl-gcc | WSL Linux x86_64, GCC 14.3.0, zt-dabeest |
| wsl-clang | WSL Linux x86_64, Clang 18.1.8, zt-dabeest |

The win-x86 aliases select x64, not 32-bit builds. Rosetta testing does not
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
