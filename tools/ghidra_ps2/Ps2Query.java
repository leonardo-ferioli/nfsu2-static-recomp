// Post-script: answers questions about the analysed PlayStation 2 executable (SLES_527.25, imported by tools/ghidra_ps2/import.sh) and writes
// the answers to a text file. The same queries as tools/ghidra_xbe/XbeQuery.java; only the fallback that makes a missing function differs (MIPS).
//
// Arguments: <output file> then any number of queries:
//   f:<address>          decompile the function that contains the address (creating one at the nearest prologue before it if Ghidra has none)
//   r:<from>-<to>        list every reference into that range of addresses, with the function each comes from
//   d:<address>:<count>  dump <count> dwords from that address, with the label or string each points to
// Addresses are hex with 0x. Run it on an already analysed project with -process <name> -noanalysis, which takes seconds.
//@category NFSU2
import java.io.PrintWriter;

import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.data.StringDataInstance;
import ghidra.program.model.listing.Data;
import ghidra.program.model.listing.Function;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.symbol.Reference;
import ghidra.program.model.symbol.ReferenceIterator;
import ghidra.program.model.symbol.Symbol;

public class Ps2Query extends GhidraScript {
    private PrintWriter out;
    private DecompInterface decompiler;

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 2) {
            printerr("Ps2Query: hace falta <fichero de salida> y al menos una consulta");
            return;
        }
        out = new PrintWriter(args[0], "UTF-8");
        decompiler = new DecompInterface();
        decompiler.openProgram(currentProgram);
        try {
            for (int i = 1; i < args.length; i++) {
                String query = args[i];
                out.println("==================== " + query);
                if (query.startsWith("f:")) decompile(Long.decode(query.substring(2)));
                else if (query.startsWith("r:")) references(query.substring(2));
                else if (query.startsWith("d:")) dump(query.substring(2));
                else out.println("consulta desconocida");
                out.println();
            }
        } finally {
            decompiler.dispose();
            out.close();
        }
    }

    private Function functionFor(long value) throws Exception {
        Address at = toAddr(value);
        Function f = getFunctionContaining(at);
        if (f != null) return f;
        // No function yet: walk back, at most 64 KiB, to the nearest `addiu sp, sp, -N` (0x27BDxxxx with a negative immediate), the
        // EE compiler's prologue, and make a function there.
        Memory memory = currentProgram.getMemory();
        for (long p = value & ~3L; p > value - 0x10000; p -= 4) {
            Address q = toAddr(p);
            int w = memory.getInt(q);
            if ((w >>> 16) == 0x27bd && (w & 0x8000) != 0) {
                disassemble(q);
                f = createFunction(q, null);
                if (f != null && f.getBody().contains(at)) return f;
                break;
            }
        }
        return null;
    }

    private void decompile(long value) throws Exception {
        Function f = functionFor(value);
        if (f == null) {
            out.println("ninguna funcion contiene " + toAddr(value));
            return;
        }
        out.println("funcion " + f.getName() + " @ " + f.getEntryPoint() + " (contiene " + toAddr(value) + ")");
        out.print("llamada desde:");
        for (Function caller : f.getCallingFunctions(monitor)) out.print(" " + caller.getName() + "@" + caller.getEntryPoint());
        out.println();
        out.print("llama a:");
        for (Function callee : f.getCalledFunctions(monitor)) out.print(" " + callee.getName() + "@" + callee.getEntryPoint());
        out.println();
        DecompileResults result = decompiler.decompileFunction(f, 120, monitor);
        if (result.decompileCompleted()) out.println(result.getDecompiledFunction().getC());
        else out.println("el descompilador no termino: " + result.getErrorMessage());
    }

    private void references(String range) throws Exception {
        String[] ends = range.split("-");
        long from = Long.decode(ends[0]);
        long to = ends.length > 1 ? Long.decode(ends[1]) : from;
        int count = 0;
        for (long a = from; a <= to; a++) {
            ReferenceIterator it = currentProgram.getReferenceManager().getReferencesTo(toAddr(a));
            while (it.hasNext()) {
                Reference ref = it.next();
                Function f = getFunctionContaining(ref.getFromAddress());
                out.println(toAddr(a) + " <- " + ref.getFromAddress() + " (" + ref.getReferenceType() + ")"
                        + (f != null ? " en " + f.getName() + "@" + f.getEntryPoint() : ""));
                count++;
            }
        }
        out.println(count + " referencias");
    }

    private void dump(String spec) throws Exception {
        String[] parts = spec.split(":");
        long at = Long.decode(parts[0]);
        int count = parts.length > 1 ? Integer.decode(parts[1]) : 16;
        Memory memory = currentProgram.getMemory();
        for (int i = 0; i < count; i++) {
            Address a = toAddr(at + 4L * i);
            int value = memory.getInt(a);
            StringBuilder line = new StringBuilder(a + ": " + String.format("%08x", value));
            Address target = toAddr(value & 0xffffffffL);
            if (memory.contains(target)) {
                Symbol s = getSymbolAt(target);
                if (s != null) line.append("  ").append(s.getName());
                Data d = getDataAt(target);
                if (d != null && d.hasStringValue()) line.append("  \"").append(StringDataInstance.getStringDataInstance(d).getStringValue()).append('"');
            }
            out.println(line);
        }
    }
}
