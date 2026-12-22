// Headless Ghidra script: writes any analysed program in the format tools/generate_fast.py reads (the one of tools/RawExport.java for the PC
// executable): instructions.jsonl.gz (address, length, text, raw P-code), manifest.json and memory_<address>.bin.
//
// Arguments: <output folder> <sections.json> [seed=<file with one hex address per line>] [switches=0]
//   sections.json is a list of {"name", "start", "size", "code"}: the program's real sections. The Xbox image is imported as one flat block
//   (tools/xbe_image.py), so Ghidra's own block list does not say where the code is.
// Runs with -readOnly -noanalysis: what it disassembles in addition (jump table destinations, seeds) stays in memory.
//@category NFSU2
import com.google.gson.*;
import ghidra.app.cmd.disassemble.DisassembleCommand;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.lang.Register;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;
import ghidra.program.model.pcode.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;
import java.util.regex.*;
import java.util.zip.GZIPOutputStream;

public class ConsoleExport extends GhidraScript {
    private static final Gson JSON = new Gson();
    private final List<long[]> code = new ArrayList<>();
    private AddressSpace space;

    private static JsonArray node(Varnode v) {
        if (v == null) return null;
        JsonArray a = new JsonArray();
        a.add(v.getAddress().getAddressSpace().getName());
        a.add(Long.toUnsignedString(v.getOffset(), 16));
        a.add(v.getSize());
        return a;
    }

    private boolean isCode(long a) {
        for (long[] r : code) if (a >= r[0] && a < r[1]) return true;
        return false;
    }

    private boolean decode(long a) {
        Address at = space.getAddress(a);
        if (currentProgram.getListing().getInstructionAt(at) != null) return true;
        if (currentProgram.getListing().getInstructionContaining(at) != null) return false;
        CodeUnit unit = currentProgram.getListing().getCodeUnitContaining(at);
        if (unit instanceof Data && ((Data) unit).isDefined()) currentProgram.getListing().clearCodeUnits(unit.getMinAddress(), unit.getMaxAddress(), false);
        DisassembleCommand command = new DisassembleCommand(at, null, true);
        command.enableCodeAnalysis(false);
        command.applyTo(currentProgram, monitor);
        return currentProgram.getListing().getInstructionAt(at) != null;
    }

    /** Destinations of x86 "JMP [table + reg*4]" until nothing new appears. A table ends at the first word that is not a code address, or at
        the start of another table. */
    private JsonArray recoverSwitches() throws Exception {
        Pattern pattern = Pattern.compile("\\*0x4 \\+ (0x[0-9a-fA-F]+)");
        Map<Long, TreeSet<Long>> tables = new TreeMap<>();
        Memory memory = currentProgram.getMemory();
        for (int pass = 0; pass < 32; pass++) {
            Map<Long, Long> jumps = new TreeMap<>();
            for (Instruction ins : currentProgram.getListing().getInstructions(true)) {
                if (!ins.getMnemonicString().equals("JMP")) continue;
                Matcher m = pattern.matcher(ins.toString());
                if (m.find()) jumps.putIfAbsent(Long.decode(m.group(1)), ins.getAddress().getOffset());
            }
            int before = tables.values().stream().mapToInt(Set::size).sum();
            for (long table : jumps.keySet()) {
                TreeSet<Long> out = tables.computeIfAbsent(table, k -> new TreeSet<>());
                for (int i = 0; i < 1024; i++) {
                    long at = table + i * 4L;
                    if (i > 0 && jumps.containsKey(at)) break;
                    long word;
                    try { word = Integer.toUnsignedLong(memory.getInt(space.getAddress(at))); } catch (MemoryAccessException e) { break; }
                    if (!isCode(word)) break;
                    if (!decode(word)) { if (i == 0) continue; break; }
                    out.add(word);
                }
            }
            int after = tables.values().stream().mapToInt(Set::size).sum();
            println("Switch pass " + pass + ": tables=" + tables.size() + " destinations=" + after);
            if (after == before) break;
        }
        JsonArray result = new JsonArray();
        for (Map.Entry<Long, TreeSet<Long>> e : tables.entrySet()) {
            JsonObject o = new JsonObject();
            o.addProperty("base", "0x" + Long.toHexString(e.getKey()));
            JsonArray d = new JsonArray();
            for (long v : e.getValue()) d.add(Long.toHexString(v));
            o.add("destinations", d);
            result.add(o);
        }
        return result;
    }

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        Path out = Path.of(args[0]);
        Files.createDirectories(out);
        space = currentProgram.getAddressFactory().getDefaultAddressSpace();
        boolean switches = true;
        List<Long> seeds = new ArrayList<>();
        JsonArray sections = JsonParser.parseString(Files.readString(Path.of(args[1]))).getAsJsonArray();
        for (int i = 2; i < args.length; i++) {
            if (args[i].startsWith("seed=")) for (String line : Files.readAllLines(Path.of(args[i].substring(5)))) { if (!line.isBlank()) seeds.add(Long.decode(line.trim())); }
            if (args[i].equals("switches=0")) switches = false;
        }
        for (JsonElement e : sections) {
            JsonObject s = e.getAsJsonObject();
            long start = s.get("start").getAsLong();
            if (s.get("code").getAsBoolean()) code.add(new long[] {start, start + s.get("size").getAsLong()});
        }
        int accepted = 0;
        for (long a : seeds) if (isCode(a) && decode(a)) accepted++;
        println("Seeds decoded: " + accepted + " of " + seeds.size());
        JsonObject manifest = new JsonObject();
        manifest.addProperty("seeds", seeds.size());
        manifest.addProperty("seeds_decoded", accepted);
        JsonArray tables = switches ? recoverSwitches() : new JsonArray();
        Files.writeString(out.resolve("static_jump_tables.json"), JSON.toJson(tables));

        manifest.addProperty("program", currentProgram.getName());
        manifest.addProperty("input_sha256", String.valueOf(currentProgram.getExecutableSHA256()));
        manifest.addProperty("language", currentProgram.getLanguageID().toString());
        manifest.addProperty("image_base", currentProgram.getImageBase().getOffset());
        JsonArray registers = new JsonArray();
        for (Register r : currentProgram.getLanguage().getRegisters()) {
            if (!r.getAddress().isRegisterAddress()) continue;
            JsonObject o = new JsonObject();
            o.addProperty("name", r.getName());
            o.addProperty("offset", r.getAddress().getOffset());
            o.addProperty("size", r.getMinimumByteSize());
            registers.add(o);
        }
        manifest.add("registers", registers);
        JsonObject userops = new JsonObject();
        for (int i = 0; i < currentProgram.getLanguage().getNumberOfUserDefinedOpNames(); i++)
            userops.addProperty(Integer.toString(i), currentProgram.getLanguage().getUserDefinedOpName(i));
        manifest.add("userops", userops);

        JsonArray blocks = new JsonArray();
        for (JsonElement e : sections) {
            JsonObject s = e.getAsJsonObject();
            long start = s.get("start").getAsLong();
            byte[] data = new byte[s.get("size").getAsInt()];
            int got = currentProgram.getMemory().getBytes(space.getAddress(start), data);
            String file = "memory_" + Long.toHexString(start) + ".bin";
            Files.write(out.resolve(file), data);
            JsonObject o = new JsonObject();
            o.addProperty("name", s.get("name").getAsString());
            o.addProperty("start", start);
            o.addProperty("size", data.length);
            o.addProperty("execute", s.get("code").getAsBoolean());
            o.addProperty("initialized", got > 0);
            o.addProperty("file", file);
            blocks.add(o);
        }
        manifest.add("memory", blocks);

        JsonArray functions = new JsonArray();
        for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
            JsonObject o = new JsonObject();
            o.addProperty("entry", f.getEntryPoint().getOffset());
            o.addProperty("name", f.getName());
            o.addProperty("size", f.getBody().getNumAddresses());
            o.addProperty("external", f.isExternal());
            JsonArray ranges = new JsonArray();
            for (AddressRange r : f.getBody().getAddressRanges()) {
                JsonArray a = new JsonArray();
                a.add(r.getMinAddress().getOffset());
                a.add(r.getMaxAddress().getOffset());
                ranges.add(a);
            }
            o.add("ranges", ranges);
            functions.add(o);
        }
        manifest.add("functions", functions);

        Map<String, Long> hist = new TreeMap<>(), userhist = new TreeMap<>(), mnemonics = new TreeMap<>();
        long count = 0, bytes = 0, ops = 0, outside = 0;
        JsonArray errors = new JsonArray();
        try (BufferedWriter w = new BufferedWriter(new OutputStreamWriter(new GZIPOutputStream(
                Files.newOutputStream(out.resolve("instructions.jsonl.gz")), 1 << 20), StandardCharsets.UTF_8), 1 << 20)) {
            for (Instruction ins : currentProgram.getListing().getInstructions(true)) {
                long at = ins.getAddress().getOffset();
                if (!isCode(at)) { outside++; continue; }
                JsonObject o = new JsonObject();
                o.addProperty("a", at);
                o.addProperty("n", ins.getLength());
                o.addProperty("asm", ins.toString());
                if (ins.getDelaySlotDepth() > 0) o.addProperty("d", ins.getDelaySlotDepth());
                if (ins.isInDelaySlot()) o.addProperty("s", 1);
                mnemonics.merge(ins.getMnemonicString(), 1L, Long::sum);
                JsonArray pc = new JsonArray();
                try {
                    for (PcodeOp op : ins.getPcode()) {
                        JsonArray a = new JsonArray();
                        a.add(op.getMnemonic());
                        a.add(node(op.getOutput()));
                        for (Varnode v : op.getInputs()) a.add(node(v));
                        pc.add(a);
                        hist.merge(op.getMnemonic(), 1L, Long::sum);
                        ops++;
                        if (op.getOpcode() == PcodeOp.CALLOTHER)
                            userhist.merge(currentProgram.getLanguage().getUserDefinedOpName((int) op.getInput(0).getOffset()), 1L, Long::sum);
                    }
                } catch (Exception e) {
                    JsonObject er = new JsonObject();
                    er.addProperty("a", at);
                    er.addProperty("error", e.toString());
                    errors.add(er);
                    o.addProperty("error", e.toString());
                }
                o.add("p", pc);
                w.write(JSON.toJson(o));
                w.newLine();
                count++;
                bytes += ins.getLength();
            }
        }
        manifest.addProperty("instruction_count", count);
        manifest.addProperty("instruction_bytes", bytes);
        manifest.addProperty("instructions_outside_code", outside);
        manifest.addProperty("pcode_count", ops);
        manifest.add("opcodes", JSON.toJsonTree(hist));
        manifest.add("userop_counts", JSON.toJsonTree(userhist));
        manifest.add("mnemonics", JSON.toJsonTree(mnemonics));
        manifest.add("export_errors", errors);
        Files.writeString(out.resolve("manifest.json"), new GsonBuilder().setPrettyPrinting().create().toJson(manifest));
        println("DONE functions=" + functions.size() + " instructions=" + count + " bytes=" + bytes + " outside=" + outside + " ops=" + ops + " errors=" + errors.size());
    }
}
