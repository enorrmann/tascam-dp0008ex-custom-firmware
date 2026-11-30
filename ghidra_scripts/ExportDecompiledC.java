// Decompiles every function in the program and writes the C pseudocode to a single file.
// Usage: analyzeHeadless ... -postScript ExportDecompiledC.java <outfile>
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionIterator;
import java.io.File;
import java.io.PrintWriter;

public class ExportDecompiledC extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        File outFile = new File(args.length > 0 ? args[0] : "decompiled.c");
        DecompInterface ifc = new DecompInterface();
        ifc.openProgram(currentProgram);
        PrintWriter pw = new PrintWriter(outFile, "UTF-8");
        pw.println("/* Decompiled from " + currentProgram.getName() + " (" + currentProgram.getLanguageID() + ") */");
        pw.println();
        int ok = 0, failed = 0;
        FunctionIterator it = currentProgram.getFunctionManager().getFunctions(true);
        while (it.hasNext() && !monitor.isCancelled()) {
            Function f = it.next();
            DecompileResults res = ifc.decompileFunction(f, 60, monitor);
            if (res != null && res.decompileCompleted() && res.getDecompiledFunction() != null) {
                pw.println("/* ---- " + f.getEntryPoint() + " ---- */");
                pw.println(res.getDecompiledFunction().getC());
                ok++;
            } else {
                pw.println("/* ---- " + f.getEntryPoint() + " FAILED: " + f.getName() + " ---- */");
                failed++;
            }
        }
        pw.close();
        ifc.dispose();
        println("Decompiled OK: " + ok + ", failed: " + failed + " -> " + outFile.getAbsolutePath());
    }
}
