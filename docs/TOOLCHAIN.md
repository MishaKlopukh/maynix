# MAYNIX 1.0 Full-Featured Self-Hosting Toolchain (`cc`, `as`, `dis`)

## On-Chip Optimizing C Compiler (`cc`)
```sh
cc -O0 /src/opt.c -o /bin/opt0       # 204w MEXE64/32
cc -O2 /src/opt.c -o /bin/opt2       # 168w MEXE64/32 (-17.6% size!)
cc /src/fib.c -o /bin/fib            # recursive fib(10) -> 55
cc /src/bank.c -o /bin/bank          # MAYN32 banked memory -> 1240
cc /src/full_c.c -o /bin/full_c      # #include, struct, ptr, enum, sizeof, switch, do-while, ?: -> 23
```

### Supported C Language Features (Parity with Host `mayn_cc`)
- **Preprocessor** (runs into SHRAM Bank 1 to preserve private LRAM): `#include "/path/to/header.h"` (reads directly from MFS2), `#define NAME VAL` (decimal/hex), `#ifdef` / `#ifndef` / `#else` / `#endif`
- **Types & Declarations**: `int`, `char`, `short`, `long`, `unsigned`, `signed`, `const`, `static`, `void`, pointers (`*`), 1D local & global arrays, initialized globals (`int g[] = {1,2,3};`), `struct`, `typedef struct`, `enum`, `sizeof(...)`, type casts `(int)x`
- **Member & Pointer Access**: `*p`, `&x`, `a[i]`, `s.field`, `p->field` (both rvalue & lvalue), function addresses & `call_addr(addr)`
- **Operators**: `+`, `-`, `*`, `/` (HW divider), `%` (HW divider), `<<`, `>>`, `&`, `|`, `^`, `~`, `==`, `!=`, `<`, `<=`, `>`, `>=`, short-circuit `&&` / `||`, `!`, unary `-`, ternary `?:`, prefix/postfix `++`/`--`, and all compound assignments (`+=`, `-=`, `*=`, `/=`, `%=`, `<<=`, `>>=`, `&=`, `|=`, `^=`)
- **Control Flow**: `if`/`else`, `while`, `do-while`, `for`, `switch`/`case`/`default`, `break`, `continue`, `return`
- **Built-ins & Kernel Syscalls**: `puts`, `putint`, `putc`, `getc`, `getpid`, `ticks`, `sync`, `peek`, `poke`, `bank_alloc`, `bank_free`, `bank_map`, `call_addr`, `syscall`

### On-Chip `-O2` Optimizations
- Constant folding across arithmetic, bitwise, shift, comparison, unary (`-`, `!`, `~`), and ternary expressions
- Algebraic identities (`x+0`, `x-0`, `x*1`, `x*0`, `x<<0`, `x>>0`)
- Power-of-2 strength reduction (`x*2^k -> x<<k`, `x/2^k -> x>>k`, `x%2^k -> x&(2^k-1)`)
- Dead-branch elimination (`if (0)`, `if (1)`, constant ternary)
- Direct-immediate ALU operands (eliminates stack push/pop on constant RHS)
- Peephole pass (eliminates redundant `PUSH #RA; POP reg` pairs)

## On-Chip Full 2-Pass Assembler (`as`) & Disassembler (`dis`)
- **Native MAYN syntax**: `src ~> dst` with literals, `#addr`/`#reg`, `reg+imm`, `reg-imm`, labels, `.const` symbols, hex (`0x..`), and char (`'A'`) literals
- **Dense SWI addressing**: unbased absolute memory operands use the complete unsigned SWI fields; immediate values and base-relative offsets remain signed
- **Directives**: `.const NAME VAL`, `.word VAL`, `.space N`, `label:`
- **Mnemonics**: `MOV`, `ADD`, `SUB`, `MUL`, `AND`, `OR`, `XOR`, `SHL`, `SHR`, `PUSH`, `POP`, `JMP`, `JZ`, `JNZ`, `CALL`, `SYSCALL`, `RET`
- **Disassembler**: `dis /bin/<prog>` decodes any `MEXE64` or `MEXE32` binary in MFS2

## Native instruction debugger (`mdb`)

Compile with `cc /src/fib.c -o /tmp/fib`, then start `mdb /tmp/fib`. The debugger provides native instruction stepping, address breakpoints, CPU register editing, target memory inspection/editing and SWI/DWI disassembly on MAYN32 and MAYN64. The kernel stops and resumes the real program using software interrupts; the target uses the normal loader and syscall path. See `man mdb` for commands and current limits. Run `make test-mdb` for shell-based disk-boot integration tests on both architectures.
