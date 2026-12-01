// Headless: list functions containing memory *stores* to [reg+disp] for ALL given displacements.
// Args: disp1 disp2 ... (hex). Prints function entry and the matching instructions.
//@category walkaround
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import ghidra.program.model.scalar.Scalar;
import ghidra.program.model.lang.Register;
import java.util.*;

public class FindStores extends GhidraScript {
    @Override
    public void run() throws Exception {
        List<Long> disps = new ArrayList<>();
        for (String a : getScriptArgs()) disps.add(Long.decode(a));
        Listing listing = currentProgram.getListing();
        FunctionIterator it = listing.getFunctions(true);
        int found = 0;
        while (it.hasNext() && !monitor.isCancelled()) {
            Function f = it.next();
            Map<String, Map<Long, List<String>>> byReg = new HashMap<>();
            for (Instruction ins : listing.getInstructions(f.getBody(), true)) {
                if (ins.getNumOperands() < 2) continue;
                String m = ins.getMnemonicString().toUpperCase();
                if (!(m.startsWith("MOV") || m.startsWith("FST"))) continue;
                Object[] op0 = ins.getOpObjects(0);
                // destination must be a memory operand: has a register and a scalar, and op type has ADDRESS/DYNAMIC
                int t = ins.getOperandType(0);
                if ((t & ghidra.program.model.lang.OperandType.DYNAMIC) == 0) continue;
                String reg = null; Long disp = null; int nregs = 0;
                for (Object o : op0) {
                    if (o instanceof Register) { reg = ((Register) o).getName(); nregs++; }
                    if (o instanceof Scalar) disp = ((Scalar) o).getUnsignedValue();
                }
                if (reg == null || nregs != 1 || disp == null || reg.equals("ESP") || reg.equals("EBP")) continue;
                if (disps.contains(disp))
                    byReg.computeIfAbsent(reg, k -> new HashMap<>()).computeIfAbsent(disp, k -> new ArrayList<>()).add(ins.getAddress() + "  " + ins);
            }
            for (Map.Entry<String, Map<Long, List<String>>> e : byReg.entrySet()) {
                if (e.getValue().size() != disps.size()) continue;
                found++;
                System.out.println("FUNC " + f.getEntryPoint() + " " + f.getName() + " reg=" + e.getKey() + " size=" + f.getBody().getNumAddresses());
                for (Long d : disps) for (String s : e.getValue().get(d)) System.out.println("    " + s);
            }
        }
        System.out.println("TOTAL " + found);
    }
}
