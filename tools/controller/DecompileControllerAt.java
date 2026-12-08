// Decompile controller functions at absolute addresses, creating them when
// Ghidra's analysis missed an entry point (several GPS routines are reached
// only through jump tables and have no function at their prologue).
//
// Use with the persistent project; pass -readOnly when you only want to read
// and do not want the newly created functions saved:
//
//   analyzeHeadless work/ghidra/controller id5100-controller \
//     -process F_app.bin -noanalysis -readOnly \
//     -scriptPath tools/controller \
//     -postScript DecompileControllerAt.java 0x080833e4 0x08032ce0
//
// Without -readOnly the created functions are saved to the project, which
// makes later DumpControllerXrefs runs report them normally.

import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;

public class DecompileControllerAt extends GhidraScript {
    @Override
    public void run() throws Exception {
        DecompInterface decompiler = new DecompInterface();
        decompiler.openProgram(currentProgram);
        for (String raw : getScriptArgs()) {
            Address address = toAddr(Long.decode(raw));
            Function fn = currentProgram.getFunctionManager().getFunctionAt(address);
            if (fn == null) {
                try {
                    disassemble(address);
                    fn = createFunction(address, null);
                    println("CREATED " + address + " -> " +
                            (fn == null ? "null" : fn.getName()));
                } catch (Exception exc) {
                    println("CREATE_FAILED " + address + " " + exc);
                    continue;
                }
            }
            if (fn == null) {
                println("NO_FUNCTION " + address);
                continue;
            }
            println("===== " + fn.getName() + " " + fn.getEntryPoint() + " =====");
            DecompileResults result = decompiler.decompileFunction(fn, 90, monitor);
            if (!result.decompileCompleted()) {
                println("DECOMPILE_FAILED " + result.getErrorMessage());
                continue;
            }
            println(result.getDecompiledFunction().getC());
        }
        decompiler.dispose();
    }
}
