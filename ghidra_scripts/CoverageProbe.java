// Linear-sweep disassembly coverage probe for ISA identification.
// Disassembles from several start offsets, reports: instr count, bytes covered,
// bad-instruction count, and a "flow score" (branches/calls landing in-range).
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.listing.InstructionIterator;

public class CoverageProbe extends GhidraScript {
    @Override
    public void run() throws Exception {
        Address min = currentProgram.getMinAddress();
        Address max = currentProgram.getMaxAddress();
        long total = max.subtract(min) + 1;
        // Linear sweep: try to disassemble every aligned offset not yet code.
        int align = 2; // most 16-bit ISAs; harmless for others
        for (long off = 0; off < total; off += align) {
            Address a = min.add(off);
            if (getInstructionAt(a) != null) continue;
            if (currentProgram.getListing().getUndefinedDataAt(a) == null
                && getDataAt(a) != null) continue;
            try { disassemble(a); } catch (Exception e) {}
        }
        long instrBytes = 0; int nInstr = 0, nBad = 0, flowOk = 0, flowBad = 0;
        InstructionIterator it = currentProgram.getListing().getInstructions(true);
        while (it.hasNext()) {
            Instruction in = it.next();
            nInstr++; instrBytes += in.getLength();
            String m = in.getMnemonicString().toLowerCase();
            if (m.contains("bad") || m.contains("undef")) nBad++;
            Address[] fl = in.getFlows();
            for (Address f : fl) {
                if (f.compareTo(min) >= 0 && f.compareTo(max) <= 0) flowOk++;
                else flowBad++;
            }
        }
        println(String.format(
            "RESULT lang=%s total=%d instr=%d coverBytes=%d cover%%=%.1f bad=%d flowIn=%d flowOut=%d",
            currentProgram.getLanguageID(), total, nInstr, instrBytes,
            100.0 * instrBytes / total, nBad, flowOk, flowBad));
    }
}
