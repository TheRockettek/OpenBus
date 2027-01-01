// Pair each decompiled method with the actual instructions in its Ghidra body.
// @category OMSI
import java.io.*;
import java.nio.file.*;
import java.util.HexFormat;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;

public class OmsiListing extends GhidraScript {
    @Override
    public void run() throws Exception {
        Path directory = Path.of(getScriptArgs()[0]);
        Files.createDirectories(directory);
        int functions = 0, instructions = 0;
        long bytes = 0;
        HexFormat hex = HexFormat.ofDelimiter(" ");
        for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
            monitor.checkCancelled();
            var entry = f.getEntryPoint();
            var block = currentProgram.getMemory().getBlock(entry);
            if (block == null || !(block.getName().equals(".text") || block.getName().equals(".itext"))) continue;
            String address = entry.toString();
            Path folder = directory.resolve(address.substring(0, 4));
            Files.createDirectories(folder);
            StringBuilder listing = new StringBuilder();
            for (Instruction ins : currentProgram.getListing().getInstructions(f.getBody(), true)) {
                byte[] data = ins.getBytes();
                String code = hex.formatHex(data);
                listing.append(ins.getAddress()).append("  ").append(code)
                       .append(" ".repeat(Math.max(2, 26 - code.length()))).append(ins).append('\n');
                instructions++;
                bytes += data.length;
            }
            Files.writeString(folder.resolve(address + ".asm"), listing);
            functions++;
        }
        println("OMSI: " + functions + " assembly listings, " + instructions + " instructions, " + bytes + " bytes");
    }
}
