// Test disassembling with Ghidra's ColdFire disassembler
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.listing.InstructionIterator;

public class TestDisasm extends GhidraScript {
    @Override
    public void run() throws Exception {
        Address[] testAddresses = {
            toAddr(0xFF6000C0L),
            toAddr(0xFF601030L),
            toAddr(0xFF603030L),
            toAddr(0xFF604000L)
        };

        for (Address addr : testAddresses) {
            println("--- Testing disassembly at " + addr + " ---");
            disassemble(addr);
            InstructionIterator iter = currentProgram.getListing().getInstructions(addr, true);
            int count = 0;
            while (iter.hasNext() && count < 20) {
                Instruction inst = iter.next();
                println("  " + inst.getAddress() + ":  " + inst);
                count++;
            }
        }
    }
}
