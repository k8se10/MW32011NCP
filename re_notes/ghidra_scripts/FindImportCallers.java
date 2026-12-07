// FindImportCallers.java -- finds the real IAT thunk for a named import
// (by library+symbol substring) and lists every real caller of it.
// Usage: -postScript FindImportCallers.java <output_path> <symbolNameSubstring>
import ghidra.app.script.GhidraScript;
import ghidra.program.model.symbol.Symbol;
import ghidra.program.model.symbol.SymbolTable;
import ghidra.program.model.symbol.Reference;
import ghidra.program.model.symbol.ReferenceIterator;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;

import java.io.FileWriter;
import java.io.PrintWriter;

public class FindImportCallers extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        if (args == null || args.length < 2) {
            println("Usage: FindImportCallers.java <output_path> <symbolNameSubstring>");
            return;
        }
        String outPath = args[0];
        String needle = args[1].toLowerCase();
        SymbolTable st = currentProgram.getSymbolTable();
        try (PrintWriter w = new PrintWriter(new FileWriter(outPath))) {
            for (Symbol sym : st.getAllSymbols(true)) {
                String name = sym.getName();
                if (name.toLowerCase().contains(needle)) {
                    Address addr = sym.getAddress();
                    w.println("================================================================");
                    w.println("Symbol: " + name + " @ " + addr + "  type=" + sym.getSymbolType());
                    ReferenceIterator it = currentProgram.getReferenceManager().getReferencesTo(addr);
                    int count = 0;
                    while (it.hasNext()) {
                        Reference ref = it.next();
                        Address fromAddr = ref.getFromAddress();
                        Function f = currentProgram.getFunctionManager().getFunctionContaining(fromAddr);
                        String fname = (f != null) ? f.getName() + " @ " + f.getEntryPoint() : "(no function)";
                        w.println("  " + fromAddr + "  [" + ref.getReferenceType() + "]  in " + fname);
                        count++;
                    }
                    w.println("  Total refs: " + count);
                }
            }
        }
        println("Wrote report to " + outPath);
    }
}
