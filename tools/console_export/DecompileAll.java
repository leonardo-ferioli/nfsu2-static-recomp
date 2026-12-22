// Decompiles every function of an analysed program to a gzip file with one JSON object per line: {"a": entry, "c": "C text"}.
//
// Arguments: <output .jsonl.gz>. Run it with -readOnly -noanalysis -process <program>. For reading and comparing (tools/console_view.py) only.
//@category NFSU2
import java.io.OutputStreamWriter;
import java.io.FileOutputStream;
import java.io.Writer;
import java.nio.charset.StandardCharsets;
import java.util.zip.GZIPOutputStream;

import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileOptions;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;

public class DecompileAll extends GhidraScript {
    @Override
    public void run() throws Exception {
        DecompInterface decompiler = new DecompInterface();
        DecompileOptions options = new DecompileOptions();
        options.setMaxWidth(140);
        decompiler.setOptions(options);
        decompiler.openProgram(currentProgram);
        int done = 0, failed = 0;
        try (Writer out = new OutputStreamWriter(new GZIPOutputStream(new FileOutputStream(getScriptArgs()[0])), StandardCharsets.UTF_8)) {
            for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
                if (f.isExternal()) continue;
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
