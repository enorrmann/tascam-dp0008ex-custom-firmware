// Ghidra post-script for TASCAM DP-008EX firmware
// Extracts disassembly of key functions, statistics, and discovered symbols
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionIterator;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.listing.InstructionIterator;
import ghidra.program.model.listing.Listing;
import java.io.File;
import java.io.FileWriter;
import java.io.PrintWriter;

public class TascamExport extends GhidraScript {
    @Override
    public void run() throws Exception {
        Listing listing = currentProgram.getListing();
        File outFile = new File("/home/emilio/Documents/01_sintes/tascam/ghidra_disassembly_report.txt");
        PrintWriter pw = new PrintWriter(new FileWriter(outFile));

        pw.println("================================================================================");
        pw.println(" GHIDRA DISASSEMBLY REPORT: TASCAM DP-008EX FIRMWARE (ColdFire V2)");
        pw.println(" Program: " + currentProgram.getName());
        pw.println(" Language: " + currentProgram.getLanguageID());
        pw.println(" Compiler: " + currentProgram.getCompilerSpec().getCompilerSpecID());
        pw.println("================================================================================\n");

        // 1. Function summary
        FunctionIterator funcIter = listing.getFunctions(true);
        int funcCount = 0;
        long totalCodeBytes = 0;
        while (funcIter.hasNext()) {
            Function f = funcIter.next();
            funcCount++;
            totalCodeBytes += f.getBody().getNumAddresses();
        }
        pw.println("Total Functions Found: " + funcCount);
        pw.println("Total Code Addresses Covered: " + totalCodeBytes + " bytes\n");

        // 2. Dump Disassembly of the Reset Handler and Early Boot
        pw.println("--------------------------------------------------------------------------------");
        pw.println(" RESET HANDLER & EARLY BOOTSTRAP DISASSEMBLY (0xFF600030 onwards)");
        pw.println("--------------------------------------------------------------------------------");

        Address startAddr = toAddr(0xFF600030L);
        Address endAddr = toAddr(0xFF600200L);
        InstructionIterator instIter = listing.getInstructions(startAddr, true);

        int count = 0;
        while (instIter.hasNext() && count < 100) {
            Instruction inst = instIter.next();
            if (inst.getAddress().compareTo(endAddr) > 0) {
                break;
            }
            String label = getSymbolAt(inst.getAddress()) != null ? getSymbolAt(inst.getAddress()).getName() : "";
            if (!label.isEmpty()) {
                pw.println("\n<" + label + ">:");
            }
            pw.printf("  0x%08X:  %-24s  %-8s %s\n",
                inst.getAddress().getOffset(),
                inst.toString(),
                inst.getMnemonicString(),
                inst.getDefaultOperandRepresentation(0) != null ? inst.getDefaultOperandRepresentation(0) : "");
            count++;
        }

        // 3. List Top 40 Functions discovered
        pw.println("\n--------------------------------------------------------------------------------");
        pw.println(" FIRST 40 FUNCTIONS IDENTIFIED BY AUTO-ANALYSIS");
        pw.println("--------------------------------------------------------------------------------");
        funcIter = listing.getFunctions(true);
        int listCount = 0;
        while (funcIter.hasNext() && listCount < 40) {
            Function f = funcIter.next();
            pw.printf("  0x%08X - 0x%08X  (%5d B)  %s\n",
                f.getEntryPoint().getOffset(),
                f.getBody().getMaxAddress().getOffset(),
                f.getBody().getNumAddresses(),
                f.getName());
            listCount++;
        }

        pw.close();
        println("Report generated at: " + outFile.getAbsolutePath());
    }
}
