# A secret bit controls whether the kernel runs a loop

[loop_branch.c](loop_branch.c) takes a public starting value and a public
number of iterations (`rounds`). Each iteration updates `value` using
the result of the previous iteration.

```c
if (key & 1u) {
  for (unsigned i = 0; i < rounds; ++i)
    value += value ^ (value >> 3);
}

return value;
```

With `value = 0` and `rounds = 7`, the low bit of `key` determines how
many times the kernel updates `value`.

- With `key = 0`, the kernel skips the loop and returns 0.
- With `key = 1`, the kernel performs seven iterations. Each update adds
  `0 ^ (0 >> 3) = 0`, so the kernel still returns 0.

The return value is identical. An observer measuring the execution time
can tell which key was used because the two runs take 2 and 9 cycles.

## Why the checker warns

The checker tracks the **condition of each branch** and **when the result
becomes available**. In this example, the number of iterations is public,
but the decision to enter the loop depends on the secret.

<img src="graphs/loop_branch.png" alt="The key controls the branches in BB 0 and the loop and exit paths. Red outlines mark the thirteen findings." width="80%" />

In the graph above, `cmpi0` checks whether the key is odd and `cmpi1`
checks whether `rounds > 0`. The two conditions meet at `andi1` and
`fork2` sends the result to four branches in BB 0.

With an even key, `cond_br3` sends the initial value directly to `mux3`
in BB 2. With an odd key and seven rounds, it sends the value to `mux1`
in BB 1, where the loop starts. The updated value reaches `mux3` through
`cond_br7` when the loop finishes.

The control token follows the same decision. It reaches `control_merge1`
through `cond_br5` when the loop is skipped and through `cond_br9` when
the loop finishes. The index produced by `control_merge1` tells `mux3`
which value to forward to `out0`.

```text
@loop_branch [BB 0, cond_br3]: branch condition may depend on secret input #0 ('key')
@loop_branch [BB 2, mux3]: mux select may depend on secret input #0 ('key')
@loop_branch [BB 2, end0]: output timing may depend on secret input #0 ('key') (result 'out0')
```

These are three of the thirteen warnings. The checker flags eight branch
conditions, four mux selectors and the timing of `out0`.

## Running the loop unconditionally

[loop_select.c](loop_select.c) runs the loop for `rounds` iterations
and uses the key to choose which value to return.

```c
unsigned state = value;
for (unsigned i = 0; i < rounds; ++i)
  state += state ^ (state >> 3);

return (key & 1u) ? state : value;
```

With `rounds = 7`, both runs take 9 cycles. In BB 2, `mux5` forwards the
final state, `mux7` the starting value and `mux6` the key bit. All three
wait for the same index from `control_merge1` through `fork10`. For seven
rounds, that index arrives when the loop finishes. Even the starting
value has to wait for the loop before it can reach `select0`.

<img src="graphs/loop_select.png" alt="The loop runs for both keys. The two warnings are on select0 and out0." width="80%" />

The key bit reaches `select0` through `cmpi2` and determines which value
the selector forwards. This explains the **select condition** warning.

The **output timing** warning is conservative. Once the condition is
available, `select0` can produce a result as soon as the chosen input
arrives. If one input arrives earlier, the key can affect the timing of
`out0`. The checker tracks which input the key selects and leaves the
relative arrival times of the two inputs open. The 9 / 9 measurement
shows equal latency for these runs.

## Combining the two results arithmetically

[loop_fixed.c](loop_fixed.c) keeps the unconditional loop and replaces
the final selection with the following expression.

```c
unsigned delta = state - value;
return value + (1u + (key & 1u)) * delta - delta;
```

For an even key, `delta - delta` cancels, leaving `value`. For an odd key,
`2 * delta - delta` leaves `delta`, so the result is `value + delta = state`.

In the graph, `cond_br4` receives the key as data. The public test
`rounds > 0` supplies its condition. At the loop exit, `subi0` computes
`delta` and `muli0` scales it by 1 or 2. Both keys wait for the loop and
the multiplication. The checker emits zero warnings.

<img src="graphs/loop_fixed.png" alt="The key reaches the arithmetic in BB 2 through the public loop. The final selection uses a multiplication and a subtraction." width="80%" />

## Results

Each pair is ordered by **key 0 / key 1**. The public iteration count is
`rounds = 7` throughout.

| Kernel | Warnings | Cycles | Return with value 0 | Return with value 5 |
|---|---:|---:|---:|---:|
| `loop_branch` | 13 | 2 / 9 | 0 / 0 | 5 / 722 |
| `loop_select` | 2 | 9 / 9 | 0 / 0 | 5 / 722 |
| `loop_fixed` | 0 | 13 / 13 | 0 / 0 | 5 / 722 |

## Reproduce

From the Dynamatic root, start `./bin/dynamatic` and enter the commands below.

```text
set-src security-project/loop/loop_branch.c
compile
write-hdl --hdl verilog
simulate --simulator verilator --timeout 100000
```

Dynamatic creates `out` next to the C file. Save `out/sim/report.txt` before
the next run. For the second run, change
only `key` from 0 to 1 in `main` and repeat `simulate --simulator verilator --timeout 100000`
in the same session. This reuses the Verilog in `out/hdl`. Check `Latency`
and `Comparison of [out0] : Pass` in both reports.

Repeat with `loop_select.c` and `loop_fixed.c`. Save each kernel's `out`
directory before compiling the next one. For the other input pair, set
`value = 5` and run both keys again.

With `loop_fixed.c` selected, run `set-output-dir strict` followed by
`compile --security-strict` to check the fixed version.
