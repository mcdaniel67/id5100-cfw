// Check that no analyzed instruction flows into a candidate flash range.
// Usage: -postScript CaveFlows.java <start> <end>
// Prints every flow target inside [start,end) and a summary.  Unlike a raw
// linear sweep, this only visits instructions Ghidra's analyzer accepted, so
// font/table bytes are not decoded as branches.
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Instruction;

public class CaveFlows extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length != 2) {
            println("usage: CaveFlows.java <start> <end>");
            return;
        }
        Address lo = toAddr(Long.parseUnsignedLong(args[0].replace("0x", ""), 16));
        Address hi = toAddr(Long.parseUnsignedLong(args[1].replace("0x", ""), 16));
        int instructions = 0;
        int flowEdges = 0;
        int hits = 0;
        Address max = null;
        for (Instruction insn : currentProgram.getListing().getInstructions(true)) {
            instructions++;
            Address[] flows = insn.getFlows();
            flowEdges += flows.length;
            for (Address f : flows) {
                if (f.compareTo(lo) >= 0 && f.compareTo(hi) < 0) {
                    hits++;
                    println("HIT " + insn.getAddress() + " -> " + f);
                }
                if (max == null || f.compareTo(max) > 0) {
                    max = f;
                }
            }
        }
        println("instructions=" + instructions + " flowEdges=" + flowEdges
                + " hits=" + hits + " maxFlow=" + max);
    }
}
