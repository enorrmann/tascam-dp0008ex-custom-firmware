// Dump full disassembly (with raw bytes) of the functions containing the given hex addresses.
// args: 879c 8828 ...
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.listing.InstructionIterator;

public class DumpFunc extends GhidraScript {
    @Override
    public void run() throws Exception {
        for (String arg : getScriptArgs()) {
            Address a = toAddr(Long.parseLong(arg, 16));
            Function f = getFunctionContaining(a);
            if (f == null) { println("no function at " + a); continue; }
            println("==== " + f.getName() + " @ " + f.getEntryPoint() + " ====");
            InstructionIterator it = currentProgram.getListing().getInstructions(f.getBody(), true);
            while (it.hasNext()) {
                Instruction in = it.next();
                StringBuilder s = new StringBuilder();
                for (byte b : in.getBytes()) s.append(String.format("%02x", b & 0xff));
                println(String.format("%s  %-44s [%s]", in.getAddress(), in.toString(), s));
            }
        }
    }
}