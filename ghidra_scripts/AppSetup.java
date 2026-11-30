// Ghidra pre-script for the recovered DP-008/EX main application (RAM 0x2000).
// Creates the SDRAM/DSP address spaces and seeds every `link a6,#imm` (4E56)
// prologue in the app as an entry point so auto-analysis recovers the functions.
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.mem.MemoryBlock;

public class AppSetup extends GhidraScript {
    @Override
    public void run() throws Exception {
        Memory mem = currentProgram.getMemory();
        Address appBase = toAddr(0x2000L);
        MemoryBlock app = mem.getBlock(appBase);
        long appEnd = app.getEnd().getOffset() + 1;
        long hiStart = (appEnd + 0xFFF) & ~0xFFFL;
        // SDRAM around the imported app: [0,0x2000) and [appEnd aligned, 0x800000)
        if (mem.getBlock(toAddr(0L)) == null) {
            MemoryBlock b = mem.createUninitializedBlock("SDRAM_LOW", toAddr(0L), 0x2000L, false);
            b.setRead(true); b.setWrite(true); b.setExecute(true);
        }
        if (hiStart < 0x800000L && mem.getBlock(toAddr(hiStart)) == null) {
            MemoryBlock b = mem.createUninitializedBlock("SDRAM_HIGH", toAddr(hiStart), 0x800000L - hiStart, false);
            b.setRead(true); b.setWrite(true); b.setExecute(true);
        }
        // Audio DSP RAM at 0xA0000000
        if (mem.getBlock(toAddr(0xA0000000L)) == null) {
            MemoryBlock b = mem.createUninitializedBlock("DSP_RAM", toAddr(0xA0000000L), 0x00040000L, false);
            b.setRead(true); b.setWrite(true); b.setExecute(true);
        }
        // MBAR peripherals
        if (mem.getBlock(toAddr(0x10000000L)) == null) {
            MemoryBlock b = mem.createUninitializedBlock("MBAR1", toAddr(0x10000000L), 0x00100000L, false);
            b.setRead(true); b.setWrite(true); b.setVolatile(true);
        }
        if (mem.getBlock(toAddr(0x80000000L)) == null) {
            MemoryBlock b = mem.createUninitializedBlock("MBAR2", toAddr(0x80000000L), 0x00100000L, false);
            b.setRead(true); b.setWrite(true); b.setVolatile(true);
        }
        // Seed function prologues: scan the imported app block for 4E56 (link a6).
        long size = app.getSize();
        byte[] buf = new byte[(int) size];
        app.getBytes(appBase, buf);
        int seeded = 0;
        for (int i = 0; i + 1 < buf.length; i += 2) {
            if (buf[i] == (byte) 0x4E && buf[i + 1] == (byte) 0x56) {
                Address a = appBase.add(i);
                addEntryPoint(a);
                seeded++;
            }
        }
        println("AppSetup: seeded " + seeded + " link-a6 prologues at base 0x2000");
    }
}