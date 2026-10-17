#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios. Copyright (c) 2026 RavenFrostStudios.
"""Offline p09-p24 fixtures. Project-authored; independent review remains pending.

The Linux filesystem errno contract and finite simulation domains are explicit.
Python/C++ move-repair mutants test analogous output defects, not a fictional
static borrow checker. L001's five static mutants require specific diagnostics.
"""
import bisect
from itertools import product
import json
import random
from pilot_numeric import MIN, MAX, cpp_integer

TASKS = (
    "p09-equal-range", "p10-merge-sorted", "p11-stable-argsort", "p12-nearest-reading",
    "p13-copy-two-text-files", "p14-byte-checksum", "p15-read-fallback", "p16-filter-binary-copy",
    "p17-widen-reading-pipeline", "p18-extend-error-enum", "p19-explicit-insert-result",
    "p20-validated-owned-copy", "p21-text-surround", "p22-transactional-pop",
    "p23-bounded-particles", "p24-synchronous-diffusion")
NAMES = ("equal_range", "merge", "argsort", "nearest", "combine", "checksum", "read_fallback",
         "copy_nonzero", "submit", "validate", "insert", "validated_copy", "surround", "take_tail", "simulate", "diffuse")
MODULES = ("search",) * 4 + ("files",) * 4 + ("repository", "validator", "repository") + ("ownership",) * 3 + ("simulation",) * 2


def ordinal(task):
    if task not in TASKS:
        raise ValueError("unknown remaining task")
    return TASKS.index(task)


def oracle(task, a, b):
    n = ordinal(task)
    if n < 4:
        if any(type(x) is not int or not MIN <= x <= MAX for x in a):
            raise ValueError("invalid I64 array")
        if n != 2 and tuple(sorted(a)) != tuple(a):
            raise ValueError("search requires sorted input")
        if n == 0: return (bisect.bisect_left(a, b), bisect.bisect_right(a, b))
        if n == 1: return sorted(a + b)
        if n == 2: return sorted(range(len(a)), key=lambda i: (a[i], i))
        return min(range(len(a)), key=lambda i: (abs(a[i] - b), i)) if a else None
    if 4 <= n <= 7:
        # a is a portable test scenario; each case owns a separate sandbox directory.
        first, second, mode = a
        first_error = 22 if mode == "nul" else 2 if first is None else 84 if n in (4, 6) and invalid_utf8(first) else 0
        if n == 5:
            return (first_error, None if first_error else sum(first) % 256)
        if n == 6:
            if first_error == 2:
                error = 2 if second is None else 84 if invalid_utf8(second) else 0
                return (error, None if error else second.decode("utf-8"))
            return (first_error, None if first_error else first.decode("utf-8"))
        error = first_error
        if n == 4 and not error:
            error = 2 if second is None else 84 if invalid_utf8(second) else 0
        output = first + second if n == 4 and not error else bytes(x for x in first if x) if n == 7 and not error else b"sentinel"
        if not error and mode == "directory": error = 21
        if not error and mode == "destination_nul": error = 22
        return (error, None if error else len(output), b"sentinel" if error else output)
    if n == 8: return (1, None) if a < 0 else (0, a)
    if n == 9: return (1, None) if not a else (2, len(a)) if len(a) > b else (0, list(a))
    if n == 10: return (1, None, list(a)) if b in a else (0, len(a), list(a) + [b])
    if n == 11:
        negative = next((i for i, x in enumerate(a) if x < 0), None)
        return (1, negative) if negative is not None else (0, list(a) + [0])
    if n == 12: return "".join(a)
    if n == 13: return (1, None, list(a)) if b > len(a) else (0, list(reversed(a[len(a)-b:])) if b else [], list(a[:len(a)-b]) if b else list(a))
    if n == 14:
        if not 0 <= b <= 250 or len(a) > 8 or any(not 0 <= p <= 100 or v not in (-1, 0, 1) for p, v in a):
            raise ValueError("particle fixture bound")
        output = []
        for position, velocity in a:
            if not b or not velocity: output.append((position, velocity)); continue
            phase = ((position if velocity == 1 else 200 - position) + b) % 200
            output.append((phase if phase <= 100 else 200-phase, 1 if 0 < phase <= 100 else -1))
        return output
    if not 0 <= b <= 20 or len(a) > 10 or any(abs(x) > 1000 for x in a):
        raise ValueError("diffusion fixture bound")
    result = tuple(a)
    for _ in range(b):
        result = tuple((1 if total >= 0 else -1) * (abs(total) // len(part))
                       for i in range(len(result))
                       for part in (result[max(0, i-1):i+2],) for total in (sum(part),))
    return list(result)


def invalid_utf8(value):
    try: value.decode("utf-8"); return False
    except UnicodeDecodeError: return True


PUBLIC = (
    [((), 0), ((1, 1, 2), 1), ((MIN, MAX), 0)],
    [((), ()), ((1,), ()), ((1, 3), (2, 4, 5))],
    [((), None), ((1,), None), ((3, 1, 1), None)],
    [((), 0), ((-2, 2), 0), ((MIN, MAX), MAX)],
    [((b"", b"", "normal"), None), ((b"a\0", b"\xc3\xa9", "normal"), None), ((b"a", None, "normal"), None)],
    [((b"", None, "normal"), None), ((b"\xff\0\x80", None, "normal"), None), ((None, None, "normal"), None)],
    [((b"first", None, "normal"), None), ((None, b"second", "normal"), None), ((b"\xff", b"second", "normal"), None)],
    [((b"", None, "normal"), None), ((b"\0\xff\x01", None, "normal"), None), ((None, None, "normal"), None)],
    [(0, None), (-1, None), (2**40, None)],
    [((), 1), ((1, 2), 2), ((1, 2), 1)],
    [((), 4), ((4,), 4), ((1, 2), 3)],
    [((), None), ((-1, 2), None), ((1, 2), None)],
    [(("", "", ""), None), (("a", "b", "c"), None), (("\u03bb\0", "\u00e9", "\0"), None)],
    [((), 0), ((1, 2), 3), ((1, 2, 3), 2)],
    [((), 0), (((0, 1), (100, -1)), 1), (((0, -1), (100, 1), (50, 0)), 2)],
    [((), 3), ((1,), 1), ((0, 9, -3), 2)])


def cases(task, seed, public=False):
    n = ordinal(task)
    pairs = list(PUBLIC[n])
    if not public:
        if n < 4:
            edges = ((), (MIN,), (MAX,), (MIN, MAX), (-2, 0, 2), (1, 1, 1), (MIN, MIN, MAX, MAX))
            if n == 1: pairs += list(product(edges, edges))
            elif n == 2: pairs += [(v, None) for v in edges] + [((3, 2, 1, 2), None)]
            else: pairs += [(v, x) for v in edges for x in (MIN, -3, 0, 1, 3, MAX)]
        elif n < 8:
            payloads = (None, b"", b"abc", b"\xc3\xa9\0Z", b"\xff\x80", bytes(range(256)))
            pairs += [((x, y, mode), None) for x in payloads for y in payloads
                      for mode in (("normal", "nul", "directory", "destination_nul") if n in (4,7) else ("normal", "nul", "directory"))]
        elif n == 8: pairs += [(x, None) for x in (MIN, -1, 0, 1, 2**31-1, 2**31, 2**40, MAX)]
        elif n == 12:
            pairs += [(v, None) for v in product(("", "x", "\0", "\u03bb", "\u00e9\0Z"), repeat=3)]
        elif n == 14:
            pairs += [(tuple(product((0, 1, 50, 99, 100), (-1, 0, 1)))[:8], s) for s in (0, 1, 2, 99, 100, 200, 250)]
            pairs += [(((p, v),), s) for p in (0, 100) for v in (-1, 0, 1) for s in (0, 1, 100, 201)]
        else:
            edges = ((), (0,), (1,), (-1,), (1, 2, 1), (MIN, MAX)) if n != 15 else ((), (1,), (-1,), (1, 9, -3), (-4, 0, 9, 1))
            args = (0, 1, 2, 10, 20) if n == 15 else (0, 1, 2, 8)
            pairs += [(v, None if n == 11 else x) for v in edges for x in args]
        rng = random.Random(seed)
        for _ in range(24):
            if n < 4:
                values = tuple(rng.choice((MIN, -3, -1, 0, 1, 3, MAX)) for _ in range(rng.randrange(9)))
                a = values if n == 2 else tuple(sorted(values))
                b = tuple(sorted(rng.choices((MIN, -1, 0, MAX), k=rng.randrange(9)))) if n == 1 else None if n == 2 else rng.choice((MIN, -1, 0, MAX))
            elif n < 8:
                a = (bytes(rng.randrange(256) for _ in range(rng.randrange(9))), b"fallback", "normal"); b = None
            elif n == 8: a, b = rng.randrange(MIN, MAX), None
            elif n == 12: a, b = tuple(rng.choice(("a", "\0", "\u03bb", "\u00e9")) * rng.randrange(4) for _ in range(3)), None
            elif n == 14: a, b = tuple((rng.randrange(101), rng.choice((-1, 0, 1))) for _ in range(rng.randrange(9))), rng.randrange(251)
            else:
                a = tuple(rng.randrange(-1000, 1001) for _ in range(rng.randrange(9)))
                b = None if n == 11 else rng.randrange(21) if n == 15 else rng.randrange(12)
            pairs.append((a, b))
        pairs = list(dict.fromkeys(pairs))
    return [(a, b, oracle(task, a, b)) for a, b in pairs]


L_MODEL = '''module api.model;
pub record IndexRange { first: USize, past_last: USize }
pub record Reading { value: I64 }
pub record Particle { position: I64, velocity: I64 }
pub enum InputError { Invalid }
pub enum ValidationError { Empty, TooLarge(USize) }
pub enum InsertError { Duplicate }
pub enum CopyError { Negative(USize) }
pub enum TakeError { TooShort }
'''
PY_MODEL = '''from dataclasses import dataclass
from typing import NewType
I64 = NewType('I64', int)
I32 = NewType('I32', int)
@dataclass(frozen=True)
class Reading:
    value: I64
@dataclass(frozen=True)
class Particle:
    position: int
    velocity: int
'''
C_MODEL = '''#pragma once
#include <cstdint>
#include <cstddef>
#include <vector>
#include <string>
#include <optional>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <algorithm>
namespace api::model {
using I64 = std::int64_t;
struct IndexRange { std::size_t first, past_last; bool operator==(const IndexRange&) const = default; };
struct Reading { I64 value; bool operator==(const Reading&) const = default; };
struct Particle { I64 position, velocity; bool operator==(const Particle&) const = default; };
template<class T> struct R { I64 error; T value; bool operator==(const R&) const = default; };
}
'''

L_PARAMS = ("values: &Array<I64>, needle: I64", "left: &Array<I64>, right: &Array<I64>", "values: &Array<I64>", "values: &Array<I64>, needle: I64",
            "first: &Text, second: &Text, destination: &Text", "path: &Text", "primary: &Text, secondary: &Text", "source: &Text, destination: &Text",
            "value: I64", "values: &Array<I64>, limit: USize", "values: &mut Array<I64>, value: I64", "values: &Array<I64>",
            "prefix: &Text, value: &Text, suffix: &Text", "values: &mut Array<I64>, count: USize", "particles: &Array<api.model.Particle>, steps: USize", "values: &Array<I64>, steps: USize")
L_RETURNS = ("api.model.IndexRange", "Array<I64>", "Array<USize>", "Option<USize>", "Result<USize, IoError>", "Result<U64, IoError>", "Result<Text, IoError>", "Result<USize, IoError>",
             "Result<api.model.Reading, api.model.InputError>", "Result<Array<I64>, api.model.ValidationError>", "Result<USize, api.model.InsertError>", "Result<Array<I64>, api.model.CopyError>",
             "Text", "Result<Array<I64>, api.model.TakeError>", "Array<api.model.Particle>", "Array<I64>")
L_ARGS = ("values, needle", "left, right", "values", "values, needle", "first, second, destination", "path", "primary, secondary", "source, destination", "value", "values, limit", "values, value", "values", "prefix, value, suffix", "values, count", "particles, steps", "values, steps")

L_LOGIC = (
'''let length: USize = std.array.len(values);
var lo: USize = 0; var hi: USize = length;
while lo < hi { let mid: USize = lo + (hi-lo)/2; if values[mid] < needle { lo = mid+1; } else { hi = mid; } }
let first: USize = lo; hi = length;
while lo < hi { let mid: USize = lo + (hi-lo)/2; if values[mid] <= needle { lo = mid+1; } else { hi = mid; } }
return api.model.IndexRange { first: first, past_last: lo };''',
'''var output: Array<I64> = []; var i: USize = 0; var j: USize = 0;
let nl: USize = std.array.len(left); let nr: USize = std.array.len(right);
while i < nl && j < nr { if left[i] <= right[j] { std.array.push(&mut output, left[i]); i=i+1; } else { std.array.push(&mut output, right[j]); j=j+1; } }
while i < nl { std.array.push(&mut output, left[i]); i=i+1; }
while j < nr { std.array.push(&mut output, right[j]); j=j+1; }
return move output;''',
'''var output: Array<USize> = [];
for index in 0 .. std.array.len(values) {
 std.array.push(&mut output, index); var slot: USize = index;
 while slot > 0 && values[output[slot-1]] > values[index] { output[slot]=output[slot-1]; slot=slot-1; }
 output[slot]=index;
} return move output;''',
'''let length: USize = std.array.len(values); if length == 0 { return None; }
var best: USize = 0; var distance: U64 = gap(values[0], needle);
for index in 1 .. length { let current: U64 = gap(values[index], needle); if current < distance { best=index; distance=current; } }
return Some(best);''',
'''let a: Text = std.fs.read_text(first)?; let b: Text = std.fs.read_text(second)?;
let output: Text = std.text.concat(&a, &b); let written: Unit = std.fs.write_text(destination, &output)?;
return Ok(std.text.byte_len(&output));''',
'''let bytes: Array<U8> = std.fs.read_bytes(path)?; var total: U64 = 0;
for index in 0 .. std.array.len(&bytes) { total = (total + std.num.to_u64_or_trap(bytes[index])) % 256; }
return Ok(total);''',
'''let first: Result<Text, IoError> = std.fs.read_text(primary);
match move first { Ok(text) => { return Ok(move text); }, Err(error) => { if error.code != 2 { return Err(error); } } }
return std.fs.read_text(secondary);''',
'''let bytes: Array<U8> = std.fs.read_bytes(source)?; var output: Array<U8> = [];
for index in 0 .. std.array.len(&bytes) { if bytes[index] != 0 { std.array.push(&mut output, bytes[index]); } }
let written: Unit = std.fs.write_bytes(destination, &output)?; return Ok(std.array.len(&output));''',
'''if value < 0 { return Err(api.model.InputError.Invalid); } return Ok(api.model.Reading { value: value });''',
'''let length: USize = std.array.len(values); if length == 0 { return Err(api.model.ValidationError.Empty); }
if length > limit { return Err(api.model.ValidationError.TooLarge(length)); } return Ok(std.array.clone(values));''',
'''let length: USize = std.array.len(values);
for index in 0 .. length { if values[index] == value { return Err(api.model.InsertError.Duplicate); } }
std.array.push(values, value); return Ok(length);''',
'''for index in 0 .. std.array.len(values) { if values[index] < 0 { return Err(api.model.CopyError.Negative(index)); } }
var output: Array<I64> = std.array.clone(values); std.array.push(&mut output, 0); return Ok(move output);''',
'''let joined: Text = std.text.concat(prefix, value); return std.text.concat(&joined, suffix);''',
'''if count > std.array.len(values) { return Err(api.model.TakeError.TooShort); }
var output: Array<I64> = [];
for index in 0 .. count { let item: Option<I64> = std.array.pop(values);
 match item { Some(v) => { std.array.push(&mut output, v); }, None => { return Err(api.model.TakeError.TooShort); } }
} return Ok(move output);''',
'''var output: Array<api.model.Particle> = std.array.clone(particles);
for step in 0 .. steps { for index in 0 .. std.array.len(&output) {
 let item: api.model.Particle = output[index]; var velocity: I64 = item.velocity;
 let next: I64 = item.position + velocity; if next < 0 || next > 100 { velocity = -velocity; }
 output[index] = api.model.Particle { position: item.position + velocity, velocity: velocity };
} } return move output;''',
'''var current: Array<I64> = std.array.clone(values);
for step in 0 .. steps { var next: Array<I64> = [];
 for index in 0 .. std.array.len(&current) { var total: I64 = current[index]; var count: I64 = 1;
  if index > 0 { total=total+current[index-1]; count=count+1; }
  if index+1 < std.array.len(&current) { total=total+current[index+1]; count=count+1; }
  std.array.push(&mut next, total/count);
 } current=move next;
} return move current;''')

L_GAP = '''fn gap(a: I64, b: I64) -> U64 {
let high: I64 = if a >= b { a } else { b }; let low: I64 = if a >= b { b } else { a };
if low >= 0 || high < 0 { return std.num.to_u64_or_trap(high-low); }
return std.num.to_u64_or_trap(-(low+1)) + 1 + std.num.to_u64_or_trap(high);
}
'''
L_MAP = '''pub fn map_error(error: api.model.ValidationError) -> USize {
match error { api.model.ValidationError.Empty => { return 0; }, api.model.ValidationError.TooLarge(actual) => { return actual; } }
}
'''
L_READBACK = '''pub fn read_back(value: api.model.Reading) -> I64 { return value.value; }
pub fn forward(value: I64) -> Result<api.model.Reading, api.model.InputError> { return submit(value); }
'''

PY_LOGIC = (
'''length=len(values); lo=0; hi=length
while lo < hi:
    mid=lo+(hi-lo)//2
    if values[mid] < needle: lo=mid+1
    else: hi=mid
first=lo; hi=length
while lo < hi:
    mid=lo+(hi-lo)//2
    if values[mid] <= needle: lo=mid+1
    else: hi=mid
return (first,lo)''',
'''output=[]; i=0; j=0
while i<len(left) and j<len(right):
    if left[i]<=right[j]: output.append(left[i]); i+=1
    else: output.append(right[j]); j+=1
while i<len(left): output.append(left[i]); i+=1
while j<len(right): output.append(right[j]); j+=1
return output''',
'''output=[]
for index in range(len(values)):
    output.append(index); slot=index
    while slot>0 and values[output[slot-1]]>values[index]: output[slot]=output[slot-1]; slot-=1
    output[slot]=index
return output''',
'''if not values: return None
best=0; distance=gap(values[0],needle)
for index in range(1,len(values)):
    current=gap(values[index],needle)
    if current<distance: best=index; distance=current
return best''',
'''a=read(first,True)
if a[0]: return a
b=read(second,True)
if b[0]: return b
output=a[1]+b[1]; error=write(destination,output)
return (error,None if error else len(output))''',
'''data=read(path,False)
if data[0]: return data
total=0
for value in data[1]: total=(total+value)%256
return (0,total)''',
'''first=read(primary,True)
if first[0] != 2: return (first[0],None if first[0] else first[1].decode('utf-8'))
second=read(secondary,True)
return (second[0],None if second[0] else second[1].decode('utf-8'))''',
'''data=read(source,False)
if data[0]: return data
output=bytes(value for value in data[1] if value!=0); error=write(destination,output)
return (error,None if error else len(output))''',
'''return (1,None) if value<0 else (0,Reading(I64(value)))''',
'''if not values: return (1,None)
if len(values)>limit: return (2,len(values))
return (0,list(values))''',
'''if value in values: return (1,None)
index=len(values); values.append(value); return (0,index)''',
'''for index,value in enumerate(values):
    if value<0: return (1,index)
output=list(values); output.append(0); return (0,output)''',
'''joined=prefix+value
return joined+suffix''',
'''if count>len(values): return (1,None)
output=[]
for _ in range(count): output.append(values.pop())
return (0,output)''',
'''output=list(particles)
for _ in range(steps):
    for index,item in enumerate(output):
        velocity=item.velocity; following=item.position+velocity
        if following<0 or following>100: velocity=-velocity
        output[index]=Particle(item.position+velocity,velocity)
return output''',
'''current=list(values)
for _ in range(steps):
    following=[]
    for index in range(len(current)):
        total=current[index]; count=1
        if index>0: total+=current[index-1]; count+=1
        if index+1<len(current): total+=current[index+1]; count+=1
        following.append((1 if total>=0 else -1)*(abs(total)//count))
    current=following
return current''')
PY_PARAMS = ("values: list[int], needle: int", "left: list[int], right: list[int]", "values: list[int]", "values: list[int], needle: int",
             "first: str, second: str, destination: str", "path: str", "primary: str, secondary: str", "source: str, destination: str",
             "value: I64", "values: list[int], limit: int", "values: list[int], value: int", "values: list[int]", "prefix: str, value: str, suffix: str",
             "values: list[int], count: int", "particles: list[Particle], steps: int", "values: list[int], steps: int")
PY_RETURNS = ("tuple[int,int]", "list[int]", "list[int]", "int | None", "tuple[int,int | None]", "tuple[int,int | None]", "tuple[int,str | None]", "tuple[int,int | None]",
              "tuple[int,Reading | None]", "tuple[int,list[int] | int | None]", "tuple[int,int | None]", "tuple[int,list[int] | int]", "str", "tuple[int,list[int] | None]", "list[Particle]", "list[int]")
PY_FS = '''def read(path, text):
    if '\\0' in path: return (22,None)
    try:
        with open(path,'rb') as stream: data=stream.read()
        if text: data.decode('utf-8')
        return (0,data)
    except UnicodeDecodeError: return (84,None)
    except OSError as error: return (error.errno,None)
def write(path,data):
    if '\\0' in path: return 22
    try:
        with open(path,'wb') as stream: stream.write(data)
        return 0
    except OSError as error: return error.errno
'''

C_PARAMS = ("const std::vector<I64>& values, I64 needle", "const std::vector<I64>& left, const std::vector<I64>& right", "const std::vector<I64>& values", "const std::vector<I64>& values, I64 needle",
            "const std::string& first, const std::string& second, const std::string& destination", "const std::string& path", "const std::string& primary, const std::string& secondary", "const std::string& source, const std::string& destination",
            "I64 value", "const std::vector<I64>& values, std::size_t limit", "std::vector<I64>& values, I64 value", "const std::vector<I64>& values", "const std::string& prefix, const std::string& value, const std::string& suffix",
            "std::vector<I64>& values, std::size_t count", "const std::vector<Particle>& particles, std::size_t steps", "const std::vector<I64>& values, std::size_t steps")
C_RETURNS = ("IndexRange", "std::vector<I64>", "std::vector<std::size_t>", "std::optional<std::size_t>", "R<std::size_t>", "R<std::uint64_t>", "R<std::string>", "R<std::size_t>",
             "R<Reading>", "R<std::vector<I64>>", "R<std::size_t>", "R<std::vector<I64>>", "std::string", "R<std::vector<I64>>", "std::vector<Particle>", "std::vector<I64>")
C_LOGIC = (
'''std::size_t length=values.size(),lo=0,hi=length;
while(lo<hi){auto mid=lo+(hi-lo)/2;if(values[mid]<needle)lo=mid+1;else hi=mid;}
auto first=lo;hi=length;
while(lo<hi){auto mid=lo+(hi-lo)/2;if(values[mid]<=needle)lo=mid+1;else hi=mid;}
return {first,lo};''',
'''std::vector<I64> output;std::size_t i=0,j=0;
while(i<left.size()&&j<right.size()){if(left[i]<=right[j])output.push_back(left[i++]);else output.push_back(right[j++]);}
while(i<left.size())output.push_back(left[i++]);
while(j<right.size())output.push_back(right[j++]);return output;''',
'''std::vector<std::size_t> output;
for(std::size_t index=0;index<values.size();++index){output.push_back(index);auto slot=index;
while(slot>0&&values[output[slot-1]]>values[index]){output[slot]=output[slot-1];--slot;}output[slot]=index;}return output;''',
'''if(values.empty())return std::nullopt;std::size_t best=0;auto distance=gap(values[0],needle);
for(std::size_t index=1;index<values.size();++index){auto current=gap(values[index],needle);if(current<distance){best=index;distance=current;}}return best;''',
'''auto a=read(first,true);if(a.error)return {a.error,0};auto b=read(second,true);if(b.error)return {b.error,0};
auto output=a.value+b.value;auto error=write(destination,output);return {error,error?0:output.size()};''',
'''auto data=read(path,false);if(data.error)return {data.error,0};std::uint64_t total=0;
for(unsigned char value:data.value)total=(total+value)%256;return {0,total};''',
'''auto first=read(primary,true);if(first.error!=2)return first;return read(secondary,true);''',
'''auto data=read(source,false);if(data.error)return {data.error,0};std::string output;
for(unsigned char value:data.value)if(value!=0)output.push_back(static_cast<char>(value));
auto error=write(destination,output);return {error,error?0:output.size()};''',
'''if(value<0)return {1,{0}};return {0,{value}};''',
'''if(values.empty())return {1,{}};if(values.size()>limit)return {2,{static_cast<I64>(values.size())}};return {0,values};''',
'''if(std::find(values.begin(),values.end(),value)!=values.end())return {1,0};auto index=values.size();values.push_back(value);return {0,index};''',
'''for(std::size_t index=0;index<values.size();++index)if(values[index]<0)return {1,{static_cast<I64>(index)}};
auto output=values;output.push_back(0);return {0,output};''',
'''auto joined=prefix+value;return joined+suffix;''',
'''if(count>values.size())return {1,{}};std::vector<I64> output;
for(std::size_t i=0;i<count;++i){output.push_back(values.back());values.pop_back();}return {0,output};''',
'''auto output=particles;for(std::size_t step=0;step<steps;++step){for(auto& item:output){auto velocity=item.velocity;
auto following=item.position+velocity;if(following<0||following>100)velocity=-velocity;item={item.position+velocity,velocity};}}return output;''',
'''auto current=values;for(std::size_t step=0;step<steps;++step){std::vector<I64> following;
for(std::size_t index=0;index<current.size();++index){I64 total=current[index],count=1;
if(index>0){total+=current[index-1];++count;}if(index+1<current.size()){total+=current[index+1];++count;}
following.push_back(total/count);}current=following;}return current;''')
C_FS = '''#include <cstdio>
#include <cerrno>
namespace api::model {
inline bool utf8(const std::string& s){
 std::size_t i=0;while(i<s.size()){unsigned char c=s[i++];if(c<128)continue;
 unsigned count;std::uint32_t code,min;
 if(c>=194&&c<=223){count=1;code=c&31;min=128;}
 else if(c>=224&&c<=239){count=2;code=c&15;min=2048;}
 else if(c>=240&&c<=244){count=3;code=c&7;min=65536;}else return false;
 if(count>s.size()-i)return false;
 while(count--){unsigned char d=s[i++];if((d&192)!=128)return false;code=(code<<6)|(d&63);}
 if(code<min||code>0x10ffff||(code>=0xd800&&code<=0xdfff))return false;
 }return true;
}
inline R<std::string> read(const std::string& path,bool text){
 if(path.find('\\0')!=std::string::npos)return {22,{}};
 FILE* stream=std::fopen(path.c_str(),"rb");if(!stream)return {errno,{}};
 std::string data;char buffer[4096];std::size_t count;
 while((count=std::fread(buffer,1,sizeof buffer,stream)))data.append(buffer,count);
 auto error=std::ferror(stream)?errno:0;if(std::fclose(stream)&&!error)error=errno;
 if(error)return {error,{}};if(text&&!utf8(data))return {84,{}};return {0,data};
}
inline I64 write(const std::string& path,const std::string& data){
 if(path.find('\\0')!=std::string::npos)return 22;
 FILE* stream=std::fopen(path.c_str(),"wb");if(!stream)return errno;
 auto count=std::fwrite(data.data(),1,data.size(),stream);auto error=count!=data.size()?errno:0;
 if(std::fclose(stream)&&!error)error=errno;return error;
}
}
'''


def mutated(language, n, logic):
    if n == 0: return logic.replace("<=needle", "<needle").replace("<= needle", "< needle")
    if n == 1:
        if language == "l001": return logic[:logic.index("while i < nl {")] + "return move output;"
        if language == "python": return logic[:logic.index("while i<len(left):")] + "return output"
        return logic[:logic.index("while(i<left.size())")] + "return output;"
    if n == 2:
        return {"l001": "var output: Array<USize> = []; for i in 0 .. std.array.len(values) { std.array.push(&mut output,i); } return move output;",
                "python": "return list(range(len(values)))", "cpp": "std::vector<std::size_t> output;for(std::size_t i=0;i<values.size();++i)output.push_back(i);return output;"}[language]
    if n == 3: return logic  # gap helper is replaced below.
    if n == 4:
        return {"l001": "let truncated: Unit = std.fs.write_text(destination, &\"\")?;\n", "python": "write(destination,b'')\n", "cpp": "write(destination,\"\");\n"}[language] + logic
    if n == 5:
        if language == "l001": return "let decoded: Text = std.fs.read_text(path)?;\n" + logic
        return logic.replace("read(path,False)", "read(path,True)").replace("read(path,false)", "read(path,true)")
    if n == 6: return logic.replace("error.code != 2", "error.code == 0").replace("first[0] != 2", "first[0] == 0").replace("first.error!=2", "first.error==0")
    if n == 7: return logic.replace("!= 0", "!= 255").replace("!=0", "!=255")
    if n == 8: return logic  # model/intermediate signatures replaced below.
    if n == 9: return logic  # map_error is replaced below.
    if n == 10: return logic  # service caller is replaced below.
    if n == 11:
        if language == "l001": return logic.replace("std.array.push(&mut output, 0); return Ok(move output);", "let moved: Array<I64> = move output; std.array.push(&mut output, 0); return Ok(move moved);")
        if language == "python": return logic.replace("output.append(0);", "moved=output; output=[]; output.append(0);").replace("return (0,output)", "return (0,moved)")
        return logic.replace("output.push_back(0);return {0,output};", "auto moved=std::move(output);output.clear();output.push_back(0);return {0,moved};")
    if n == 12:
        if language == "l001": return logic.replace("return std.text.concat(&joined, suffix);", "let moved: Text = move joined; return std.text.concat(&joined, suffix);")
        if language == "python": return logic.replace("return joined+suffix", "moved=joined; joined=''; return joined+suffix")
        return logic.replace("return joined+suffix;", "auto moved=std::move(joined);joined.clear();return joined+suffix;")
    if n == 13:
        if language == "l001": return logic.replace("if count > std.array.len(values) { return Err(api.model.TakeError.TooShort); }", "")
        if language == "python": return logic.replace("if count>len(values): return (1,None)", "").replace("output.append(values.pop())", "\n    if not values: return (1,None)\n    output.append(values.pop())")
        return logic.replace("if(count>values.size())return {1,{}};", "").replace("output.push_back(values.back());", "if(values.empty())return {1,{}};output.push_back(values.back());")
    if n == 14:
        return logic.replace("next < 0 || next > 100", "item.position == 0 || item.position == 100").replace("following<0 or following>100", "item.position==0 or item.position==100").replace("following<0||following>100", "item.position==0||item.position==100")
    if language == "l001": return logic.replace("total=total+current[index-1]", "total=total+next[index-1]")
    if language == "python": return logic.replace("total+=current[index-1]", "total+=following[index-1]")
    return logic.replace("total+=current[index-1]", "total+=following[index-1]")


def sources(language, task, variant="starter"):
    n = ordinal(task); name = NAMES[n]; module = MODULES[n]
    if language not in ("l001", "python", "cpp") or variant not in ("reference", "starter", "mutant"):
        raise ValueError("invalid fixture source request")
    # Repair/refactor starters contain the defect. Implement starters are explicit
    # failing bodies, never reference solutions presented as unfinished work.
    repair = n in (1, 3, 5, 7, 8, 9, 10, 11, 12, 15)
    is_mutant = variant == "mutant" or variant == "starter" and repair
    logic = {"l001": L_LOGIC, "python": PY_LOGIC, "cpp": C_LOGIC}[language][n]
    if is_mutant: logic = mutated(language, n, logic)
    if variant == "starter" and not repair:
        logic = {"l001": 'panic("not implemented");', "python": "raise RuntimeError('not implemented')", "cpp": 'throw std::runtime_error("not implemented");'}[language]
    if language == "l001":
        effect = " !{io}" if 4 <= n <= 7 else ""
        model = L_MODEL.replace("value: I64", "value: I32") if is_mutant and n == 8 else L_MODEL
        extra = L_GAP if n == 3 else L_MAP if n == 9 else L_READBACK if n == 8 else ""
        if is_mutant and n == 3: extra = 'fn gap(a: I64, b: I64) -> U64 { let value: I64 = a-b; return std.num.to_u64_or_trap(if value < 0 { -value } else { value }); }\n'
        if is_mutant and n == 9: extra = extra.replace("api.model.ValidationError.TooLarge(actual) => { return actual; }", "")
        algorithm = f"module api.{module};\nimport api.model;\nimport std.array;\nimport std.num;\nimport std.text;\nimport std.fs;\n" + extra + f"pub fn {name}({L_PARAMS[n]}) -> {L_RETURNS[n]}{effect} {{\n{logic}\n}}\n"
        call = f"api.{module}.{'forward' if n==8 else name}({L_ARGS[n]})"
        service_logic = f"return {call};"
        if is_mutant and n == 10: service_logic = f"if {call} {{ return Ok(0); }} return Err(api.model.InsertError.Duplicate);"
        service = f"module api.service;\nimport api.model;\nimport api.{module};\npub fn {name}({L_PARAMS[n]}) -> {L_RETURNS[n]}{effect} {{ {service_logic} }}\n"
        files = {"src/api/model.l001": model, f"src/api/{module}.l001": algorithm, "src/api/service.l001": service}
    elif language == "python":
        model = PY_MODEL.replace("value: I64", "value: I32") if is_mutant and n == 8 else PY_MODEL
        extra = PY_FS if 4 <= n <= 7 else ""
        if n == 3:
            extra = "def gap(a,b):\n    return abs(a-b)\n" if not is_mutant else f"def gap(a,b):\n    value=a-b\n    if not {MIN}<=value<={MAX}: raise RuntimeError('checked I64 difference')\n    return abs(value)\n"
        if n == 8: extra += "def forward(value: I64) -> tuple[int,Reading | None]:\n    return submit(value)\ndef read_back(value: Reading) -> I64:\n    return value.value\n"
        if n == 9: extra += "def map_error(error,actual):\n    if error==1: return 0\n" + ("    return 0\n" if is_mutant else "    if error==2: return actual\n    raise RuntimeError('unknown error')\n")
        body = "\n".join("    " + line if line else "" for line in logic.splitlines())
        algorithm = f"from api.model import I64, I32, Reading, Particle\n" + extra + f"def {name}({PY_PARAMS[n]}) -> {PY_RETURNS[n]}:\n{body}\n"
        if is_mutant and n == 8: algorithm = algorithm.replace("value: I64", "value: I32")
        call = f"{module}.{'forward' if n==8 else name}({L_ARGS[n]})"
        service_logic = "return " + call
        if is_mutant and n == 10: service_logic = f"return (0,0) if {call} else (1,None)"
        service = f"from api.model import I64, Reading, Particle\nfrom api import {module}\ndef {name}({PY_PARAMS[n]}) -> {PY_RETURNS[n]}:\n    {service_logic}\n"
        files = {"src/api/model.py": model, f"src/api/{module}.py": algorithm, "src/api/service.py": service}
    else:
        model = C_MODEL.replace("I64 value;", "std::int32_t value;") if is_mutant and n == 8 else C_MODEL
        if 4 <= n <= 7: model += C_FS
        extra = ""
        if n == 3:
            extra = '''inline std::uint64_t gap(I64 a,I64 b){I64 high=std::max(a,b),low=std::min(a,b);
if(low>=0||high<0)return static_cast<std::uint64_t>(high-low);
return static_cast<std::uint64_t>(-(low+1))+1+static_cast<std::uint64_t>(high);}
''' if not is_mutant else '''inline std::uint64_t gap(I64 a,I64 b){I64 value;if(__builtin_sub_overflow(a,b,&value)||value==std::numeric_limits<I64>::min())throw std::runtime_error("checked subtraction");return static_cast<std::uint64_t>(value<0?-value:value);}
'''
        if n == 8: extra += "inline R<Reading> forward(I64 value){return submit(value);}\ninline I64 read_back(Reading value){return value.value;}\n"
        if n == 9: extra += "inline std::size_t map_error(I64 error,std::size_t actual){if(error==1)return 0;" + ("return 0;}\n" if is_mutant else "if(error==2)return actual;throw std::runtime_error(\"unknown error\");}\n")
        algorithm = f'#pragma once\n#include "model.hpp"\nnamespace api::{module} {{\nusing namespace api::model;\n' + (extra if n == 3 else "") + f"inline {C_RETURNS[n]} {name}({C_PARAMS[n]}){{\n{logic}\n}}\n" + (extra if n != 3 else "") + "}\n"
        if is_mutant and n == 8: algorithm = algorithm.replace("{0,{value}}", "{0,{static_cast<std::int32_t>(value)}}")
        call = f"api::{module}::{'forward' if n==8 else name}({L_ARGS[n]})"
        service_logic = "return " + call + ";"
        if is_mutant and n == 10: service_logic = f"auto result={call};return result.error ? R<std::size_t>{{1,0}} : R<std::size_t>{{0,0}};"
        service = f'#pragma once\n#include "{module}.hpp"\nnamespace api::service {{\nusing namespace api::model;\ninline {C_RETURNS[n]} {name}({C_PARAMS[n]}){{{service_logic}}}\n}}\n'
        files = {"src/api/model.hpp": model, f"src/api/{module}.hpp": algorithm, "src/api/service.hpp": service}
    notice = ("#" if language == "python" else "//") + " L001 - Created by RavenFrostStudios. Copyright (c) 2026 RavenFrostStudios.\n"
    return {path: notice + source for path, source in files.items()}


def diagnostic_expectation(language, task, variant):
    n = ordinal(task)
    if language != "l001" or variant != "mutant" or n not in (8, 9, 10, 11, 12): return None
    return {"code": "L001-OWN-001" if n in (11,12) else "L001-CHECK-001" if n==9 else "L001-TYPE-001", "module": MODULES[n] if n != 10 else "service",
            "fragment": "moved" if n in (11,12) else "exhaustive" if n == 9 else "Bool" if n == 10 else "I64"}


def text_literal(language, value):
    if language == "cpp":
        data=value.encode("utf-8")
        return 'std::string("' + ''.join(f"\\{byte:03o}" for byte in data) + f'",{len(data)})'
    if language == "l001":
        escapes={'\\':'\\\\','"':'\\"','\0':'\\0'}
        return '"'+''.join(escapes.get(char, f'\\u{{{ord(char):x}}}' if ord(char)<32 or ord(char)==127 else char)
                          for char in value)+'"'
    return repr(value)


def array_literal(language, values, kind="I64"):
    if kind == "Particle":
        items = [f"api.model.Particle {{ position: {p}, velocity: {v} }}" if language == "l001" else f"Particle({p},{v})" if language == "python" else f"Particle{{{p},{v}}}" for p,v in values]
    else: items = [cpp_integer(v) if language == "cpp" and kind == "I64" else str(v) for v in values]
    return ("std::vector<" + {"I64":"I64", "USize":"std::size_t", "U8":"unsigned char", "Particle":"Particle"}[kind] + ">{" + ",".join(items) + "}") if language == "cpp" else "[" + ",".join(items) + "]"


def assets(task, seed, public=False):
    n=ordinal(task)
    result={}
    if not 4 <= n <= 7: return result
    for i,(a,b,expected) in enumerate(cases(task,seed,public)):
        first,second,mode=a; base=f"data/c{i}"
        result[base+"/destination"] = None if mode=="directory" else b"sentinel"
        if first is not None: result[base+"/first"] = first
        if second is not None: result[base+"/second"] = second
    return result


def driver(language, task, seed, public=False):
    n=ordinal(task); name=NAMES[n]; module=MODULES[n]; data=cases(task,seed,public)
    if language == "l001":
        head="module bench;\nimport api.model;\nimport api.service;\nimport api."+module+";\nimport std.array;\nimport std.num;\nimport std.text;\nimport std.fs;\n"
    elif language == "python":
        head="import sys\nsys.path.insert(0,'src')\nfrom api import service, "+module+"\nfrom api.model import I64,I32,Reading,Particle\ndef require(value):\n    if not value: raise RuntimeError('acceptance mismatch')\n"
    else: head='#include "api/service.hpp"\n#include <iostream>\nusing namespace api::model;\n'
    functions=[]
    for i,(a,b,expected) in enumerate(data):
        lines=[]
        def statement(l,p,c): lines.append({"l001":l,"python":p,"cpp":c}[language])
        def equal(expr_l,expr_p,expr_c,value,kind="scalar"):
            literal=lambda lang: array_literal(lang,value,kind[6:]) if kind.startswith("array:") else text_literal(lang,value) if kind=="text" else cpp_integer(value) if lang=="cpp" and type(value) is int and value<0 else str(value)
            if kind.startswith("array:"):
                k=kind[6:]
                statement(f"if std.array.len(&{expr_l}) != {len(value)} {{ return 1; }}", f"require({expr_p} == {literal('python')})", f"if({expr_c}!={literal('cpp')})return 1;")
                if language=="l001":
                    if k=="U8" and list(value)==list(range(1,256)):
                        lines.append(f"let byte_bound: USize = 255; for byte_index in 0 .. byte_bound {{ if {expr_l}[byte_index] != std.num.to_u8_or_trap(byte_index+1) {{ return 1; }} }}")
                        return
                    for j,v in enumerate(value):
                        if k=="Particle":
                            lines.append(f"let inspect{len(lines)}: api.model.Particle = {expr_l}[{j}];")
                            symbol=f"inspect{len(lines)-1}"
                            lines.append(f"if {symbol}.position != {v[0]} || {symbol}.velocity != {v[1]} {{ return 1; }}")
                        else: lines.append(f"if {expr_l}[{j}] != {v} {{ return 1; }}")
            elif kind=="text": statement(f"if !std.text.equals(&{expr_l}, &{literal('l001')}) {{ return 1; }}", f"require({expr_p} == {literal('python')})", f"if({expr_c}!={literal('cpp')})return 1;")
            else: statement(f"if {expr_l} != {literal('l001')} {{ return 1; }}", f"require({expr_p} == {literal('python')})", f"if({expr_c}!={literal('cpp')})return 1;")
        if 4<=n<=7:
            first=f"data/c{i}/first" + ("\0suffix" if a[2]=="nul" else ""); second=f"data/c{i}/second"; disk_path=f"data/c{i}/destination"
            dest=disk_path+("\0suffix" if a[2]=="destination_nul" else "")
            for variable,value in (("first",first),("second",second),("destination",dest),("disk_path",disk_path)):
                statement(f"let {variable}: Text = {text_literal('l001',value)};", f"{variable}={value!r}", f"auto {variable}={text_literal('cpp',value)};")
            args = {4:"&first, &second, &destination",5:"&first",6:"&first, &second",7:"&first, &destination"}[n]
            pargs=args.replace("&","")
        elif n==8:
            args=str(a); pargs=cpp_integer(a) if language=="cpp" else str(a)
        elif n==12:
            for variable,value in zip(("prefix","value","suffix"),a):
                statement(f"let {variable}: Text = {text_literal('l001',value)};",f"{variable}={value!r}",f"auto {variable}={text_literal('cpp',value)};")
            args="&prefix, &value, &suffix"; pargs="prefix, value, suffix"
        else:
            variable="particles" if n==14 else "left" if n==1 else "values"
            kind="Particle" if n==14 else "I64"
            statement(f"var {variable}: Array<{'api.model.Particle' if n==14 else kind}> = {array_literal('l001',a,kind)};", f"{variable}={array_literal('python',a,kind)}",f"auto {variable}={array_literal('cpp',a,kind)};")
            args=("&mut " if n in (10,13) else "&")+variable; pargs=variable
            if n==1:
                statement(f"let right: Array<I64> = {array_literal('l001',b)};",f"right={list(b)!r}",f"auto right={array_literal('cpp',b)};")
                args+=", &right"; pargs+=", right"
            elif b is not None:
                args+=f", {b}"; pargs+=", "+(cpp_integer(b) if language=="cpp" and n in (0,3,10) else str(b))
        statement(f"var actual: {L_RETURNS[n]} = api.service.{name}({args});",f"actual=service.{name}({pargs})",f"auto actual=api::service::{name}({pargs});")
        if n==0:
            equal("actual.first","actual[0]","actual.first",expected[0]);equal("actual.past_last","actual[1]","actual.past_last",expected[1])
        elif n==3:
            if expected is None: statement("match actual { None => {}, Some(v) => { return 1; } }", "require(actual is None)","if(actual)return 1;")
            else:
                statement("match actual { None => { return 1; }, Some(v) => {", "require(actual is not None)","if(!actual)return 1;")
                equal("v","actual","*actual",expected)
                if language=="l001": lines.append("} }")
        elif n in (1,2,14,15): equal("actual","actual","actual",expected,"array:"+("USize" if n==2 else "Particle" if n==14 else "I64"))
        elif n==12:
            equal("actual","actual","actual",expected,"text")
            statement(f"let repeated: Text = api.service.surround({args});",f"repeated=service.surround({pargs})",f"auto repeated=api::service::surround({pargs});")
            equal("repeated","repeated","repeated",expected,"text")
            statement("let same: Text = api.service.surround(&prefix, &prefix, &prefix);","same=service.surround(prefix,prefix,prefix)","auto same=api::service::surround(prefix,prefix,prefix);")
            equal("same","same","same",a[0]*3,"text")
        else:
            error,payload=expected[:2]
            statement("match move actual {", "require(actual[0] == "+str(error)+")", "if(actual.error!="+str(error)+")return 1;")
            if language=="l001":
                if error:
                    lines.append("Ok(v) => { return 1; }, Err(error) => {")
                    if n in (4,5,6,7): lines.append(f"if error.code != {error} {{ return 1; }}")
                    else:
                        enum={8:"InputError",9:"ValidationError",10:"InsertError",11:"CopyError",13:"TakeError"}[n]
                        variant={8:"Invalid",9:"Empty" if error==1 else "TooLarge",10:"Duplicate",11:"Negative",13:"TooShort"}[n]
                        if n==9: lines.append(f"if api.{module}.map_error(error) != {payload if error==2 else 0} {{ return 1; }}")
                        lines.append("match error { api.model."+enum+"."+variant+("(index)" if n==11 or n==9 and error==2 else "")+" => {")
                        if n==11 or n==9 and error==2: lines.append(f"if index != {payload} {{ return 1; }}")
                        lines.append("}, _ => { return 1; } }" if n==9 else "} }")
                    lines.append("} }")
                else: lines.append("Err(error) => { return 1; }, Ok(v) => {")
            if error and language!="l001" and n==11: equal("index","actual[1]","actual.value[0]",payload)
            if error and language!="l001" and n==9:
                equal("index",f"{module}.map_error(actual[0],actual[1])" if error==2 else f"{module}.map_error(actual[0],0)",f"api::{module}::map_error(actual.error,{payload if error==2 else 0})",payload if error==2 else 0)
            if not error:
                kind="array:I64" if n in (9,11,13) else "text" if n==6 else "scalar"
                if n==8:
                    equal("v.value","actual[1].value","actual.value.value",payload)
                    statement(f"if api.{module}.read_back(v) != {payload} {{ return 1; }}",f"require({module}.read_back(actual[1]) == {payload})",f"if(api::{module}::read_back(actual.value)!={cpp_integer(payload)})return 1;")
                else: equal("v","actual[1]","actual.value",payload,kind)
                if kind=="array:I64":
                    if language=="l001": lines.append("var returned: Array<I64> = move v; std.array.push(&mut returned, 77);")
                    elif language=="python": lines.append("actual[1].append(77)")
                    else: lines.append("actual.value.push_back(77);")
                if language=="l001": lines.append("} }")
            if n==8 and language=="python":
                lines += ["require(Reading.__annotations__['value'] is I64)","require(service.submit.__annotations__['value'] is I64)",f"require({module}.forward.__annotations__['value'] is I64)",f"require({module}.read_back.__annotations__['return'] is I64)"]
            if n==8 and language=="cpp": lines.append("if(!std::is_same_v<decltype(Reading::value),I64>||!std::is_same_v<decltype(&api::repository::forward),R<Reading>(*)(I64)>||!std::is_same_v<decltype(&api::repository::read_back),I64(*)(Reading)>)return 1;")
        # Returned storage is deliberately mutated before checking original inputs.
        if n in (1,2,14,15):
            sentinel="api.model.Particle { position: 0, velocity: 0 }" if n==14 else "0"
            statement(f"if std.array.len(&actual)>0 {{ actual[0]={sentinel}; }} std.array.push(&mut actual,{sentinel});", "if actual: actual[0]="+("Particle(0,0)" if n==14 else "0"), "if(!actual.empty())actual[0]="+("Particle{0,0}" if n==14 else "0")+"; actual.push_back("+("Particle{0,0}" if n==14 else "0")+");")
            if language=="python": lines.append("actual.append("+("Particle(0,0)" if n==14 else "0")+")")
        if n not in (4,5,6,7,8,12):
            wanted=expected[2] if n in (10,13) else a
            variable="particles" if n==14 else "left" if n==1 else "values"
            equal(variable,variable,variable,wanted,"array:"+("Particle" if n==14 else "I64"))
            if n==1: equal("right","right","right",b,"array:I64")
        if n in (4,7) and a[2]!="directory":
            if language=="l001":
                lines.append("let disk: Result<Array<U8>,IoError> = std.fs.read_bytes(&disk_path); match move disk { Err(e) => { return 1; }, Ok(bytes) => {")
                equal("bytes","unused","unused",list(expected[2]),"array:U8"); lines.append("} }")
            elif language=="python": lines.append(f"with open(disk_path,'rb') as stream: require(stream.read()=={expected[2]!r})")
            else: lines.append(f"if(api::model::read(disk_path,false).value!={text_literal('cpp',expected[2].decode('latin1'))})return 1;".replace(text_literal('cpp',expected[2].decode('latin1')), 'std::string("'+''.join(f"\\{byte:03o}" for byte in expected[2])+f'",{len(expected[2])})'))
        # Repeated owned calls must not leak observable mutation into their inputs.
        if n==11:
            statement(f"let again: {L_RETURNS[n]} = api.service.{name}({args}); match move again {{ Ok(v) => {{",f"again=service.{name}({pargs})",f"auto again=api::service::{name}({pargs});")
            if expected[0]==0: equal("v","again[1]","again.value",expected[1],"array:I64")
            if language=="l001":
                if expected[0]: lines.append("return 1;")
                lines.append("}, Err(e) => {"+("return 1;" if expected[0]==0 else f"match e {{ api.model.CopyError.Negative(index) => {{ if index != {expected[1]} {{ return 1; }} }} }}")+"} }")
            else:
                lines.append(f"{'require(again[0] == '+str(expected[0])+')' if language=='python' else 'if(again.error!='+str(expected[0])+')return 1;'}")
                if expected[0]: equal("unused","again[1]","again.value[0]",expected[1])
        if language=="l001": functions.append(f"fn case{i}() -> I32"+(" !{io}" if 4<=n<=7 else "")+" {\n"+"\n".join(lines)+"\nreturn 0; }\n")
        elif language=="python": functions.append(f"def case{i}():\n"+"\n".join("    "+line for line in lines)+"\n")
        else: functions.append(f"int case{i}(){{\n"+"\n".join(lines)+"\nreturn 0;}\n")
    if language=="l001": tail="fn main() -> I32 !{io} {\n"+"\n".join(f"if case{i}()!=0 {{ return 1; }}" for i in range(len(data)))+f"\nstd.console.print_usize({len(data)}); return 0; }}\n"
    elif language=="python": tail="try:\n"+"\n".join(f"    case{i}()" for i in range(len(data)))+f"\n    print({len(data)})\nexcept Exception as error:\n    print(type(error).__name__,file=sys.stderr)\n    sys.exit(1)\n"
    else: tail="int main(){try{\n"+"\n".join(f"if(case{i}()!=0)return 1;" for i in range(len(data)))+f'\nstd::cout<<"{len(data)}\\n";return 0;}}catch(const std::exception&){{return 1;}}}}\n'
    return head+"".join(functions)+tail
