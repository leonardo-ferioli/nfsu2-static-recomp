// Decompiles every function of an analysed program to a gzip file with one JSON object per line: {"a": entry, "c": "C text"}.
//
// Arguments: <output .jsonl.gz> [returns]. With `returns`, calls Ghidra took for ones that never come back (its guess is often wrong for the
// PlayStation 2, where it cuts every function that allocates memory) do come back, and only the functions this changes are written: append the
// file to the first one, tools/console_view.py keeps the last text of a function. Nothing is saved in the project. Run it with -readOnly -noanalysis -process <program>. For reading and comparing (tools/console_view.py) only.
//@category NFSU2
import java.io.OutputStreamWriter;
import java.io.FileOutputStream;
import java.io.Writer;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.zip.GZIPOutputStream;

import ghidra.app.cmd.function.CreateFunctionCmd;
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileOptions;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.FlowOverride;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.Instruction;

public class DecompileAll extends GhidraScript {
    @Override
    public void run() throws Exception {
        DecompInterface decompiler = new DecompInterface();
        DecompileOptions options = new DecompileOptions();
        options.setMaxWidth(140);
        decompiler.setOptions(options);
        decompiler.openProgram(currentProgram);
        Set<Address> only = getScriptArgs().length > 1 && getScriptArgs()[1].equals("returns") ? makeCallsReturn() : null;
        int done = 0, failed = 0;
        try (Writer out = new OutputStreamWriter(new GZIPOutputStream(new FileOutputStream(getScriptArgs()[0])), StandardCharsets.UTF_8)) {
            for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
                if (f.isExternal() || (only != null && !only.contains(f.getEntryPoint()))) continue;
                DecompileResults r = decompiler.decompileFunction(f, 15, monitor);
                if (r.getDecompiledFunction() == null) {
                    failed++;
                    continue;
                }
                out.write("{\"a\":" + f.getEntryPoint().getOffset() + ",\"c\":\"" + escape(r.getDecompiledFunction().getC()) + "\"}\n");
                if (++done % 2000 == 0) println("decompiled " + done);
            }
        } finally {
            decompiler.dispose();
        }
        println("DecompileAll: " + done + " functions, " + failed + " failed");
    }

    private Set<Address> makeCallsReturn() throws Exception {
        Set<Address> changed = new HashSet<>();
        for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
            if (!f.hasNoReturn()) continue;
            f.setNoReturn(false);
            for (Function caller : f.getCallingFunctions(monitor)) changed.add(caller.getEntryPoint());
        }
        List<Address> after = new ArrayList<>();
        for (Instruction i : currentProgram.getListing().getInstructions(true)) {
            if (i.getFlowOverride() == FlowOverride.CALL_RETURN) {
                i.setFlowOverride(FlowOverride.NONE);
                Function f = getFunctionContaining(i.getAddress());
                if (f != null) changed.add(f.getEntryPoint());
            }
            if (i.getFlowType().isCall() && i.getFallThrough() != null && getInstructionAt(i.getFallThrough()) == null) after.add(i.getFallThrough());
        }
        for (Address a : after) disassemble(a);
        for (Address a : changed) CreateFunctionCmd.fixupFunctionBody(currentProgram, getFunctionAt(a), monitor);
        println("calls return: " + after.size() + " places decoded, " + changed.size() + " functions to write");
        return changed;
    }

    private static String escape(String s) {
        StringBuilder b = new StringBuilder(s.length() + 64);
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c == '"' || c == '\\') b.append('\\').append(c);
            else if (c == '\n') b.append("\\n");
            else if (c < 0x20) b.append(String.format("\\u%04x", (int) c));
            else b.append(c);
        }
        return b.toString();
    }
}
