// Count references TO an address range and report data types; find truly safe cave.
// args: startHex len
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.util.Iterator;

public class CheckRefs extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        long start = Long.parseLong(a[0],16);
        int len = Integer.parseInt(a[1]);
        Address s = toAddr(start), e = toAddr(start+len);
        ReferenceIterator it = currentProgram.getReferenceManager().getReferenceIterator(s);
        int refs=0;
        while (it.hasNext()) {
            Reference r = it.next();
            if (r.getToAddress().compareTo(e) >= 0) break;
            refs++;
            if (refs<=8) println("  ref from "+r.getFromAddress()+" type "+r.getReferenceType());
        }
        println(String.format("range 0x%x len %d: %d incoming refs", start, len, refs));
        Data d = currentProgram.getListing().getDataAt(s);
        if (d!=null) println("  dataType at start: "+d.getDataType().getName()+" baseDataType="+d.getBaseDataType().getName());
    }
}