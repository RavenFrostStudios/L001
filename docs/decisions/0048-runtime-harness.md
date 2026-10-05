# Decision 0048: Runtime harness evidence boundary

The Section 25.3 harness ships equivalent deterministic input contracts and a
small reference oracle for six workloads. Candidate processes use a versioned
JSON stdin/stdout protocol and are checked against full canonical reference
results before their timing samples are considered valid. Input and fixture
checksums, exact implementation version/flags/source hashes, machine details,
warmup/repeat counts, and build time are recorded separately from run samples.

The local fake implementation is a protocol smoke, not a language comparison.
Raw timing samples and descriptive median/spread live apart from empty
performance/memory claim arrays. RSS is unmeasured, and every report labels the
full runtime/memory gate unrun. The smoke timings include process startup and
JSON transport. Any later claim needs independently reviewed
L001/Python/C++ implementations with equivalent algorithms, checked behavior,
data layout, I/O, build flags, and a controlled measurement environment.
