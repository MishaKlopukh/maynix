# MAYNIX 1.0 Optimizing Self-Hosting Toolchain (`cc`, `as`, `dis`)

## On-Chip Optimizing C Compiler (`cc`)
```sh
cc -O0 /src/opt.c -o /bin/opt0   # 167w MEXE64/32
cc -O2 /src/opt.c -o /bin/opt2   # 135w MEXE64/32 (-19.2% size!)
cc /src/fib.c -o /bin/fib        # recursive fib(10) -> 55
cc /src/bank.c -o /bin/bank      # MAYN32 banked memory provisioning -> 1240
```

### Supported C Language Features
- **Preprocessor**: `#define NAME VAL` object-like macros
- **Functions**: Multi-function programs, up to 4 `int` parameters, forward & recursive calls
- **Storage**: Global variables, 1D global arrays (`int g_arr[N];`, `g_arr[i]`), local variables
- **Control flow**: `if`/`else`, `while`, `for`, `break`, `continue`, `return`
- **Operators**: `+`, `-`, `*`, `/` (HW divider), `%` (HW divider), `&`, `|`, `^`, `<<`, `>>`, `==`, `!=`, `<`, `<=`, `>`, `>=`, `&&`, `||`, `!`, unary `-`, `+=`, `-=`, `*=`, `++`, `--`
- **Built-ins & Syscalls**: `puts`, `putint`, `putc`, `getc`, `getpid`, `ticks`, `sync`, `peek`, `poke`, `bank_alloc`, `bank_free`, `bank_map`, `syscall`

### On-Chip `-O2` Optimizations
- Constant folding on arithmetic and shift expressions (`2 + 3 * 2` → single immediate load)
- Algebraic identities (`x + 0`, `x - 0`, `x * 1`, `x * 0`)
- Power-of-2 strength reduction (`x * 2/4/8/16/32/64` → `x << k`)
- Direct-immediate ALU operands (eliminates stack push/pop on `x + imm`, `x < imm`, `x == imm`)

## On-Chip 2-Pass Assembler (`as`) & Disassembler (`dis`)
- `as /src/add.s -o /bin/add` — Supports labels, `.word`, `MOV`, `ADD`/`SUB`/`MUL`/`AND`/`OR`/`XOR`/`SHL`/`SHR`, `PUSH`/`POP`, `JMP`/`JZ`/`JNZ`/`CALL`/`RET`, `SYSCALL`.
- `dis /bin/add` — Decodes MEXE64 and MEXE32 machine instructions directly inside MAYNIX.
