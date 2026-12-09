// FindDispWrites.java -- lists instructions that WRITE to a memory operand with a given displacement.
// Raw instruction scan (works under -noanalysis: only needs disassembled code, which the analyzed
// projects have). Usage: -postScript FindDispWrites.java <output_path> <disp1> [disp2 ...]
// Example disp: 0xa00. Matches "[reg + 0xa00]" style operands where the memory operand is operand 0
// of a MOV/ADD/OR/AND/etc. (a destination), plus MOVSS/MOVAPS stores.
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.listing.InstructionIterator;

import java.io.FileWriter;
import java.io.PrintWriter;
import java.util.Locale;

public class FindDispWrites extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        if (args == null || args.length < 2) {
            println("Usage: FindDispWrites.java <output_path> <disp1> [disp2 ...]");
            return;
        }
        try (PrintWriter out = new PrintWriter(new FileWriter(args[0]))) {
            InstructionIterator it = currentProgram.getListing().getInstructions(true);
            while (it.hasNext() && !monitor.isCancelled()) {
                Instruction ins = it.next();
                String m = ins.getMnemonicString().toLowerCase(Locale.ROOT);
                if (!(m.startsWith("mov") || m.equals("add") || m.equals("or") || m.equals("and") || m.equals("xor")
                        || m.equals("sub") || m.equals("inc") || m.equals("dec") || m.equals("lea") && false)) continue;
                if (ins.getNumOperands() < 1) continue;
                String op0 = ins.getDefaultOperandRepresentation(0).toLowerCase(Locale.ROOT);
                if (!op0.contains("[")) continue; // destination must be memory
                for (int i = 1; i < args.length; i++) {
                    String d = args[i].toLowerCase(Locale.ROOT);
                    if (op0.contains("+ " + d + "]") || op0.contains("+" + d + "]")) {
                        Function f = getFunctionContaining(ins.getAddress());
                        out.println(args[i] + "  " + ins.getAddress() + "  " + ins + "  in "
                                + (f == null ? "?" : f.getName() + "@" + f.getEntryPoint()));
                    }
                }
            }
        }
    }
}
