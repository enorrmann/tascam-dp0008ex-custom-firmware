// Full disassembly script for TASCAM DP-008EX firmware in Ghidra
import ghidra.app.cmd.disassemble.DisassembleCommand;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.address.AddressSet;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionIterator;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.listing.InstructionIterator;
import ghidra.program.model.listing.Listing;
import java.io.File;
import java.io.FileWriter;
import java.io.PrintWriter;

public class FullDisasm extends GhidraScript {
    @Override
    public void run() throws Exception {
        Listing listing = currentProgram.getListing();
        println("=== Starting Full ColdFire Disassembly ===");

        // Disassemble the known code regions
        long[][] ranges = {
            { 0xFF600060L, 0xFF6000FAL },  // Block 1 bootstrap
            { 0xFF601020L, 0xFF602174L },  // Block 2 hardware init
            { 0xFF603030L, 0xFF6597C8L }   // Block 3 main application
        };

        for (long[] r : ranges) {
            Address start = toAddr(r[0]);
            Address end = toAddr(r[1]);
            println("Disassembling range: " + start + " to " + end);
            AddressSet set = new AddressSet(start, end);
            DisassembleCommand cmd = new DisassembleCommand(start, set, true);
            cmd.applyTo(currentProgram, monitor);
        }

        // Export disassembly report
        File outFile = new File("/home/emilio/Documents/01_sintes/tascam/ghidra_disassembly_report.txt");
        PrintWriter pw = new PrintWriter(new FileWriter(outFile));

        pw.println("================================================================================");
        pw.println(" GHIDRA CODFIRE V2 DISASSEMBLY REPORT: TASCAM DP-008EX (DP008E22.101)");
        pw.println(" CPU: Freescale / NXP ColdFire SCF5249 / MCF5250 (V2 Core)");
        pw.println(" Memory Base: 0xFF600000 (Flash NOR MX29LV800CBTC, 1MB)");
        pw.println(" SDRAM: 0x00000000 - 0x007FFFFF (8MB ESMT M12L64164A)");
        pw.println("================================================================================\n");

        // Count instructions
        InstructionIterator allInsts = listing.getInstructions(toAddr(0xFF600000L), true);
        int instCount = 0;
        while (allInsts.hasNext()) {
            allInsts.next();
            instCount++;
        }
        pw.println("Total Disassembled Instructions: " + instCount + "\n");

        // 1. Block 1 Bootstrap (0xFF600060 - 0xFF6000FA)
        pw.println("--------------------------------------------------------------------------------");
        pw.println(" 1. BOOTSTRAP STUBS (0xFF600060 - 0xFF6000FA)");
        pw.println("--------------------------------------------------------------------------------");
        InstructionIterator iter1 = listing.getInstructions(new AddressSet(toAddr(0xFF600060L), toAddr(0xFF6000FAL)), true);
        while (iter1.hasNext()) {
            Instruction inst = iter1.next();
            pw.printf("  0x%08X:  %-28s  %s\n",
                inst.getAddress().getOffset(),
                inst.toString(),
                inst.getMnemonicString());
        }

        // 2. Block 2 Early Init (First 60 instructions from 0xFF601020)
        pw.println("\n--------------------------------------------------------------------------------");
        pw.println(" 2. HARDWARE INIT & PLL/SDRAM SETUP (0xFF601020 onwards)");
        pw.println("--------------------------------------------------------------------------------");
        InstructionIterator iter2 = listing.getInstructions(new AddressSet(toAddr(0xFF601020L), toAddr(0xFF6011A0L)), true);
        int c2 = 0;
        while (iter2.hasNext() && c2 < 60) {
            Instruction inst = iter2.next();
            pw.printf("  0x%08X:  %-28s  %s\n",
                inst.getAddress().getOffset(),
                inst.toString(),
                inst.getMnemonicString());
            c2++;
        }

        // 3. Block 3 Main Application Entry (0xFF603030 onwards)
        pw.println("\n--------------------------------------------------------------------------------");
        pw.println(" 3. MAIN APPLICATION FIRMWARE (0xFF603030 onwards)");
        pw.println("--------------------------------------------------------------------------------");
        InstructionIterator iter3 = listing.getInstructions(new AddressSet(toAddr(0xFF603030L), toAddr(0xFF603200L)), true);
        int c3 = 0;
        while (iter3.hasNext() && c3 < 60) {
            Instruction inst = iter3.next();
            pw.printf("  0x%08X:  %-28s  %s\n",
                inst.getAddress().getOffset(),
                inst.toString(),
                inst.getMnemonicString());
            c3++;
        }

        pw.close();
        println("Disassembly report written to: " + outFile.getAbsolutePath());
    }
}
