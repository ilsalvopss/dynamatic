# A secret bit controls whether the kernel reads from an array

[load_branch.c](load_branch.c) takes an eight-word array, a value to write
and two public indices (write and read). Each index identifies a word in `table`. The mask
`& 7u` keeps the low three bits, giving a position from 0 to 7.

```c
table[write_index & 7u] = value;

if (key & 1u)
  return value * table[read_index & 7u];
  
return value;
```

With `write_index = 2`, `read_index = 1` and `value = 5`, 5 is always written to `table[2]`. The low bit of `key` determines what happens
next.

- With `key = 0`, the kernel returns 5 directly.
- With `key = 1`, the kernel reads `table[1]`, which holds 1, and returns
  `5 * 1 = 5`.

The return value and the final array are identical. An observer watching
the memory requests can tell which key was used by checking whether the
kernel requested a read of word 1.

## Why the checker warns

The checker tracks the **address of each request** and **when the request
arrives** separately. In this example, the write address is always 2 and
the only possible read address is 1. The secret determines whether the
controller receives a request to read word 1 at all.

<img src="graphs/load_branch.png" alt="Full load_branch graph with the key-dependent paths highlighted in blue and the seven findings outlined in red." width="80%" />

In the graph above, `store0` sends the write address and the value to
`mem_controller1` for both keys (note the arrows are not highlighted!). 
The read takes a different route. The low three bits of `read_index` reach `cond_br3` as data. The blue
path from `key` supplies the branch condition.

With an even key, `cond_br3` sends the index to `sink0`, which discards
it. With an odd key, the index passes through two buffers and `andi2`
to `load1`. Only then does `load1` send the read address to the controller.
The checker therefore warns about **memory request timing**.

```text
@load_branch [mem_controller1]: output timing may depend on secret input #0 ('key') (memory requests for 'table')
```

In the default load-store queue (LSQ) graph, the key also controls
whether the group containing the read starts.

## Issuing the read unconditionally

[load_fixed.c](load_fixed.c) keeps the store and always reads the word
before computing the return value.

```c
unsigned product = value * table[read_index & 7u];
unsigned delta = product - value;
return value + (1u + (key & 1u)) * delta - delta;
```

For an even key, `delta - delta` cancels. For an odd key, `2 * delta - delta`
leaves the difference between the product and `value`. The result is
therefore the same as in the original kernel.

Now both keys write 5 to `table[2]` and read `table[1]`. In the graph,
`read_index` reaches `load1` through `trunci1` and `andi1` without a
branch. The highlighted path from `key` meets the result of the read at `muli1`,
where it scales `delta`. Both runs wait for the same operations, and
the checker emits zero warnings. 

<img src="graphs/load_fixed.png" width="80%" />

## Results

Each pair is ordered by **key 0 / key 1**. The initial table is filled with
`{0,1,2,3,4,5,6,7}` and `write_index = 2` throughout.

| Kernel | Warnings | Cycles | Return with value 5, read 1 | Return with value 7, read 5 | Return with value 7, read 2 |
|---|---:|---:|---:|---:|---:|
| `load_branch` | 7 | 3 / 8 | 5 / 5 | 7 / 35 | 7 / 49 |
| `load_fixed` | 0 | 10 / 10 | 5 / 5 | 7 / 35 | 7 / 49 |

Both versions finish with `{0,1,5,3,4,5,6,7}` for the first pair and
`{0,1,7,3,4,5,6,7}` for the other two. When the indices coincide, the
read sees the newly written 7, so the odd key returns 49.

## Reproduce

From the Dynamatic root, start `./bin/dynamatic` and enter the commands below.

[! NOTE: the default LSQ generator emits VHDL. Verilator was instead used for these measurements,
`--disable-lsq` selects the Verilog memory controller !]

```text
set-src security-project/load/load_branch.c
compile --disable-lsq
write-hdl --hdl verilog
simulate --simulator verilator --timeout 100000
```

Save `out/sim/report.txt` before the next run. For the second run, change
only `key` from 0 to 1 and repeat `simulate --simulator verilator --timeout 100000`
in the same session. This reuses the Verilog in `out/hdl`. Check `Latency`
and `Comparison of [out0] : Pass` in both reports. Also check
`Comparison of [table] : Pass` and compare the eight words of transaction  0 in `out/sim/C_OUT/output_table.dat` and `out/sim/HDL_OUT/output_table.dat`.

Repeat with `load_fixed.c`. For the other input pairs, set `value = 7`
and use `read_index = 5` and then 2, running both keys each time.

To inspect the default LSQ, run `compile --buffer-algorithm on-merges`
for each kernel. The request warning names `lsq1` and the counts are
the same. Append `--security-strict` to either compile command for
`load_fixed.c` to verify that both builds pass.