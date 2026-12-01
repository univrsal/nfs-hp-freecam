// Headless: decompile functions at the given addresses (args) and print C to stdout.
// Arg forms: 0xADDR  |  str:Literal (finds the Lua-binding handler registered with that name: push fn; push "name")
//@category walkaround
import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.*;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;

public class Decomp extends GhidraScript {
    private Address bindingHandler(String name) throws Exception {
        Memory mem = currentProgram.getMemory();
        byte[] pat = (name + "\0").getBytes("ASCII");
        byte[] full = new byte[pat.length + 1];
        System.arraycopy(pat, 0, full, 1, pat.length);
        Address s = mem.findBytes(currentProgram.getMinAddress(), full, null, true, monitor);
        if (s == null) return null;
        s = s.add(1);
        int v = (int) s.getOffset();
        byte[] push = {0x68, (byte) v, (byte) (v >> 8), (byte) (v >> 16), (byte) (v >> 24)};
        Address p = mem.findBytes(currentProgram.getMinAddress(), push, null, true, monitor);
        if (p == null) return null;
        int fn = mem.getInt(p.subtract(4));
        return toAddr(fn & 0xffffffffL);
    }

    @Override
    public void run() throws Exception {
        DecompInterface d = new DecompInterface();
        d.openProgram(currentProgram);
        for (String a : getScriptArgs()) {
            Address addr = a.startsWith("str:") ? bindingHandler(a.substring(4)) : toAddr(Long.decode(a));
            println("==================== " + a + " -> " + addr);
            if (addr == null) continue;
            Function f = getFunctionContaining(addr);
            if (f == null) f = createFunction(addr, null);
            if (f == null) { println("no function"); continue; }
            DecompileResults r = d.decompileFunction(f, 120, monitor);
            System.out.println("// " + a + " @ " + f.getEntryPoint());
            System.out.println(r.decompileCompleted() ? r.getDecompiledFunction().getC() : ("FAILED " + r.getErrorMessage()));
        }
    }
}
