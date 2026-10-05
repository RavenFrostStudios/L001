# 0030: std.array operations and integer heapsort

`std.array` operates on uniquely owned `Array<T>` with Copy elements. `len` and
`capacity` take `&Array<T>` and return `USize` in O(1). `push` takes
`&mut Array<T>, T`, appends one element, and grows capacity geometrically:
amortized O(1), worst-case O(n) time for reallocation. `pop` takes
`&mut Array<T>` and returns `Option<T>` in O(1), yielding `None` on empty arrays
without reading storage. Pop decreases length but does not shrink capacity.

`reserve(&mut a, additional)` ensures capacity is at least
`len(a) + additional`, preserving length and elements. It is O(1) when no growth
is needed and O(n) when it reallocates; overflow and OOM trap. Capacity never
decreases during push, pop, reserve, or sort. No exact post-growth capacity is
promised. `clone(&a)` is O(n) time and storage, yielding independent backing and
the same length/elements, but not necessarily the same capacity.

`sort(&mut a)` is currently defined only for `Array<I64>` and `Array<U64>`.
It uses deterministic in-place heapsort, with O(n log n) worst-case time and
O(1) auxiliary element storage. Ordering is ascending and **unstable**: equal
elements need not retain their original relative positions. Sorting leaves
length, capacity, and the multiset of elements unchanged. Float sorting and
stable sorting are not supported; neither has an ordering contract here.

The MIR verifier checks operation arity, borrow mutability, result type, and
the sort element restriction before C emission. The generated sift-down loop
guards index arithmetic before forming `2 * root + 1`. GCC debug/release
fixtures exercise empty pop, duplicate-heavy sorts, I64/U64 boundaries,
multiset preservation, capacity behavior, and clone independence.
