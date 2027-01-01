#!/bin/sh
# Check transitive selection and that an unreferenced object is omitted.
set -eu
work=$(mktemp -d "${TMPDIR:-/tmp}/maynix-link.XXXXXX")
trap 'rm -rf "$work"' EXIT
printf '%s\n' 'int answer(void); int main(void) { return answer(); }' > "$work/main.c"
printf '%s\n' 'int helper(void); int answer(void) { return helper(); }' > "$work/answer.c"
printf '%s\n' 'int helper(void) { return 42; }' > "$work/helper.c"
printf '%s\n' 'int never_used(void) { return 99; }' > "$work/unused.c"
for bits in 32 64; do
    for name in main answer helper unused; do
        build/mcc -m"$bits" -O2 -c --mexe -o "$work/$name.mo" "$work/$name.c"
    done
    if [ "$bits" = 32 ]; then origin=0x600000; else origin=0x6000000000000; fi
    ../build/maynix_ld -"$bits" -f mexe --org "$origin" --entry _mexe_entry \
        "$work/main.mo" --library "$work/helper.mo" --library "$work/answer.mo" \
        --library "$work/unused.mo" -s "$work/syms" -o "$work/out.mexe"
    grep -q 'fn_answer' "$work/syms"
    grep -q 'fn_helper' "$work/syms"
    if grep -q 'fn_never_used' "$work/syms"; then exit 1; fi
done
