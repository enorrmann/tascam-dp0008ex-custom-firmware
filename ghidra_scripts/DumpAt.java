// Dump linear disassembly of the first N instructions and around a byte pattern.
// args: hexPattern (e.g. 3abb3a5a3ab10000)
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Instruction;

public class DumpAt extends GhidraScript {
    @Override
    public void run() throws Exception {
        String pat = getScriptArgs().length>0?getScriptArgs()[0]:"3abb3a5a3ab10000";
        byte[] needle = new byte[pat.length()/2];
        for (int i=0;i<needle.length;i++) needle[i]=(byte)Integer.parseInt(pat.substring(2*i,2*i+2),16);
        Address min=currentProgram.getMinAddress();
        println("LANG "+currentProgram.getLanguageID());
        // dump first 24 instrs from start
        Address a=min; println("--- from start ---");
        for(int i=0;i<24 && a!=null;i++){ disassemble(a); Instruction in=getInstructionAt(a);
            if(in==null){println(String.format("%s  <nodecode> %02x",a,getByte(a)&0xff));a=a.add(1);continue;}
            println(String.format("%s  %-28s [%s]",a,in.toString(),hx(in)) ); a=a.add(in.getLength()); }
        // find pattern, dump 10 instrs starting there
        Address f=currentProgram.getMemory().findBytes(min,needle,null,true,monitor);
        println("--- at epilogue pattern "+pat+" @ "+f+" ---");
        a=f; for(int i=0;i<10 && a!=null;i++){ disassemble(a); Instruction in=getInstructionAt(a);
            if(in==null){println(String.format("%s  <nodecode> %02x",a,getByte(a)&0xff));a=a.add(1);continue;}
            println(String.format("%s  %-28s [%s]",a,in.toString(),hx(in)) ); a=a.add(in.getLength()); }
    }
    String hx(Instruction in) throws Exception { StringBuilder s=new StringBuilder();
        for(byte b: in.getBytes()) s.append(String.format("%02x",b&0xff)); return s.toString(); }
}
