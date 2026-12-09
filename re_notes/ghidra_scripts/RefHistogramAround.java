// RefHistogramAround.java — Ghidra headless GhidraScript.
// Estimates the extent of a large single-instance global struct (e.g. cg_t / cgs_t) by
// histogramming code references to data addresses in a window around a known member.
// Output: per-4KB-page reference count and distinct-function count, plus memory blocks.
//
// Usage: -postScript RefHistogramAround.java <out> <centerHex> <beforeHex> <afterHex>

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.mem.MemoryBlock;
import ghidra.program.model.symbol.Reference;
import ghidra.program.model.symbol.ReferenceIterator;

import java.io.PrintWriter;
import java.util.*;

public class RefHistogramAround extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        long center = Long.parseUnsignedLong(a[1], 16);
        long before = Long.parseUnsignedLong(a[2], 16);
        long after = Long.parseUnsignedLong(a[3], 16);
        long lo = center - before, hi = center + after;
        TreeMap<Long, Integer> refs = new TreeMap<>();
        TreeMap<Long, Set<Address>> funcs = new TreeMap<>();
        try (PrintWriter w = new PrintWriter(a[0])) {
            for (MemoryBlock b : currentProgram.getMemory().getBlocks())
                w.printf("block %s %s-%s size=0x%x init=%b%n", b.getName(), b.getStart(), b.getEnd(), b.getSize(), b.isInitialized());
            Address s = toAddr(lo);
            Address e = toAddr(hi);
            ghidra.program.model.address.AddressSet set = new ghidra.program.model.address.AddressSet(s, e);
            ghidra.program.model.address.AddressIterator it = currentProgram.getMemory().getAllInitializedAddressSet().intersect(set).getAddresses(true);
            // Iterating every address is slow; instead walk instructions and check operand references.
            ghidra.program.model.listing.InstructionIterator ii = currentProgram.getListing().getInstructions(true);
            while (ii.hasNext()) {
                ghidra.program.model.listing.Instruction in = ii.next();
                Reference[] rs = in.getReferencesFrom();
                for (Reference r : rs) {
                    long t = r.getToAddress().getOffset();
                    if (t >= lo && t < hi && r.getToAddress().isMemoryAddress()) {
                        long page = t & ~0xFFFL;
                        refs.merge(page, 1, Integer::sum);
                        Function f = getFunctionContaining(in.getAddress());
                        if (f != null) funcs.computeIfAbsent(page, k -> new HashSet<>()).add(f.getEntryPoint());
                    }
                }
            }
            w.printf("window %x-%x%n", lo, hi);
            for (Map.Entry<Long, Integer> en : refs.entrySet())
                w.printf("%x refs=%d funcs=%d%n", en.getKey(), en.getValue(), funcs.get(en.getKey()).size());
        }
    }
}
