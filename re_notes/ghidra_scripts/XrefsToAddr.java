// XrefsToAddr.java -- dumps every reference (code+data) TO a given address,
// plus the containing function name for each, and where relevant a short
// disassembly/decompile snippet around the reference.
// Usage: -postScript XrefsToAddr.java <output_path> <addr1> [addr2 ...]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.Reference;
import ghidra.program.model.symbol.ReferenceIterator;
import ghidra.program.model.listing.Instruction;

import java.io.FileWriter;
import java.io.PrintWriter;

public class XrefsToAddr extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        if (args == null || args.length < 2) {
            println("Usage: XrefsToAddr.java <output_path> <addr1> [addr2 ...]");
            return;
        }
        String outPath = args[0];
        try (PrintWriter w = new PrintWriter(new FileWriter(outPath))) {
            for (int i = 1; i < args.length; i++) {
                Address addr = currentProgram.getAddressFactory().getDefaultAddressSpace().getAddress(args[i]);
                w.println("================================================================");
                w.println("XREFs to " + addr);
                w.println("----------------------------------------------------------------");
                ReferenceIterator it = currentProgram.getReferenceManager().getReferencesTo(addr);
                int count = 0;
                while (it.hasNext()) {
                    Reference ref = it.next();
                    Address fromAddr = ref.getFromAddress();
                    Function f = currentProgram.getFunctionManager().getFunctionContaining(fromAddr);
                    String fname = (f != null) ? f.getName() + " @ " + f.getEntryPoint() : "(no function)";
                    Instruction ins = currentProgram.getListing().getInstructionAt(fromAddr);
                    String insStr = (ins != null) ? ins.toString() : "(data ref)";
                    w.println(fromAddr + "  [" + ref.getReferenceType() + "]  in " + fname + "  :  " + insStr);
                    count++;
                }
                w.println("Total: " + count);
                w.println();
            }
        }
        println("Wrote report to " + outPath);
    }
}
