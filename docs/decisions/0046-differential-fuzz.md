# Decision 0046: Bounded Local Differential Smoke

Use Python unbounded integers rather than the existing small C++ oracle for
new full-width checked arithmetic. The generated reference explicitly tests
type bounds and signed division/remainder semantics, so no overflowing C++
operation can silently become the expected result. F32/F64 smoke values are
small exactly representable dyadics only; the dedicated floating suite owns
NaN, infinities, signed zero, and backend-flag regressions.

Keep the aggregate gate deterministic and bounded: fixed integer/float
boundaries plus two generated programs per published seed, GCC debug/release
execution, two malformed-input seeds, input/output/error-count/time limits,
and a short reducer. The default failure directory is persistent and uses
create-new writes, preserving old findings. Injection self-tests substitute a
wrong oracle observation and a false parser-acceptance observation; they
verify detector and reducer behavior without altering compiler semantics.

The smoke is local regression evidence. It is not a comprehensive fuzzer,
does not make the compiler formally verified, and cannot establish Clang/LLD
or platform parity. Reproduction and numeric limits are in
[differential-fuzz.md](../differential-fuzz.md).
