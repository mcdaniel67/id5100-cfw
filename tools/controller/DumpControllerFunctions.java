// Decompile selected absolute addresses from the controller Ghidra project.

import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;

public class DumpControllerFunctions extends GhidraScript {
    @Override
    public void run() throws Exception {
        DecompInterface decompiler = new DecompInterface();
        decompiler.openProgram(currentProgram);
        for (String raw : getScriptArgs()) {
            Address address = toAddr(Long.decode(raw));
            Function fn = currentProgram.getFunctionManager()
                    .getFunctionContaining(address);
            if (fn == null) {
                println("NO_FUNCTION " + address);
                continue;
            }
            println("===== " + fn.getName() + " " + fn.getEntryPoint() +
                    " for " + address + " =====");
            DecompileResults result = decompiler.decompileFunction(
                    fn, 60, monitor);
            if (!result.decompileCompleted()) {
                println("DECOMPILE_FAILED " + result.getErrorMessage());
                continue;
            }
            println(result.getDecompiledFunction().getC());
        }
        decompiler.dispose();
    }
}
