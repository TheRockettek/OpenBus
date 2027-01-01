// Run only on an independent analysis copy, before auto-analysis.
// @category OMSI

import java.io.*;
import java.nio.file.*;
import java.util.*;
import ghidra.app.script.GhidraScript;
import ghidra.app.cmd.disassemble.DisassembleCommand;
import ghidra.app.cmd.function.CreateFunctionCmd;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.SourceType;

public class OmsiSeeds extends GhidraScript {
    @Override
    public void run() throws Exception {
        Path input = Path.of(getScriptArgs()[0]);
        String sha = currentProgram.getExecutableSHA256();
        if (sha == null || !Files.readString(input.resolve("summary.json")).contains(sha.toLowerCase())) {
            throw new IOException("Metadata does not match the open executable");
        }
        Map<Address, String[]> seeds = new LinkedHashMap<>();
        Map<String, Integer> counts = new HashMap<>();
        for (String line : Files.readAllLines(input.resolve("seeds.tsv"))) {
            if (line.startsWith("address\t")) continue;
            String[] fields = line.split("\t", -1);
            Address a = toAddr(Long.parseLong(fields[0],16));
            seeds.put(a, fields);
            counts.merge(fields[1], 1, Integer::sum);
        }
        AddressSet region = new AddressSet();
        for (String section : new String[]{".text", ".itext"}) {
            var block = currentProgram.getMemory().getBlock(section);
            region.addRange(block.getStart(), block.getEnd());
        }
        // Process validated entries first. Keep the speculative EBP frame
        // pass separate, and never split an existing function on a heuristic.
        for (boolean guess : new boolean[]{false, true}) {
            AddressSet todo = new AddressSet();
            for (var entry : seeds.entrySet()) {
                Address a = entry.getKey();
                if (guess != entry.getValue()[2].equals("prologue")) continue;
                if (region.contains(a) && getFunctionContaining(a) == null) todo.add(a);
            }
            println("OMSI: " + todo.getNumAddresses() + " candidate starts; heuristic=" + guess);
            DisassembleCommand dis = new DisassembleCommand(todo, region, true);
            dis.enableCodeAnalysis(false);
            dis.applyTo(currentProgram, monitor);
            AddressSet viable = new AddressSet();
            for (Address a : todo.getAddresses(true)) {
                if (getInstructionAt(a) != null && getFunctionContaining(a) == null) viable.add(a);
            }
            new CreateFunctionCmd(viable).applyTo(currentProgram, monitor);
        }
        int named = 0, missing = 0;
        try (PrintWriter out = new PrintWriter(Files.newBufferedWriter(input.resolve("unresolved.tsv")))) {
            out.println("address\tname\tsource\tconflict");
            for (var entry : seeds.entrySet()) {
                monitor.checkCancelled();
                Address a = entry.getKey();
                String[] fields = entry.getValue();
                Function f = getFunctionAt(a);
                if (f == null) {
                    out.println(String.join("\t", fields) + "\t" + currentProgram.getListing().getCodeUnitContaining(a));
                    missing++;
                } else if (!fields[1].isBlank()) {
                    String name = fields[1];
                    if (counts.get(name) > 1) name += "_" + a;
                    f.setName(name, SourceType.USER_DEFINED);
                    named++;
                }
            }
        }
        println("OMSI: named " + named + " functions, " + missing + " missing seeds");
    }
}
