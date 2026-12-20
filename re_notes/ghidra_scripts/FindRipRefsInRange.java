// FindRipRefsInRange.java -- raw-byte-scans executable blocks for any instruction with a RIP-relative
// disp32 operand (modrm mod=00 rm=101) whose target falls in [lo, hi). Reports the instruction address,
// its enclosing function and the target. Works without analysis.
// Usage: -postScript FindRipRefsInRange.java <output_path> <lo> <hi>
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.mem.MemoryBlock;
import java.io.PrintWriter;

public class FindRipRefsInRange extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        long lo = Long.parseUnsignedLong(a[1].replace("0x", ""), 16), hi = Long.parseUnsignedLong(a[2].replace("0x", ""), 16);
        try (PrintWriter w = new PrintWriter(a[0])) {
            for (MemoryBlock b : currentProgram.getMemory().getBlocks()) {
                if (!b.isExecute() || !b.isInitialized()) continue;
                byte[] buf = new byte[(int) b.getSize()];
                b.getBytes(b.getStart(), buf);
                long base = b.getStart().getOffset();
                for (int i = 0; i + 6 <= buf.length; i++) {
                    int modrm = buf[i] & 0xFF;
                    if ((modrm & 0xC7) != 0x05) continue;
                    int disp = (buf[i + 1] & 0xFF) | ((buf[i + 2] & 0xFF) << 8) | ((buf[i + 3] & 0xFF) << 16) | ((buf[i + 4] & 0xFF) << 24);
                    // try instruction ends 4..6 bytes after the disp (no immediate, imm8, imm32 not covered beyond 4)
                    for (int tail = 0; tail <= 4; tail += (tail == 0 ? 1 : 3)) {
                        long end = base + i + 5 + tail;
                        long t = end + disp;
                        if (t >= lo && t < hi) {
                            Address at = toAddr(base + i);
                            Instruction ins = getInstructionContaining(at);
                            Function f = getFunctionContaining(at);
                            w.println(String.format("%x -> %x  ins=%s  fn=%s", base + i, t, ins == null ? "?" : ins.getAddress() + " " + ins, f == null ? "-" : f.getName()));
                        }
                    }
                }
            }
        }
    }
}
