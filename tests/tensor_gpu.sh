#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/native_cc.sh"

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
tmp="$(mktemp -d "${TMPDIR:-/tmp}/l001-tensor-gpu.XXXXXX")"
trap 'rm -rf "$tmp"' EXIT
cc="${L001_TEST_CC:-gcc}"
compiler="$tmp/l001c"
bash "$root/tests/build_compiler.sh" "$compiler"
cases=0
pass() { cases=$((cases + 1)); }

# 1. CPU-side contract fixture: runs on ALL hosts (CPU-only CI and GPU hosts alike).
cat >"$tmp/cpu_contract.l001" <<'EOF'
module main;

fn cost_probe(x: &Tensor) -> Result<Tensor, TensorError> {
    let _avail: Bool = std.tensor.gpu_available();
    let _on_gpu: Bool = std.tensor.is_gpu(x);
    let _g: Result<Tensor, TensorError> = std.tensor.to_gpu(x);
    std.discard_result(move _g, "cost probe");
    return std.tensor.to_cpu(x);
}

fn check_cpu_contract() -> Result<I32, TensorError> {
    if std.tensor.gpu_available() {
        return Ok(1);
    }
    var x: Tensor = std.tensor.from_f64(2, 2, &[1.0, 2.0, 3.0, 4.0], true)?;
    if std.tensor.is_gpu(&x) {
        return Ok(2);
    }
    let gpu_unavail: Bool = match move std.tensor.to_gpu(&x) {
        Ok(_g) => false,
        Err(e) => match e {
            TensorError.DeviceUnavailable => true,
            _ => false,
        },
    };
    if !gpu_unavail {
        return Ok(3);
    }
    let s: Tensor = std.tensor.sum(&x)?;
    var loss: Tensor = std.tensor.scale(&s, 2.0)?;
    std.tensor.backward(&mut loss)?;
    let x_copy: Tensor = std.tensor.to_cpu(&x)?;
    if std.tensor.is_gpu(&x_copy) {
        return Ok(4);
    }
    let vals: Array<F64> = std.tensor.to_f64(&x_copy)?;
    let grads: Array<F64> = std.tensor.grad_f64(&x_copy)?;
    if vals[0] != 1.0 || vals[3] != 4.0 || grads[0] != 2.0 || grads[3] != 2.0 {
        return Ok(5);
    }
    return Ok(0);
}

fn main() -> I32 {
    return match move check_cpu_contract() {
        Ok(code) => code,
        Err(_e) => 99,
    };
}
EOF

"$compiler" fmt "$tmp/cpu_contract.l001"
"$compiler" fmt "$tmp/cpu_contract.l001" --check
pass

for mode in debug release; do
    extra=()
    [[ "$mode" == release ]] && extra+=(--release)
    "$compiler" build "$tmp/cpu_contract.l001" --cc "$cc" --tensor-backend cpu "${extra[@]}" -o "$tmp/cpu_contract-$mode" >/dev/null
    "$tmp/cpu_contract-$mode"
    pass
done

# ASan/UBSan clean run on CPU-side GPU API contract
"$compiler" emit "$tmp/cpu_contract.l001" --kind c >"$tmp/cpu_contract.c"
if "$cc" -std=c17 -fsanitize=address,undefined -x c - -o "$tmp/asan_probe" <<<'int main(void){return 0;}' 2>/dev/null; then
    for opt in -O0 -O2; do
        l001_native_cc -std=c17 "$opt" -g -fsanitize=address,undefined -fno-omit-frame-pointer \
            "$tmp/cpu_contract.c" -lm -o "$tmp/cpu_contract-asan$opt"
        ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
            "$tmp/cpu_contract-asan$opt"
        pass
    done
fi

# `inspect cost`: gpu_available and is_gpu are zero-alloc; to_gpu and to_cpu allocate.
cost_json="$("$compiler" inspect cost main.cost_probe "$tmp/cpu_contract.l001" --json)"
python3 - "$cost_json" <<'PY'
import json, sys
d = json.loads(sys.argv[1])
assert d["status"] == "ok", d
allocs = [s["operation"] for s in d["result"]["lowered_facts"]["sites"] if s["kind"] == "allocation"]
assert "tensor_gpu_available" not in allocs, allocs
assert "tensor_is_gpu" not in allocs, allocs
assert "tensor_to_gpu" in allocs, allocs
assert "tensor_to_cpu" in allocs, allocs
PY
pass

# 2. Comprehensive GPU parity + autodiff + DeviceMismatch + Transformer + AdamW fixture.
cat >"$tmp/gpu_parity.l001" <<'EOF'
module main;

fn print_f64s(tag: &Text, xs: &Array<F64>) -> Unit !{ io } {
    var line: Text = std.text.clone(tag);
    line = std.text.concat(&line, &"=");
    let n: USize = std.array.len(xs);
    for i in 0..n {
        if i > 0 {
            line = std.text.concat(&line, &",");
        }
        let s: Text = std.num.format_f64(xs[i]);
        line = std.text.concat(&line, &s);
    }
    std.console.print_text(&line);
    return;
}

fn print_f32s(tag: &Text, xs: &Array<F32>) -> Unit !{ io } {
    var line: Text = std.text.clone(tag);
    line = std.text.concat(&line, &"=");
    let n: USize = std.array.len(xs);
    for i in 0..n {
        if i > 0 {
            line = std.text.concat(&line, &",");
        }
        let s: Text = std.num.format_f32(xs[i]);
        line = std.text.concat(&line, &s);
    }
    std.console.print_text(&line);
    return;
}

fn run_graph_f64(use_gpu: Bool) -> Result<Unit, TensorError> !{ io } {
    let tab_c: Tensor = std.tensor.from_f64(4, 4, &[
        0.2, -0.3, 0.5, 0.1,
        -0.4, 0.6, -0.2, 0.3,
        0.1, 0.2, -0.5, 0.4,
        -0.2, 0.1, 0.3, -0.6
    ], true)?;
    let w1_c: Tensor = std.tensor.from_f64(4, 4, &[
        0.3, -0.2, 0.4, 0.1,
        -0.1, 0.5, -0.3, 0.2,
        0.2, -0.4, 0.1, 0.6,
        -0.5, 0.3, 0.2, -0.1
    ], true)?;
    let b1_c: Tensor = std.tensor.from_f64(1, 4, &[0.05, -0.05, 0.1, -0.02], true)?;
    let g_c: Tensor = std.tensor.from_f64(1, 4, &[1.1, 0.9, 1.05, 0.95], true)?;
    let beta_c: Tensor = std.tensor.from_f64(1, 4, &[0.01, -0.02, 0.03, -0.01], true)?;
    let w2_c: Tensor = std.tensor.from_f64(4, 3, &[
        0.4, -0.3, 0.2,
        -0.2, 0.5, -0.1,
        0.3, 0.1, -0.4,
        -0.1, -0.2, 0.5
    ], true)?;
    let tgt_c: Tensor = std.tensor.from_f64(3, 3, &[
        1.0, 0.0, 0.0,
        0.0, 1.0, 0.0,
        0.0, 0.0, 1.0
    ], false)?;
    let m1_c: Tensor = std.tensor.from_f64(4, 4, &[
        0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0,
        0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0
    ], false)?;
    let v1_c: Tensor = std.tensor.from_f64(4, 4, &[
        0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0,
        0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0
    ], false)?;

    var tab: Tensor = if use_gpu { std.tensor.to_gpu(&tab_c)? } else { std.tensor.to_cpu(&tab_c)? };
    var w1: Tensor = if use_gpu { std.tensor.to_gpu(&w1_c)? } else { std.tensor.to_cpu(&w1_c)? };
    var b1: Tensor = if use_gpu { std.tensor.to_gpu(&b1_c)? } else { std.tensor.to_cpu(&b1_c)? };
    var gn: Tensor = if use_gpu { std.tensor.to_gpu(&g_c)? } else { std.tensor.to_cpu(&g_c)? };
    var bt: Tensor = if use_gpu { std.tensor.to_gpu(&beta_c)? } else { std.tensor.to_cpu(&beta_c)? };
    var w2: Tensor = if use_gpu { std.tensor.to_gpu(&w2_c)? } else { std.tensor.to_cpu(&w2_c)? };
    let tgt: Tensor = if use_gpu { std.tensor.to_gpu(&tgt_c)? } else { std.tensor.to_cpu(&tgt_c)? };
    var m1: Tensor = if use_gpu { std.tensor.to_gpu(&m1_c)? } else { std.tensor.to_cpu(&m1_c)? };
    var v1: Tensor = if use_gpu { std.tensor.to_gpu(&v1_c)? } else { std.tensor.to_cpu(&v1_c)? };

    let ids: Array<USize> = [0, 2, 0];
    let emb: Tensor = std.tensor.embedding(&tab, &ids)?;
    let ln: Tensor = std.tensor.layer_norm(&emb, &gn, &bt, 0.00001)?;
    let lin1: Tensor = std.tensor.matmul(&ln, &w1)?;
    let bi1: Tensor = std.tensor.add_bias(&lin1, &b1)?;
    let act1: Tensor = std.tensor.gelu(&bi1)?;
    let left: Tensor = std.tensor.slice_cols(&act1, 0, 2)?;
    let right: Tensor = std.tensor.slice_cols(&act1, 2, 2)?;
    let right_t: Tensor = std.tensor.tanh(&right)?;
    let left_r: Tensor = std.tensor.relu(&left)?;
    let joined: Tensor = std.tensor.concat_cols(&left_r, &right_t)?;
    let resid: Tensor = std.tensor.add(&joined, &ln)?;
    let scaled: Tensor = std.tensor.scale(&resid, 0.75)?;
    let sh: Tensor = std.tensor.reshape(&scaled, 3, 4)?;
    let logits: Tensor = std.tensor.matmul(&sh, &w2)?;
    let probs: Tensor = std.tensor.softmax(&logits)?;
    let ce: Tensor = std.tensor.softmax_ce_loss(&logits, &tgt)?;
    let mse: Tensor = std.tensor.mse_loss(&probs, &tgt)?;
    let tr: Tensor = std.tensor.transpose(&w2)?;
    let tr_m: Tensor = std.tensor.mean(&tr)?;
    let l1: Tensor = std.tensor.add(&ce, &mse)?;
    var loss: Tensor = std.tensor.add(&l1, &tr_m)?;
    std.tensor.backward(&mut loss)?;

    let w1_norm: F64 = std.tensor.clip_grad_norm(&mut w1, 0.5)?;
    let loss_cpu: Tensor = std.tensor.to_cpu(&loss)?;
    let lv: F64 = std.tensor.item_f64(&loss_cpu)?;
    let tab_cpu: Tensor = std.tensor.to_cpu(&tab)?;
    let tab_g: Array<F64> = std.tensor.grad_f64(&tab_cpu)?;
    let w1_cpu_before: Tensor = std.tensor.to_cpu(&w1)?;
    let w1_g: Array<F64> = std.tensor.grad_f64(&w1_cpu_before)?;
    let gn_cpu: Tensor = std.tensor.to_cpu(&gn)?;
    let gn_g: Array<F64> = std.tensor.grad_f64(&gn_cpu)?;

    std.tensor.adamw_step(&mut w1, &mut m1, &mut v1, 0.05, 0.9, 0.999, 0.00000001, 0.01, 1)?;
    std.tensor.sgd_step(&mut w2, 0.1)?;
    let w1_after_cpu: Tensor = std.tensor.to_cpu(&w1)?;
    let w1_after: Array<F64> = std.tensor.to_f64(&w1_after_cpu)?;
    let w2_after_cpu: Tensor = std.tensor.to_cpu(&w2)?;
    let w2_after: Array<F64> = std.tensor.to_f64(&w2_after_cpu)?;

    let scalars: Array<F64> = [lv, w1_norm];
    print_f64s(&"f64_scalars", &scalars);
    print_f64s(&"f64_tab_g", &tab_g);
    print_f64s(&"f64_w1_g", &w1_g);
    print_f64s(&"f64_gn_g", &gn_g);
    print_f64s(&"f64_w1_after", &w1_after);
    print_f64s(&"f64_w2_after", &w2_after);
    return Ok(());
}

fn run_graph_f32(use_gpu: Bool) -> Result<Unit, TensorError> !{ io } {
    let x_c: Tensor = std.tensor.from_f32(2, 4, &[
        0.5, -0.4, 0.3, 0.2,
        -0.1, 0.6, -0.5, 0.4
    ], true)?;
    let w_c: Tensor = std.tensor.from_f32(4, 3, &[
        0.2, -0.3, 0.4,
        -0.5, 0.1, 0.2,
        0.3, 0.4, -0.2,
        -0.1, 0.2, 0.5
    ], true)?;
    let g_c: Tensor = std.tensor.from_f32(1, 4, &[1.0, 1.1, 0.9, 1.05], true)?;
    let b_c: Tensor = std.tensor.from_f32(1, 4, &[0.02, -0.01, 0.03, 0.0], true)?;
    let tgt_c: Tensor = std.tensor.from_f32(2, 3, &[1.0, 0.0, 0.0, 0.0, 0.0, 1.0], false)?;

    var x: Tensor = if use_gpu { std.tensor.to_gpu(&x_c)? } else { std.tensor.to_cpu(&x_c)? };
    var w: Tensor = if use_gpu { std.tensor.to_gpu(&w_c)? } else { std.tensor.to_cpu(&w_c)? };
    var g: Tensor = if use_gpu { std.tensor.to_gpu(&g_c)? } else { std.tensor.to_cpu(&g_c)? };
    var b: Tensor = if use_gpu { std.tensor.to_gpu(&b_c)? } else { std.tensor.to_cpu(&b_c)? };
    let tgt: Tensor = if use_gpu { std.tensor.to_gpu(&tgt_c)? } else { std.tensor.to_cpu(&tgt_c)? };

    let ln: Tensor = std.tensor.layer_norm(&x, &g, &b, 0.00001)?;
    let gl: Tensor = std.tensor.gelu(&ln)?;
    let lg: Tensor = std.tensor.matmul(&gl, &w)?;
    var loss: Tensor = std.tensor.softmax_ce_loss(&lg, &tgt)?;
    std.tensor.backward(&mut loss)?;

    let loss_cpu: Tensor = std.tensor.to_cpu(&loss)?;
    let lv: F32 = std.tensor.item_f32(&loss_cpu)?;
    let w_cpu: Tensor = std.tensor.to_cpu(&w)?;
    let w_g: Array<F32> = std.tensor.grad_f32(&w_cpu)?;
    let x_cpu: Tensor = std.tensor.to_cpu(&x)?;
    let x_g: Array<F32> = std.tensor.grad_f32(&x_cpu)?;
    let out_l: Array<F32> = [lv];
    print_f32s(&"f32_loss", &out_l);
    print_f32s(&"f32_w_g", &w_g);
    print_f32s(&"f32_x_g", &x_g);
    return Ok(());
}

fn check_gpu_errors() -> Result<I32, TensorError> {
    if !std.tensor.gpu_available() {
        return Ok(10);
    }
    let c: Tensor = std.tensor.from_f64(1, 1, &[2.5], true)?;
    let g: Tensor = std.tensor.to_gpu(&c)?;
    if !std.tensor.is_gpu(&g) {
        return Ok(11);
    }
    // Mixing CPU and GPU operands must fail closed with DeviceMismatch
    let mixed_ok: Bool = match move std.tensor.add(&c, &g) {
        Ok(_t) => false,
        Err(e) => match e {
            TensorError.DeviceMismatch => true,
            _ => false,
        },
    };
    if !mixed_ok {
        return Ok(12);
    }
    // Host-only extractors on GPU tensor must fail closed with DeviceMismatch
    let item_ok: Bool = match move std.tensor.item_f64(&g) {
        Ok(_v) => false,
        Err(e) => match e {
            TensorError.DeviceMismatch => true,
            _ => false,
        },
    };
    if !item_ok {
        return Ok(13);
    }
    let to_f64_ok: Bool = match move std.tensor.to_f64(&g) {
        Ok(_a) => false,
        Err(e) => match e {
            TensorError.DeviceMismatch => true,
            _ => false,
        },
    };
    if !to_f64_ok {
        return Ok(14);
    }
    let argmax_ok: Bool = match move std.tensor.argmax_row(&g, 0) {
        Ok(_i) => false,
        Err(e) => match e {
            TensorError.DeviceMismatch => true,
            _ => false,
        },
    };
    if !argmax_ok {
        return Ok(15);
    }
    return Ok(0);
}

fn main() -> I32 !{ io } {
    let use_gpu: Bool = std.tensor.gpu_available();
    if use_gpu {
        let ec: I32 = match move check_gpu_errors() {
            Ok(v) => v,
            Err(_e) => 91,
        };
        if ec != 0 {
            return ec;
        }
    }
    let r64: I32 = match move run_graph_f64(use_gpu) {
        Ok(_u) => 0,
        Err(_e) => 92,
    };
    if r64 != 0 {
        return r64;
    }
    let r32: I32 = match move run_graph_f32(use_gpu) {
        Ok(_u) => 0,
        Err(_e) => 93,
    };
    return r32;
}
EOF

"$compiler" fmt "$tmp/gpu_parity.l001"
"$compiler" fmt "$tmp/gpu_parity.l001" --check
pass

# Run CPU reference oracle unconditionally on all hosts.
"$compiler" build "$tmp/gpu_parity.l001" --cc "$cc" --tensor-backend cpu -o "$tmp/parity-cpu" >/dev/null
"$tmp/parity-cpu" >"$tmp/cpu.out"
pass

# Detect host CUDA driver library.
has_cuda=0
for cand in \
    /usr/lib/wsl/lib/libcuda.so.1 \
    /usr/lib/x86_64-linux-gnu/libcuda.so.1 \
    /usr/lib/aarch64-linux-gnu/libcuda.so.1 \
    /usr/lib64/libcuda.so.1 \
    /usr/lib/libcuda.so.1 \
    /usr/local/cuda/lib64/libcuda.so.1; do
    if [[ -e "$cand" ]]; then
        has_cuda=1
        break
    fi
done

if [[ "$has_cuda" -eq 0 ]]; then
    # Honest CPU-only fail-closed build-time check (ADR 0075 Sections 5 & 6.4).
    status=0
    "$compiler" build "$tmp/gpu_parity.l001" --cc "$cc" --tensor-backend cuda -o "$tmp/parity-cuda" >"$tmp/cuda.out" 2>"$tmp/cuda.err" || status=$?
    [[ "$status" -eq 2 ]]
    grep -Fq "unavailable on this host" "$tmp/cuda.err"
    pass
    echo "GPU_HARDWARE_GATE=unrun_missing_gpu"
else
    # Live GPU hardware verification on CUDA-equipped host (debug + release + leak trace + fault injection).
    for mode in debug release; do
        extra=()
        [[ "$mode" == release ]] && extra+=(--release)
        "$compiler" build "$tmp/gpu_parity.l001" --cc "$cc" --tensor-backend cuda "${extra[@]}" -o "$tmp/parity-cuda-$mode" >/dev/null
        "$tmp/parity-cuda-$mode" >"$tmp/cuda-$mode.out"
        python3 - "$tmp/cpu.out" "$tmp/cuda-$mode.out" <<'PY'
import math, sys
def parse(p):
    out = {}
    for line in open(p, encoding="utf-8"):
        k, v = line.strip().split("=", 1)
        out[k] = [float(x) for x in v.split(",")]
    return out
cpu = parse(sys.argv[1])
gpu = parse(sys.argv[2])
assert set(cpu) == set(gpu), (set(cpu), set(gpu))
for k in sorted(cpu):
    a, b = cpu[k], gpu[k]
    assert len(a) == len(b), (k, len(a), len(b))
    is_f32 = k.startswith("f32_")
    rtol = 1e-2 if is_f32 else 1e-5
    atol = 1e-4 if is_f32 else 1e-7
    for i, (x, y) in enumerate(zip(a, b)):
        assert math.isfinite(x) and math.isfinite(y), (k, i, x, y)
        tol = atol + rtol * abs(x)
        assert abs(x - y) <= tol, f"mismatch {k}[{i}]: cpu={x} gpu={y} diff={abs(x-y)} tol={tol}"
PY
        pass
    done

    # Verify build.json records tensor_backend == "cuda"
    python3 - "$tmp/parity-cuda-release.build.json" <<'PY'
import json, sys
meta = json.loads(open(sys.argv[1], encoding="utf-8").read())
assert meta["tensor_backend"] == "cuda", meta
PY
    pass

    # Deterministic device allocation/free trace balance (alloc_count == free_count, alloc_bytes == free_bytes)
    "$compiler" emit "$tmp/gpu_parity.l001" --kind c >"$tmp/gpu_parity.c"
    l001_native_cc -std=c17 -O2 -DL001_TENSOR_BACKEND_CUDA -DL001_TEST_TENSOR_DEVICE_TRACE \
        "$tmp/gpu_parity.c" -lm -ldl -o "$tmp/parity-cuda-trace"
    "$tmp/parity-cuda-trace" >/dev/null 2>"$tmp/dev_trace.err"
    python3 - "$tmp/dev_trace.err" <<'PY'
import sys
allocs, frees = [], []
for line in open(sys.argv[1], encoding="utf-8"):
    line = line.strip()
    if line.startswith("device_alloc:"): allocs.append(int(line.split(":")[1]))
    elif line.startswith("device_free:"): frees.append(int(line.split(":")[1]))
assert len(allocs) > 0, "expected GPU device allocations"
assert len(allocs) == len(frees), (len(allocs), len(frees))
assert sum(allocs) == sum(frees), (sum(allocs), sum(frees))
PY
    pass

    # Device OOM fault injection returns TensorError.DeviceExecutionFailed cleanly with 0 leaked buffers
    cat >"$tmp/dev_oom.l001" <<'EOF'
module main;
fn run() -> Result<I32, TensorError> {
    let c: Tensor = std.tensor.from_f64(2, 2, &[1.0, 2.0, 3.0, 4.0], false)?;
    return match move std.tensor.to_gpu(&c) {
        Ok(_g) => Ok(1),
        Err(e) => match e {
            TensorError.DeviceExecutionFailed => Ok(0),
            _ => Ok(2),
        },
    };
}
fn main() -> I32 {
    return match move run() { Ok(v) => v, Err(_e) => 3 };
}
EOF
    "$compiler" emit "$tmp/dev_oom.l001" --kind c >"$tmp/dev_oom.c"
    l001_native_cc -std=c17 -O0 -DL001_TENSOR_BACKEND_CUDA -DL001_TEST_TENSOR_DEVICE_FAIL_ALLOC \
        "$tmp/dev_oom.c" -lm -ldl -o "$tmp/dev_oom"
    "$tmp/dev_oom"
    pass

    echo "GPU_HARDWARE_GATE=passed_cuda_live"
fi

echo "M07b GPU tensor contract, explicit transfers, device mismatch enforcement, and CUDA PTX verification passed"
echo "L001_CASES=$cases"
