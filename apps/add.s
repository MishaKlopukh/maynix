// MAYNIX Userspace Assembly App: add.s (.const + native ~> + ALU macros)
.const A 19
main:
    A ~> RA
    ADD #RA, 23, RA
    RET
