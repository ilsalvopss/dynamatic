# The secret changes how long it takes to compute the GCD

[gcd_branch.c](gcd_branch.c) adapts the [GCD implementation in Dynamatic's integration tests](../../integration-test/gcd/gcd.c)
to two unsigned 32-bit inputs. The first input `a` is secret and the
second input `b` is public. The kernel returns their greatest common
divisor.

If either input is zero, the kernel returns the other one. Otherwise,
it removes common factors of two, counts them in `k` and shifts each
operand until it is odd. The main loop then works with two odd numbers:

```c
while (a != 0) {
  unsigned diff = a < b ? b - a : a - b;
  if (a < b)
    b = a;
  a = diff;
  while (a != 0 && (a & 1u) == 0)
    a >>= 1;
}
return b << k;
```

Each iteration keeps the smaller number in `b` and puts the difference
in `a`, then if it is nonzero, the kernel shifts it
right until it is odd.

With `b = 7`, the following two secret inputs both give a GCD of 1:

- With `a = 10`, the initial shift gives 5. The main loop computes
  the differences 2, 4 and 0. **The kernel takes 23 cycles.**
- With `a = 15`, both inputs are already odd. The differences are
  8, 6, 2 and 0. **The kernel takes 27 cycles.**

The return value is identical. The number of subtractions and shifts
depends on the secret.

## Why the checker warns

The checker follows the secret through the **loop conditions** and the
**choice of which operand to subtract**.

<img src="graphs/gcd_branch.png" width="80%" />

```text
@gcd_branch [BB 5, cond_br23]: branch condition may depend on secret input #0 ('a')
@gcd_branch [BB 10, select1]: select condition may depend on secret input #0 ('a')
@gcd_branch [BB 13, end0]: output timing may depend on secret input #0 ('a') (result 'out0')
```

These are three of the 62 warnings. The checker flags 36 branch
conditions, 23 mux selectors, two select conditions and the timing
of `out0`. One comparison can control several branches. For example,
`fork19` sends the result of `cmpi4` to five branches that route the
loop variables and the control token.

## Running a fixed number of steps

[gcd_fixed.c](gcd_fixed.c) adapts BoringSSL's binary GCD to two unsigned
32-bit inputs. It runs one loop for (always) 64 iterations.
See: [BoringSSL's `bn_gcd_consttime`](https://boringssl.googlesource.com/boringssl.git/+/1044553d6d43632d0272e60b21166bb41e49bfa2/crypto/fipsmodule/bn/gcd.c)

```c
unsigned both_odd = a & b & 1u;
unsigned subtract_b = 0u - (both_odd & (a >= b));
unsigned subtract_a = 0u - (both_odd & (a < b));
unsigned next_a = a - (b & subtract_b);
unsigned next_b = b - (a & subtract_a);
unsigned even_a = 1u ^ (next_a & 1u);
unsigned even_b = 1u ^ (next_b & 1u);
shift += even_a & even_b;
a = next_a >> even_a;
b = next_b >> even_b;
```

After each iteration, the GCD of the original inputs is still
`2^shift * gcd(a, b)`, where `a` and `b` are the current operands.
Subtracting the smaller operand preserves the GCD. When only one result
is even, halving it also preserves the GCD. When both are even, halving
both removes a common factor of two. Incrementing `shift` accounts for
that factor.

As long as both operands are positive, **each iteration removes at
least one bit from the total**.

- If either operand is even, shifting it right by one removes one bit.
  When both are even, each loses a bit.
- If both are odd, call the larger one `x` and the smaller one `y`.
  The new value `(x - y) / 2` is smaller than `x / 2`, so it needs
  at least one fewer bit than `x`. The other operand stays the same.

The two inputs start with at most 32 + 32 = 64 bits. If both were
still positive after 63 iterations, they would need at least two bits
in total. But those iterations would have removed at least 63 bits,
leaving at most one. So at least one operand must be zero by then.

The kernel uses BoringSSL's bound of 32 + 32 iterations. Once one
operand reaches zero, both subtraction masks stay zero. If the other
operand is still even, the kernel halves it and increments `shift`.
For example, starting with 0 and 12 gives 0 and 6, then 0 and 3.
The final expression restores the two factors of two and returns 12.

<img src="graphs/gcd_fixed.png" width="80%" />

In the graph, `cmpi0` checks `a < b` and `cmpi1` checks `a >= b`.
The masks reach `andi2` and `andi5`, which compute the amounts to
subtract. The differences from `subi1` and `subi3` reach the right
shifts `shrui0` and `shrui1`.

The loop counter goes through `addi1` and `cmpi2`, which checks
`i + 1 < 64`. Only this public comparison supplies the five branch
conditions through `fork13`. The checker emits zero warnings.

## Results

For `b = 7` and `b = 20`, each pair is ordered by **a = 10 / a = 15**.
For `b = 0`, the inputs are **a = 0 / a = 15**.

| Kernel | Warnings | Cycles with b = 7 | Cycles with b = 20 | Cycles with b = 0 |
|---|---:|---:|---:|---:|
| `gcd_branch` | 62 | 23 / 27 | 15 / 19 | 2 / 3 |
| `gcd_fixed` | 0 | 66 / 66 | 66 / 66 | 66 / 66 |

Both versions return 1 / 1 for `b = 7`, 10 / 5 for `b = 20` and
0 / 15 for `b = 0`. All twelve simulations matched the C results.
Each kernel used identical Verilog across runs.

## Reproduce

From the Dynamatic root, start `./bin/dynamatic` and enter the commands below.

```text
set-src security-project/gcd/gcd_branch.c
compile
write-hdl --hdl verilog
simulate --simulator verilator --timeout 100000
```

Save `out/sim/report.txt` before the next run. Change only `a` from
10 to 15 in `main` and repeat `simulate --simulator verilator --timeout 100000`
in the same session. This reuses the Verilog in `out/hdl`. Check
`Latency` and `Comparison of [out0] : Pass` in both reports.

Repeat with `b = 20` and then with `b = 0`, using the inputs in the
table above. Save the `out` directory and repeat with `gcd_fixed.c`.
With the fixed version selected, run `set-output-dir strict` followed
by `compile --security-strict`.
