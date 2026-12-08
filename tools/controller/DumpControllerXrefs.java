// Dump references to selected absolute addresses from a raw controller image.
// Run with analyzeHeadless ... -process F_app.bin -noanalysis
//   -postScript DumpControllerXrefs.java 0x08071594 ...

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.Reference;
import ghidra.program.model.symbol.ReferenceIterator;

public class DumpControllerXrefs extends GhidraScript {
    @Override
    public void run() throws Exception {
        for (String raw : getScriptArgs()) {
            Address target = toAddr(Long.decode(raw));
            println("TARGET " + target);
            ReferenceIterator refs = currentProgram.getReferenceManager()
                    .getReferencesTo(target);
            if (!refs.hasNext()) {
                println("  no references");
                continue;
            }
            while (refs.hasNext()) {
                Reference ref = refs.next();
                Address from = ref.getFromAddress();
                Function fn = currentProgram.getFunctionManager()
                        .getFunctionContaining(from);
                println("  " + from + " " + ref.getReferenceType() + " " +
                        (fn == null ? "<no-function>" :
                         fn.getName() + "@" + fn.getEntryPoint()));
            }
        }
    }
}
