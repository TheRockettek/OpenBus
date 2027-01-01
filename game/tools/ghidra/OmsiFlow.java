// Restore Delphi normal continuations and inline switch targets in a scratch project.
// @category OMSI
import java.io.*;
import java.nio.file.*;
import java.util.*;
import ghidra.app.script.GhidraScript;
import ghidra.app.cmd.disassemble.DisassembleCommand;
import ghidra.app.cmd.function.CreateFunctionCmd;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.pcode.JumpTable;
import ghidra.program.model.symbol.*;

public class OmsiFlow extends GhidraScript {
    @Override
    public void run() throws Exception {
        Path input = Path.of(getScriptArgs()[0]);
        if (!Files.readString(input.resolve("summary.json")).contains(currentProgram.getExecutableSHA256().toLowerCase())) {
            throw new IOException("Metadata does not match this executable");
        }
        AddressSet region = new AddressSet();
        var text = currentProgram.getMemory().getBlock(".text");
        region.addRange(text.getStart(), text.getEnd());
        Map<Address, List<Address>> edges = new LinkedHashMap<>();
        Set<Address> cleanup = new HashSet<>();
        AddressSet targets = new AddressSet();
        for (String line : Files.readAllLines(input.resolve("flows.tsv"))) {
            if (line.startsWith("source\t")) continue;
            String[] row = line.split("\t");
            Address a = toAddr(Long.parseLong(row[0], 16));
            Address b = toAddr(Long.parseLong(row[1], 16));
            if (!region.contains(a) || !region.contains(b)) throw new IOException("Bad edge");
            edges.computeIfAbsent(a, k -> new ArrayList<>()).add(b);
            if (row[2].equals("finally")) cleanup.add(a);
            targets.add(b);
        }
        DisassembleCommand dis = new DisassembleCommand(targets, region, true);
        dis.enableCodeAnalysis(false);
        dis.applyTo(currentProgram, monitor);
        int finalizers = 0, switches = 0, fixed = 0, overrides = 0;
        Set<Function> changed = new HashSet<>();
        for (var entry : edges.entrySet()) {
            monitor.checkCancelled();
            Address a = entry.getKey();
            Instruction ins = getInstructionAt(a);
            if (ins == null) continue;
            if (cleanup.contains(a)) {
                if (!ins.getMnemonicString().equalsIgnoreCase("RET")) continue;
                ins.setFlowOverride(FlowOverride.BRANCH);
                finalizers++;
            } else {
                if (!ins.getMnemonicString().equalsIgnoreCase("JMP")) continue;
                switches++;
            }
            Set<Address> existing = new HashSet<>(Arrays.asList(ins.getFlows()));
            for (Address dest : entry.getValue()) {
                if (getInstructionAt(dest) != null && !existing.contains(dest)) {
                    ins.addMnemonicReference(dest, RefType.COMPUTED_JUMP, SourceType.USER_DEFINED);
                }
            }
            Function f = getFunctionContaining(a);
            if (f != null) changed.add(f);
        }
        for (Function f : changed) {
            if (CreateFunctionCmd.fixupFunctionBody(currentProgram, f, monitor)) fixed++;
        }
        // A listing reference alone is insufficient: the C decompiler needs
        // the continuation as an explicit destination for BRANCHIND.
        if (getScriptArgs().length == 1) for (Address a : cleanup) {
            Instruction ins = getInstructionAt(a);
            Function owner = getFunctionContaining(a);
            Address next = edges.get(a).get(0);
            if (ins == null || owner == null || !owner.getBody().contains(next) ||
                    ins.getFlowOverride() != FlowOverride.BRANCH) continue;
            new JumpTable(a, new ArrayList<>(List.of(next)), true, 0).writeOverride(owner);
            overrides++;
        }
        println("OMSI: " + finalizers + " cleanup returns, " + switches +
                " switches, " + fixed + " expanded functions, " + overrides + " continuations");
    }
}
