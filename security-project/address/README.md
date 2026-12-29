# The secret determines which word the kernel reads

[address_read.c](address_read.c) takes an eight-word array and a secret
key. The mask `& 7u` keeps the low three bits of the key, giving an index
from 0 to 7.

```c
return table[key & 7u];
```

The initial array is `{3, 11, 4, 8, 2, 11, 6, 9}`. Two positions hold
the same value.

- With `key = 1`, the kernel reads `table[1]` and returns 11.
- With `key = 5`, the kernel reads `table[5]` and returns 11.

Both runs take 2 cycles. An observer watching the memory interface can
still distinguish the keys by looking at the address of the read. In
the [conditional read](../load/README.md), the key determines whether
the kernel issues a read. Here it determines which word the kernel reads.

## Why the checker warns

The checker tracks the **address of each request**. In the graph below,
`trunci0` keeps the low three bits of `key` and `andi0` applies the mask.
The result reaches `load0` as the address of the word to read.

<img src="graphs/address_read.png" alt="The key supplies the address to load0. The controller returns the word to load0 and signals completion on table_end." width="80%" />

The two arrows between `load0` and `mem_controller1` carry different
information. `load0` sends the address to the controller. The controller
returns the word to `load0`, which forwards it to `out0`.

```text
@address_read [BB 0, load0]: load address may depend on secret input #0 ('key')
@address_read [mem_controller1]: output timing may depend on secret input #0 ('key') (memory requests for 'table')
```

The checker also warns about the timing of `out0` and `table_end`, the
token that signals completion of the memory accesses. A different
address can affect the time it takes memory to respond. In these runs,
the measured difference is in the address itself.

## Reading all eight words

[address_fixed.c](address_fixed.c) reads the array in order and uses
the key to decide "how much" each word contributes to the result.

```c
unsigned index = key & 7u;
unsigned result = 0;
for (unsigned i = 0; i < 8; ++i) {
  unsigned word = table[i];
  unsigned match = i == index;
  result += (word << match) - word;
}
return result;
```

For `key = 5`, the kernel reads `table[0]` first. The comparison gives
0, so the kernel adds `3 - 3 = 0`. At `i = 5`, the comparison gives 1
and the kernel adds `2 * 11 - 11 = 11`. The two remaining reads add zero.
Exactly one index matches, so the sum is always `table[key & 7u]`.

<img src="graphs/address_fixed.png" width="80%" />

In the graph, `mux0` carries the public counter `i` and `mux2` carries
the secret index. `fork2` sends `i` to both `load0` and `cmpi0`. The
secret index reaches `cmpi0` through `fork3`. The comparison supplies
the shift amount at `shli0`. A separate comparison, `cmpi1`, checks
`i + 1 < 8` and controls the loop. The checker emits zero warnings.

## Results

Each pair is ordered by **key 1 / key 5**. For the second input pair,
change only `table[5]` from 11 to 19.

| Kernel | Warnings | Cycles | Return with word 5 = 11 | Return with word 5 = 19 |
|---|---:|---:|---:|---:|
| `address_read` | 4 | 2 / 2 | 11 / 11 | 11 / 19 |
| `address_fixed` | 0 | 18 / 18 | 11 / 11 | 11 / 19 |

The Verilator testbench recorded these read addresses for both arrays.

| Kernel | Key 1 | Key 5 |
|---|---|---|
| `address_read` | 1 | 5 |
| `address_fixed` | 0, 1, 2, 3, 4, 5, 6, 7 | 0, 1, 2, 3, 4, 5, 6, 7 |

All eight simulations matched the C results. The final array matched the
input in each run, and each kernel used identical Verilog across runs.

## Reproduce

From the Dynamatic root, start `./bin/dynamatic` and enter the commands below.
The default build uses a Verilog memory controller for this read-only array.

```text
set-src security-project/address/address_read.c
compile
write-hdl --hdl verilog
simulate --simulator verilator --timeout 100000
```

Save `out/sim/report.txt` before the next run. Change only `key` from 1 to 5
in `main` and repeat `simulate --simulator verilator --timeout 100000` in
the same session. Check `Latency`, `Comparison of [out0] : Pass` and
`Comparison of [table] : Pass` in both reports.

Set `table[5]` to 19 in the initializer and run both keys again. Save
the `out` directory and repeat with `address_fixed.c`. With the fixed
version selected, run `set-output-dir strict` followed by
`compile --security-strict`.

### Inspect the read addresses

After each simulation, open `out/sim/HDL_SRC/tb_address_read.v` or
`tb_address_fixed.v` and insert these lines just before `endmodule`.
The testbench connects `table_ce1` to the read enable and
`table_address1` to the read address.

```verilog
always @(posedge tb_clk) begin
  if (!tb_rst && table_ce1)
    $display("read %0d", table_address1);
end
```

In a terminal at the Dynamatic root, run these two commands.

```sh
cd security-project/address/out/sim/HLS_VERIFY
sh simulation_verilator.sh
```

The script replays the current inputs and prints one word index per
read in the terminal. With `address_read.c` and `key = 1`,
`read 1` should be printed.