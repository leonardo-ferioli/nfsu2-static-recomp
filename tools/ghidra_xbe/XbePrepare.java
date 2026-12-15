// Pre-script for an Xbox executable imported as a flat image (tools/xbe_image.py): gives Ghidra's analysis somewhere to start.
//
// A raw binary has no entry points, so the auto-analysis would find almost nothing. This marks the XBE's own entry point, seeds a function at
// every classic prologue (push ebp; mov ebp, esp) in the code range, and turns on the aggressive instruction finder for the rest.
//
// Arguments: <entry> <code start> <code end>, as tools/xbe_image.py prints them (hex, with 0x).
//@category NFSU2
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.mem.Memory;

public class XbePrepare extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 3) {
            printerr("XbePrepare: hace falta <entrada> <inicio de codigo> <fin de codigo>");
            return;
        }
        long entry = Long.decode(args[0]);
        long start = Long.decode(args[1]);
        long end = Long.decode(args[2]);

        setAnalysisOption(currentProgram, "Aggressive Instruction Finder", "true");

        Address entryAddress = toAddr(entry);
        addEntryPoint(entryAddress);
        disassemble(entryAddress);
        createFunction(entryAddress, "xbe_entry");

        Memory memory = currentProgram.getMemory();
        byte[] code = new byte[(int) (end - start)];
        memory.getBytes(toAddr(start), code);
        int seeded = 0;
        for (int i = 0; i + 3 <= code.length; i++) {
            // 55 8B EC: push ebp; mov ebp, esp, at a 16-byte boundary or after padding (int3 / nop / ret), so a match in the middle of an
            // instruction is unlikely to be taken for a function.
            if ((code[i] & 0xff) != 0x55 || (code[i + 1] & 0xff) != 0x8b || (code[i + 2] & 0xff) != 0xec) continue;
            boolean aligned = ((start + i) & 0xf) == 0;
            int before = i > 0 ? code[i - 1] & 0xff : 0xcc;
            if (!aligned && before != 0xcc && before != 0x90 && before != 0xc3) continue;
            Address at = toAddr(start + i);
            if (getFunctionAt(at) != null) continue;
            disassemble(at);
            createFunction(at, null);
            seeded++;
        }
        println("XbePrepare: entrada " + entryAddress + ", " + seeded + " funciones sembradas por prologo");
    }
}
