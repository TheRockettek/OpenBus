// Recover Delphi handlers outside the ordinary call graph on the analysis copy.
// @category OMSI
import java.io.*;
import java.nio.file.*;
import java.util.*;
import ghidra.app.script.GhidraScript;
import ghidra.app.cmd.disassemble.DisassembleCommand;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;

public class OmsiHandlers extends GhidraScript {
    private final SourceType source = SourceType.USER_DEFINED;
    private final Set<Address> starts = new HashSet<>();

    private Address va(String text) {
        return toAddr(Long.parseLong(text,16));
    }
    private String owner(Address site) {
        Function f = getFunctionContaining(site);
        return f == null ? "" : f.getEntryPoint().toString();
    }
    private AddressSet walk(Address entry, AddressSet allowed) throws Exception {
        // A handler may branch back into an ordinary function, a sibling
        // handler, or a shared tail. Keep those destinations in their owners.
        AddressSet body = new AddressSet();
        Deque<Address> queue = new ArrayDeque<>();
        queue.add(entry);
        while (!queue.isEmpty()) {
            monitor.checkCancelled();
            Address a = queue.removeFirst();
            if (!allowed.contains(a) || body.contains(a) || (!entry.equals(a) && starts.contains(a)))
                continue;
            Instruction ins = getInstructionAt(a);
            if (ins == null || !allowed.contains(a, ins.getMaxAddress())) continue;
            body.add(a, ins.getMaxAddress());
            if (ins.getFallThrough() != null) queue.add(ins.getFallThrough());
            if (ins.getFlowType().isJump()) {
                for (Address b : ins.getFlows()) if (b.isMemoryAddress()) queue.add(b);
            }
        }
        return body;
    }

    @Override
    public void run() throws Exception {
        Path input = Path.of(getScriptArgs()[0]);
        if (!Files.readString(input.resolve("summary.json")).contains(currentProgram.getExecutableSHA256().toLowerCase()))
            throw new IOException("Mismatched metadata");
        List<String[]> rows = new ArrayList<>();
        Map<Address,String> names = new TreeMap<>();
        var text = currentProgram.getMemory().getBlock(".text");
        AddressSet available = new AddressSet(text.getStart(), text.getEnd());
        FunctionManager manager = currentProgram.getFunctionManager();
        for (Function f : manager.getFunctions(true)) available.delete(f.getBody());
        AddressSet todo = new AddressSet();
        for (String line : Files.readAllLines(input.resolve("registrations.tsv"))) {
            if (line.startsWith("site\t")) continue;
            String[] fields = line.split("\t", -1);
            rows.add(fields);
            Address dest = va(fields[7]);
            String name = "SEH_" + fields[3] + (fields[5].isEmpty() ? "" : "_"+fields[5]) + "_" + dest;
            if (available.contains(dest)) {
                starts.add(dest);
                names.put(dest,name.replaceAll("[^A-Za-z0-9_]", "_"));
                todo.add(dest);
            }
        }
        // These two short branches in Delphi's string concatenation helper
        // lead to non-contiguous shared jump sequences in the RTL.
        if (!rows.isEmpty()) {
            todo.add(toAddr(0x4097fa));
            todo.add(toAddr(0x409801));
        }
        if (!todo.isEmpty()) {
            var dis = new DisassembleCommand(todo, available, true);
            dis.enableCodeAnalysis(false);
            dis.applyTo(currentProgram, monitor);
        }
        if (!rows.isEmpty()) {
            Function concat = getFunctionAt(toAddr(0x409788));
            AddressSet body = new AddressSet(concat.getBody());
            for (int pos : new int[]{0x4097fa, 0x409801}) {
                Address a = toAddr(pos);
                AddressSet tail = walk(a, available);
                if (tail.getNumAddresses() == 7) {
                    body.add(tail);
                    available.delete(tail);
                } else if (!body.contains(a)) {
                    throw new IOException("Unverified string concatenation tail " + a);
                }
            }
            concat.setBody(body);
        }
        int created = 0, bytes = 0, unresolved = 0;
        for (var item : names.entrySet()) {
            Address entry = item.getKey();
            AddressSet body = walk(entry, available);
            if (body.isEmpty()) {
                println("OMSI: skipped handler " + entry + " / " + currentProgram.getListing().getCodeUnitContaining(entry));
                continue;
            }
            Function f = manager.createFunction(item.getValue(),entry,body,source);
            f.setComment("Delphi exception fragment. Locals belong to the interrupted parent frame.");
            created++;
            bytes += body.getNumAddresses();
            available.delete(body);
        }
        try (PrintWriter edges = new PrintWriter(Files.newBufferedWriter(input.resolve("handler-edges.tsv")))) {
            edges.println("handler\tsite\ttarget\tkind\towner");
            for (Address entry : names.keySet()) {
                Function handler = getFunctionAt(entry);
                if (handler == null) continue;
                AddressSetView body = handler.getBody();
                for (Instruction ins : currentProgram.getListing().getInstructions(body, true)) {
                    Address next = ins.getFallThrough();
                    if (next != null && !body.contains(next)) {
                        edges.println(entry+"\t"+ins.getAddress()+"\t"+next+"\tfallthrough\t"+owner(next));
                    }
                    for (Address to : ins.getFlows()) {
                        if (!to.isMemoryAddress() || body.contains(to)) continue;
                        String kind = ins.getFlowType().isCall() ? "call" :
                            ins.getFlowType().isConditional() ? "conditional" : "jump";
                        edges.println(entry+"\t"+ins.getAddress()+"\t"+to+"\t"+kind+"\t"+owner(to));
                    }
                }
            }
        }
        var refs = currentProgram.getReferenceManager();
        try (PrintWriter report = new PrintWriter(Files.newBufferedWriter(input.resolve("handlers.tsv")))) {
            report.println("parent\tsite\tstub\tdispatch\tkind\tclass_header\tclass\treference\tentry\towner");
            for (String[] row : rows) {
                Address site = va(row[0]), stub = va(row[1]), dest = va(row[7]);
                String parent = owner(site), target = owner(dest);
                if (parent.isEmpty() || target.isEmpty()) unresolved++;
                report.println(parent + "\t" + String.join("\t",row) + "\t" + target);
                createLabel(stub,"SEH_stub_" + stub,true,source);
                if (getInstructionAt(site) != null && getInstructionAt(dest) != null) {
                    refs.addMemoryReference(va(row[6]),dest,RefType.DATA,source,-1);
                    refs.addMemoryReference(site,dest,RefType.DATA,source,-1);
                }
            }
        }
        println("OMSI: " + created + " exception fragments, " + bytes + " additional handler bytes, " +
                unresolved + " unresolved handler references");
    }
}
