// Pre-analysis script for the raw DP-008EX flash image (base 0xFF600000).
// Reads the 16-entry exception vector table at the image base and registers
// every valid in-image target as an entry point, so auto-analysis can disassemble.
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.mem.MemoryAccessException;

public class SeedEntryPoints extends GhidraScript {
    @Override
    public void run() throws Exception {
        // Flash base (not getMinAddress(): TascamSetup adds SDRAM at 0x0)
        Address base = toAddr(0xFFE00000L);
        for (int i = 1; i < 16; i++) { // vector 0 = initial SSP, not code
            Address vec = base.add(i * 4L);
            long target = currentProgram.getMemory().getInt(vec) & 0xFFFFFFFFL;
            Address t = toAddr(target);
            if (target == 0 || !currentProgram.getMemory().contains(t)) {
                println("vector " + i + " -> " + Long.toHexString(target) + " (not in image, skipped)");
                continue;
            }
            addEntryPoint(t);
            createLabel(t, "vec" + i + "_handler", true);
            println("vector " + i + " -> " + t + " (entry point added)");
        }
    }
}
