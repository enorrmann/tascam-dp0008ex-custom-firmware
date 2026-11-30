// Report whether a RAM range is undefined (safe code cave) and dump entry bytes of a function.
// args: caveStartHex caveLen funcHex
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.*;

public class CheckRegion extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        long start = Long.parseLong(a[0],16);
        int len = Integer.parseInt(a[1]);
        Listing lst = currentProgram.getListing();
        int code=0, data=0, undef=0;
        Address addr = toAddr(start);
        for (int i=0;i<len;) {
            Instruction in = lst.getInstructionAt(addr);
            Data d = lst.getDataAt(addr);
            if (in!=null){code++; i+=in.getLength(); addr=addr.add(in.getLength());}
            else if (d!=null){data++; i+=d.getLength(); addr=addr.add(d.getLength());}
            else {undef++; i++; addr=addr.add(1);}
        }
        println(String.format("range 0x%x len %d: code=%d data=%d undefined=%d", start, len, code, data, undef));
        if (a.length>2) {
            Address fa = toAddr(Long.parseLong(a[2],16));
            Function f = lst.getFunctionAt(fa);
            println("func at "+fa+": "+(f==null?"none":f.getName()));
        }
    }
}