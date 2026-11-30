#!/usr/bin/env python3
"""Generate relocatable M68000 IEEE-754 binary32 runtime header from tools/m68k/m68k_fp.c."""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile

LINKER_SCRIPT = """\
ENTRY(_fp_table)
SECTIONS {
  . = 0x00000000;
  .text : {
    *(.text.entry)
    *(.text .text.*)
    *(.rodata .rodata.* .srodata .srodata.*)
  }
  /DISCARD/ : { *(.comment) *(.eh_frame*) *(.debug*) }
}
"""


def find_toolchain():
    gcc = shutil.which("m68k-elf-gcc")
    objcopy = shutil.which("m68k-elf-objcopy")
    readelf = shutil.which("m68k-elf-readelf")
    if not (gcc and objcopy and readelf):
        sys.exit("m68k-elf-gcc / m68k-elf-binutils required (brew install m68k-elf-gcc)")
    return gcc, objcopy, readelf


def parse_text_relocs(readelf_out):
    """Extract .rela.text R_68K_32 absolute relocations (PC-relative ones need no fixup)."""
    in_text = False
    relocs32 = []

    for line in readelf_out.splitlines():
        if line.startswith("Relocation section "):
            in_text = "'.rela.text'" in line
            continue
        if not in_text:
            continue
        m = re.match(
            r"^\s*([0-9a-fA-F]+)\s+[0-9a-fA-F]+\s+(R_68K_\w+)\s+([0-9a-fA-F]+)\s+(.+?)\s*$",
            line,
        )
        if not m:
            continue
        off = int(m.group(1), 16)
        rtype = m.group(2)
        sym_val = int(m.group(3), 16)
        sym_expr = m.group(4).strip()
        add_m = re.match(r"^(.*?)\s*([+-])\s*([0-9a-fA-Fx]+)$", sym_expr)
        addend = 0
        if add_m:
            sign = -1 if add_m.group(2) == "-" else 1
            addend = sign * int(add_m.group(3), 0)
        target = sym_val + addend

        if rtype == "R_68K_32":
            relocs32.append((off, target))
        elif rtype in ("R_68K_PC8", "R_68K_PC16", "R_68K_PC32"):
            continue
        else:
            raise RuntimeError(f"Unhandled relocation type {rtype} at 0x{off:x}")

    return relocs32


def write_header(out_path, bin_data, relocs32):
    lines = [
        "/*",
        " * Relocatable M68000 IEEE-754 binary32 floating-point runtime for IR4th.",
        " * Auto-generated from tools/m68k/m68k_fp.c by tools/m68k/gen_m68k_fp.py (do not edit manually).",
        " * Regenerate with: make rt-m68k",
        " */",
        "#ifndef BE_M68K_FP_H",
        "#define BE_M68K_FP_H",
        "",
        "/* Jump-table offsets (4 bytes per BRA.W instruction) */",
        "enum {",
        "    RT_FP_ADD  = 0x00,",
        "    RT_FP_SUB  = 0x04,",
        "    RT_FP_MUL  = 0x08,",
        "    RT_FP_DIV  = 0x0C,",
        "    RT_FP_NEG  = 0x10,",
        "    RT_FP_CMP  = 0x14,",
        "    RT_FP_ITOF = 0x18,",
        "    RT_FP_FTOI = 0x1C",
        "};",
        "",
        f"static const u8 be_m68k_fp[{len(bin_data)}] = {{",
    ]
    for off in range(0, len(bin_data), 12):
        chunk = ", ".join(f"0x{b:02X}" for b in bin_data[off : off + 12])
        comma = "," if off + 12 < len(bin_data) else ""
        lines.append(f"    {chunk}{comma}")
    lines.append("};")
    lines.append("")

    if relocs32:
        lines.append(f"static const u16 be_m68k_fp_relocs32[{len(relocs32) * 2}] = {{")
        for idx, (off, tgt) in enumerate(relocs32):
            comma = "," if idx + 1 < len(relocs32) else ""
            lines.append(f"    0x{off:04X}, 0x{tgt:04X}{comma}")
        lines.append("};")
    else:
        lines.append("static const u16 be_m68k_fp_relocs32[2] = { 0, 0 };")
    lines.append(f"#define BE_M68K_FP_RELOC32_CNT {len(relocs32)}")
    lines.append("")
    lines.append("#endif /* BE_M68K_FP_H */")
    lines.append("")

    with open(out_path, "w") as f:
        f.write("\n".join(lines))


def main():
    parser = argparse.ArgumentParser(description="Generate M68000 soft-float C header.")
    parser.add_argument("--input", default="tools/m68k/m68k_fp.c")
    parser.add_argument("--output", default="src/backend/m68k_fp.h")
    args = parser.parse_args()

    gcc, objcopy, readelf = find_toolchain()
    with tempfile.TemporaryDirectory() as d:
        obj = os.path.join(d, "fp.o")
        lds = os.path.join(d, "ld.ld")
        elf = os.path.join(d, "fp.elf")
        binf = os.path.join(d, "fp.bin")
        with open(lds, "w") as f:
            f.write(LINKER_SCRIPT)

        subprocess.run([
            gcc, "-mcpu=68000", "-Os", "-ffreestanding",
            "-fno-asynchronous-unwind-tables", "-fno-unwind-tables",
            "-c", args.input, "-o", obj,
        ], check=True)
        subprocess.run([
            gcc, "-mcpu=68000", "-nostdlib",
            "-Wl,-q", "-T", lds, obj, "-lgcc", "-o", elf,
        ], check=True)
        subprocess.run([objcopy, "-O", "binary", elf, binf], check=True)
        rel_out = subprocess.run([readelf, "-r", elf], capture_output=True, text=True, check=True).stdout
        bin_data = open(binf, "rb").read()

    relocs32 = parse_text_relocs(rel_out)
    write_header(args.output, bin_data, relocs32)
    print(f"Generated {args.output}: {len(bin_data)} bytes, {len(relocs32)} reloc32s")


if __name__ == "__main__":
    main()
