# MAYNIX Self-Hosting Toolchain (`cc` & `as`)

MAYNIX includes both a native C compiler (`cc`) and a native 2-pass assembler (`as`) that run directly inside the OS, auto-detect 64-bit vs. 32-bit hardware at runtime, and emit persistent `MEXE` executables into MFS.

## On-Chip C Compiler (`cc`)
```sh
cc /src/hello.c -o /bin/hello
hello
# Hello from MAYNIX!
```

### Supported C Language Subset
- Entry point: `int main() { ... }`
- Variables: up to 16 local `int` variables per function (`int x;`, `int x = expr;`, `x = expr;`)
- String literals with escape sequences (`\n`, `\t`, `\\`, `\"`), automatically embedded in the MEXE data tail and patched at compile time
- Operators: `+`, `-`, `*`, `&`, `|`, `^`, `<<`, `>>`, `==`, `!=`, `<`, `<=`, `>`, `>=`, unary `-`, `!`
- Control flow: `if (...) ... else ...`, `while (...) ...`, `return expr;`
- Built-in kernel syscalls: `puts(s)`, `putint(n)`, `putc(c)`, `getc()`, `getpid()`, `ticks()`, `sync()`, `syscall(num, a0, a1, a2)`

## On-Chip 2-Pass Assembler (`as`)
```sh
as /src/add.s -o /bin/add
add
echo $?
# 42
```

### Supported Assembly Syntax
- Labels: `main:`, `loop:` (2-pass forward & backward resolution)
- Data movement: `MOV RA 19`, `MOV RB RA` (supports `RA`, `RB`, `RC`, `SP`, `FP`, `RP` and immediate literals)
- ALU operations: `ADD`, `SUB`, `MUL`, `AND`, `OR`, `XOR` (`dst, imm/reg`)
- Control flow: `JMP label`, `RET`
- Kernel syscalls: `SYSCALL num` (passes `RA`, `RB`, `RC` as `a0`, `a1`, `a2`, preserves `RP`)
