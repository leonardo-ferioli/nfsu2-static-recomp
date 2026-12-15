// Pre-script for the PlayStation 2 executable (SLES_527.25, the PAL disc's EE ELF), run by tools/ghidra_ps2/import.sh before the analysis.
//
// Ghidra loads the ELF itself (one segment at 0x100000, section headers kept, no symbols) but has no R5900 language: it is imported as
// MIPS:LE:64:64-32addr, which decodes the EE's 64-bit loads and stores (ld/sd, used in every prologue); the EE's own 128-bit and multimedia
// instructions (lq/sq, MMI) stay undecoded and are rare in game code. What this adds:
//   - $gp, fixed for the whole program at the value of .reginfo (0x5695f0), so gp-relative globals resolve instead of reading
//     `unaff_gp`;
//   - labels for the tables the console-hub details were read from (modules/console_hub/DETAILS_PS2.md).
//
// Arguments: optional <gp> (hex, with 0x); the default is SLES_527.25's.
//@category NFSU2
import java.math.BigInteger;

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.lang.Register;
import ghidra.program.model.listing.ProgramContext;
import ghidra.program.model.mem.MemoryBlock;
import ghidra.program.model.symbol.SourceType;

public class Ps2Prepare extends GhidraScript {
    private static final long GP = 0x5695f0L;

    private static final Object[][] LABELS = {
        {0x51e8c0L, "ps2_input_glyph_records"},      // 335 x 32 bytes, count at gp-0x628
        {0x518600L, "ps2_joy_event_names"},          // {id, char*} pairs
        {0x517140L, "ps2_region_table"},             // 14 x 20 bytes: name, code, PAL flag, suffix, boot ELF
        {0x567d8cL, "ps2_region_index"},             // gp-0x1864, 1 (EUROPE) on SLES_527.25
        {0x4f1290L, "ps2_player_settings"},          // + player * 0x40: +0x10 port, +0xbc configuration type, +0xc0 Steer With (1 = d-pad)
        {0x248d30L, "ps2_engage_dpad_texture"},
        {0x249148L, "ps2_engage_widget_a"},
        {0x2496f8L, "ps2_engage_widget_b"},
        {0x249380L, "ps2_engage_widget_c"},
        {0x23ab90L, "ps2_loading_controller_texture"},
        {0x2051a8L, "ps2_options_controller_texture"},
        {0x2dbbf8L, "ps2_region_is_asian"},
        {0x296450L, "ps2_platform"},                  // returns 0: the PlayStation 2 branch of the all-platform choices
        {0x2e52e8L, "ps2_input_glyph_record_for_event"},
        {0x2e53b0L, "ps2_input_glyph_for_event_name"},
        {0x28eed8L, "ps2_text_token_texture"},
        {0x2557f0L, "ps2_option_steer_with_change"},     // flips +0xc0: 1 = d-pad, 0 = left stick
        {0x255758L, "ps2_option_steer_with_draw"},
        {0x250b18L, "ps2_pause_option_steer_with_change"},
        {0x255290L, "ps2_option_control_type_change"},   // +0xbc
        {0x204fa8L, "ps2_options_controller_refresh"},
        {0x32ec70L, "ps2_lgdev_scan"},                    // Logitech wheel types at devices + 0x840, Driving Force Pro flag at + 0x8b0
    };

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        long gp = args.length > 0 ? Long.decode(args[0]) : GP;

        Register gpRegister = currentProgram.getRegister("gp");
        ProgramContext context = currentProgram.getProgramContext();
        int set = 0;
        for (MemoryBlock block : currentProgram.getMemory().getBlocks()) {
            if (!block.isExecute() || !block.isInitialized()) continue;
            context.setValue(gpRegister, block.getStart(), block.getEnd(), BigInteger.valueOf(gp));
            set++;
        }
        for (Object[] label : LABELS) {
            Address at = toAddr((Long) label[0]);
            createLabel(at, (String) label[1], true, SourceType.USER_DEFINED);
        }
        println("Ps2Prepare: gp = " + String.format("0x%x", gp) + " en " + set + " bloques ejecutables, " + LABELS.length + " etiquetas");
    }
}
