// Dump controller memory as bytes, 32-bit words and ASCII, and follow
// plausible flash/RAM pointers one level for descriptor tables.
//
//   analyzeHeadless work/ghidra/controller id5100-controller \
//     -process F_app.bin -noanalysis -readOnly \
//     -scriptPath tools/controller \
//     -postScript DumpControllerMemory.java 0x080321e0:0x44 0x08073a30:0x80
//
// Ranges are addr:length.  For every aligned word that looks like an address
// (0x08000000 flash or 0x20000000 RAM) the target is printed as a string or
// word, which is enough to label descriptor tables without a Python round
// trip.  The image is a flat BinaryLoader import at 0x08000000, so addresses
// are also file offsets + 0x08000000.

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.mem.Memory;

public class DumpControllerMemory extends GhidraScript {
    private static final long FLASH_LO = 0x08000000L;
    private static final long FLASH_HI = 0x080c0000L;
    private static final long RAM_LO = 0x20000000L;
    private static final long RAM_HI = 0x20020000L;

    private static boolean plausible(long v) {
        return (v >= FLASH_LO && v < FLASH_HI) || (v >= RAM_LO && v < RAM_HI);
    }

    private String targetString(long v) {
        try {
            Address a = toAddr(v & ~1L);   // Thumb pointers carry bit 0
            StringBuilder sb = new StringBuilder();
            for (int i = 0; i < 48; i++) {
                int c = currentProgram.getMemory().getByte(a.add(i)) & 0xff;
                if (c == 0) break;
                if (c >= 0x20 && c < 0x7f) sb.append((char) c);
                else sb.append(String.format("\\x%02x", c));
            }
            return sb.toString();
        } catch (Exception exc) {
            return "<unreadable>";
        }
    }

    @Override
    public void run() throws Exception {
        Memory mem = currentProgram.getMemory();
        for (String spec : getScriptArgs()) {
            String[] parts = spec.split(":");
            long base = Long.decode(parts[0]);
            int len = parts.length > 1 ? Integer.decode(parts[1]) : 0x40;
            println("RANGE " + toAddr(base) + " length=" + len);
            byte[] buf = new byte[len];
            mem.getBytes(toAddr(base), buf);
            for (int off = 0; off < len; off += 16) {
                int n = Math.min(16, len - off);
                StringBuilder hex = new StringBuilder();
                StringBuilder ascii = new StringBuilder();
                for (int i = 0; i < n; i++) {
                    int c = buf[off + i] & 0xff;
                    hex.append(String.format("%02x ", c));
                    ascii.append(c >= 0x20 && c < 0x7f ? (char) c : '.');
                }
                println(String.format("%08x  %-48s %s", base + off, hex, ascii));
            }
            for (int off = 0; off + 4 <= len; off += 4) {
                long v = (buf[off] & 0xffL) | ((buf[off + 1] & 0xffL) << 8)
                        | ((buf[off + 2] & 0xffL) << 16)
                        | ((buf[off + 3] & 0xffL) << 24);
                if (plausible(v)) {
                    println(String.format("  [%08x] -> %08x  %s",
                            base + off, v, targetString(v)));
                }
            }
        }
    }
}
