# A secret bit selects the input or its product

[product_select.c](product_select.c) takes two public inputs (`value` and
`factor`). The low bit of `key` selects the return value.

```c
return (key & 1u) ? value * factor : value;
```

With `value = 0` and `factor = 3`, both choices give the same result.

- With `key = 0`, the kernel returns 0 directly.
- With `key = 1`, the kernel returns `0 * 3 = 0`.

An observer measuring the latency can tell which key was used.
The kernel returns after 1 cycle for `key = 0` and after 5 for `key = 1`.

## Why the checker warns

The checker tracks the **condition of the select** and **when the selected
value becomes available**. In this example, the two inputs of the select
arrive at different times.

<img src="graphs/product_select.png" alt="The key controls select0. The direct input comes from fork0 and the product comes from muli0. Red outlines mark select0 and out0." width="80%" />

In the graph above, `fork0` sends one copy of `value` directly to
`select0` and another to `muli0`. The multiplier takes four cycles.
The blue path from `key` supplies the condition through `cmpi0`, which
checks whether the key is even.

With an even key, `select0` can forward the direct value as soon as the
condition and that value arrive. With an odd key, it must wait for
`muli0`. The checker therefore warns about the **select condition**
and the **timing of the output**.

```text
@product_select [BB 0, end0]: output timing may depend on secret input #0 ('key') (result 'out0')
@product_select [BB 0, select0]: select condition may depend on secret input #0 ('key')
```

## Combining the two results arithmetically

[product_fixed.c](product_fixed.c) computes the difference between the
product and the original value.

```c
unsigned product = value * factor;
unsigned delta = product - value;
return value + (1u + (key & 1u)) * delta - delta;
```

For an even key, `delta - delta` cancels, leaving `value`. For an odd key,
`2 * delta - delta` leaves `delta`, so the result is `value + delta = product`.

In the graph, `addi0` computes `factor - 1` and `muli0` multiplies it by
`value`, giving `delta`. The highlighted path from `key` supplies the
scale factor at `muli1`. Both runs wait for the same two multiplications,
and the checker emits zero warnings.

<img src="graphs/product_fixed.png" alt="The key supplies a multiplier operand. Both keys use the same arithmetic path to out0." width="80%" />

## Results

Each pair is ordered by **key 0 / key 1**. The public input `factor` is 3 throughout.

| Kernel | Warnings | Cycles | Return with value 0 | Return with value 5 |
|---|---:|---:|---:|---:|
| `product_select` | 2 | 1 / 5 | 0 / 0 | 5 / 15 |
| `product_fixed` | 0 | 9 / 9 | 0 / 0 | 5 / 15 |

## Reproduce

From the Dynamatic root, start `./bin/dynamatic` and enter the commands below.

```text
set-src security-project/product/product_select.c
compile
write-hdl --hdl verilog
simulate --simulator verilator --timeout 100000
```

Dynamatic creates `out` next to the C file. Save `out/sim/report.txt` before
the next run. For the second run, change
only `key` from 0 to 1 in `main` and repeat `simulate --simulator verilator --timeout 100000`
in the same session. This reuses the Verilog in `out/hdl`. Check `Latency`
and `Comparison of [out0] : Pass` in both reports.

Save the `out` directory and repeat with `product_fixed.c`. For the other
input pair, set `value = 5` and run both keys again.

With `product_fixed.c` selected, run `set-output-dir strict` followed by
`compile --security-strict` to check the fixed version.
