// Ghidra pre-script for TASCAM DP-008 / DP-008EX plaintext flash image.
// Flash base 0xFFE00000 (from the unscrambled vector table). Creates SDRAM/MBAR
// blocks, labels the ColdFire vector table, and seeds the reset handler.
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.mem.MemoryBlock;

public class TascamSetup extends GhidraScript {
    static final long FLASH_BASE = 0xFFE00000L;

    @Override
    public void run() throws Exception {
        Memory mem = currentProgram.getMemory();
        println("=== TASCAM DP-008/EX Setup (base 0xFFE00000) ===");

        // SDRAM 8 MB (M12L64164A = 64 Mbit). SSP ~0x004109C0 lives here.
        Address ram = toAddr(0x00000000L);
        if (mem.getBlock(ram) == null) {
            MemoryBlock b = mem.createUninitializedBlock("SDRAM", ram, 0x00800000L, false);
            b.setRead(true); b.setWrite(true); b.setExecute(true); b.setVolatile(false);
            println("Created SDRAM 0x00000000 - 0x007FFFFF (8 MB)");
        }
        // MBAR1 internal peripherals
        Address m1 = toAddr(0x10000000L);
        if (mem.getBlock(m1) == null) {
            MemoryBlock b = mem.createUninitializedBlock("MBAR1_Peripherals", m1, 0x00100000L, false);
            b.setRead(true); b.setWrite(true); b.setExecute(false); b.setVolatile(true);
        }
        // MBAR2 audio/DSP peripherals
        Address m2 = toAddr(0x80000000L);
        if (mem.getBlock(m2) == null) {
            MemoryBlock b = mem.createUninitializedBlock("MBAR2_AudioDSP", m2, 0x00100000L, false);
            b.setRead(true); b.setWrite(true); b.setExecute(false); b.setVolatile(true);
        }

        String[] names = {
            "Initial_SSP", "Reset_Vector", "Access_Error_Vector", "Address_Error_Vector",
            "Illegal_Instruction_Vector", "Divide_By_Zero_Vector", "CHK_Vector", "TRAPV_Vector",
            "Privilege_Violation_Vector", "Trace_Vector", "Line_A_Vector", "Line_F_Vector",
            "Reserved_Debug_Vector", "Reserved_13_Vector", "Format_Error_Vector", "Uninitialized_Int_Vector"
        };
        for (int i = 0; i < names.length; i++) {
            Address a = toAddr(FLASH_BASE + i * 4L);
            createLabel(a, names[i], true);
            try { createDWord(a); } catch (Exception e) { }
        }

        // Reset handler = vector[1], read from the image (not hardcoded).
        long reset = mem.getInt(toAddr(FLASH_BASE + 4)) & 0xFFFFFFFFL;
        Address rh = toAddr(reset);
        createLabel(rh, "Reset_Handler", true);
        addEntryPoint(rh);
        disassemble(rh);
        println("Reset_Handler at " + rh);
        println("=== Setup complete ===");
    }
}