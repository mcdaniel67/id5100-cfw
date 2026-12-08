#!/usr/bin/env bash
# Probe the local RX toolchain situation and print the reproducible build path.
#
# This script is read-only.  It does not download or install anything.
#
#   tools/target/check_rx_toolchain.sh
#
# What "installed" means for this project:
#   * Ghidra + the rx-proc-ghidra extension (already the analysis tool);
#   * a GNU rx-elf binutils/GCC pair for assembling and linking hook code.
# Ghidra can assemble single RX instructions, but it is not a linker and its
# big-endian programs store instruction bytes word-swapped; a real rx-elf
# toolchain is the reproducible path for anything larger than a trampoline.

set -u

# The project-local toolchain lives under $RX_PREFIX (default ~/rx); include it
# even when the operator has not exported that bin directory in PATH.
RX_BIN="${RX_PREFIX:-$HOME/rx}/bin"
case ":$PATH:" in
    *":$RX_BIN:"*) ;;
    *) PATH="$RX_BIN:$PATH" ;;
esac
export PATH

have() { command -v "$1" >/dev/null 2>&1; }
say()  { printf '%-24s %s\n' "$1" "$2"; }

echo "== host tools =="
for t in gcc make flex bison m4 makeinfo texinfo; do
    if have "$t"; then say "$t" "$($t --version 2>/dev/null | head -1)"; else say "$t" "MISSING"; fi
done

echo
echo "== GNU RX target =="
rx_found=0
for t in rx-elf-gcc rx-elf-as rx-elf-ld rx-elf-objcopy rx-elf-objdump rx-elf-readelf; do
    if have "$t"; then
        say "$t" "$(command -v "$t")"
        rx_found=1
    else
        say "$t" "MISSING"
    fi
done
if have rx-elf-gcc; then
    if rx-elf-gcc --target-help 2>/dev/null | grep -q -- '-mcpu='; then
        say "rx-elf -mcpu" "supported (use -mcpu=rx610; -misa=v1 is rejected)"
    else
        say "rx-elf -mcpu" "not reported by --target-help"
    fi
fi
if have objdump; then
    if objdump -i 2>/dev/null | grep -qi '^rx'; then
        say "host objdump rx" "yes"
    else
        say "host objdump rx" "no (host binutils is not a multi-target RX build)"
    fi
fi
if have llvm-mc; then
    if llvm-mc --version 2>/dev/null | grep -qi '^\s*rx'; then
        say "llvm rx target" "yes"
    else
        say "llvm rx target" "no (LLVM 23 has no RX backend here)"
    fi
fi

echo
echo "== Ghidra RX extension =="
ghidra_home=${GHIDRA_INSTALL_DIR:-/opt/ghidra}
if [[ -x "$ghidra_home/support/analyzeHeadless" ]]; then
    say "analyzeHeadless" "$ghidra_home/support/analyzeHeadless"
else
    say "analyzeHeadless" "MISSING (set GHIDRA_INSTALL_DIR)"
fi
settings_dir=$(find "$HOME/.config/ghidra" -maxdepth 1 -type d -name 'ghidra_*' 2>/dev/null | sort | tail -1)
if [[ -n "${settings_dir:-}" && -d "$settings_dir/Extensions/rx-proc-ghidra" ]]; then
    say "rx extension" "$settings_dir/Extensions/rx-proc-ghidra"
    cspec="$settings_dir/Extensions/rx-proc-ghidra/data/languages/rx62t.cspec"
    if [[ -f "$cspec" ]]; then
        say "ABI cspec" "$cspec (default __fastcall: R1-R4 args, R1 return; R6-R13 unaffected)"
    fi
else
    say "rx extension" "MISSING (see notes/FIRMWARE-ARCH.md import section)"
fi

echo
echo "== existing analysis exports =="
root=$(cd "$(dirname "$0")/../.." && pwd)
for f in work/images/M_app.bin work/rx/M_app.lst work/rx/M_app.functions.tsv work/rx/M_app.refs.tsv; do
    if [[ -f "$root/$f" ]]; then
        say "$f" "$(stat -c '%s bytes' "$root/$f")"
    else
        say "$f" "missing (run tools/rx/rx_analyze.py)"
    fi
done

echo
echo "== reproducible GNU RX build (network needed only for source tarballs) =="
cat <<'EOF'
  # binutils: this is the target the extension README names (elf32-rx-be-ns)
  ../binutils/configure --target=rx-elf --prefix="$HOME/rx" \
      --disable-nls --disable-werror --disable-gdb --disable-sim
  make -j"$(nproc)" && make install

  # GCC RX, freestanding C only (no newlib needed for hooks that avoid libc)
  ../gcc/configure --target=rx-elf --prefix="$HOME/rx" \
      --enable-languages=c --without-headers --with-newlib \
      --disable-libssp --disable-threads --disable-shared --disable-nls
  make -j"$(nproc)" all-gcc all-target-libgcc && make install

  # compile for the image's data mode (MDE=1); RX instructions stay little-endian
  rx-elf-gcc -mbig-endian-data -mcpu=rx610 -O2 -ffreestanding -fno-pic -fno-pie \
      -c hook.c -o hook.o
  rx-elf-ld -Ttext=0xFFFCDD00 --section-start=.text=0xFFFCDD00 \
      -o hook.elf hook.o
  # .mot path: use elf32-rx-be-ns so binutils preserves device/fetch order
  rx-elf-objcopy -I elf32-rx-be-ns -O srec hook.elf hook.mot
EOF

if [[ $rx_found -eq 0 ]]; then
    echo
    echo "No rx-elf toolchain is installed.  Ghidra's assembler is enough only for"
    echo "single instructions/trampolines; use the recipe above for a C hook."
fi
