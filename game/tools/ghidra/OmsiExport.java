// Export per-function C and references for an indexed, reviewable local tree.
// @category OMSI

import java.io.*;
import java.nio.file.*;
import java.util.*;
import java.util.concurrent.*;
import java.util.concurrent.atomic.AtomicInteger;
import com.google.gson.*;
import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.*;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;

public class OmsiExport extends GhidraScript {
    private final Gson json = new GsonBuilder().disableHtmlEscaping().create();
    private final Queue<Function> queue = new ConcurrentLinkedQueue<>();
    private final AtomicInteger finished = new AtomicInteger(), failed = new AtomicInteger();
    private Path output;

    private JsonObject describe(Function f) {
        JsonObject row = new JsonObject();
        row.addProperty("name", f.getName());
        row.addProperty("address", f.getEntryPoint().toString());
        row.addProperty("size", f.getBody().getNumAddresses());
        row.addProperty("end", f.getBody().getMaxAddress().toString());
        row.addProperty("signature", f.getPrototypeString(false, true));
        if (f.isThunk() && f.getThunkedFunction(true) != null)
            row.addProperty("thunk", f.getThunkedFunction(true).getName(true));
        ReferenceManager rm = currentProgram.getReferenceManager();
        JsonArray refs = new JsonArray();
        for (Address from : rm.getReferenceSourceIterator(f.getBody(), true)) {
            for (Reference ref : rm.getReferencesFrom(from)) {
                Address to = ref.getToAddress();
                if (!to.isMemoryAddress()) continue;
                if (ref.getReferenceType().isJump() && f.getBody().contains(to)) continue;
                JsonArray edge = new JsonArray();
                edge.add(from.toString());
                edge.add(to.toString());
                edge.add(ref.getReferenceType().getName());
                refs.add(edge);
            }
        }
        row.add("references", refs);
        return row;
    }

    private void worker() throws Exception {
        DecompInterface d = new DecompInterface();
        try {
            DecompileOptions options = new DecompileOptions();
            options.grabFromProgram(currentProgram);
            options.setMaxInstructions(100000);
            options.setMaxPayloadMBytes(128);
            options.setMaxJumpTableEntries(4096);
            options.setDefaultTimeout(180);
            d.setOptions(options);
            d.toggleCCode(true);
            d.toggleSyntaxTree(false);
            if (!d.openProgram(currentProgram)) throw new IOException(d.getLastMessage());
            for (Function f; (f = queue.poll()) != null;) {
                monitor.checkCancelled();
                JsonObject row = describe(f);
                DecompileResults result = d.decompileFunction(f, 180, monitor);
                if (result.decompileCompleted() && result.getDecompiledFunction() != null) {
                    row.addProperty("code", result.getDecompiledFunction().getC());
                } else {
                    row.addProperty("error", result.getErrorMessage());
                    StringBuilder asm = new StringBuilder();
                    for (Instruction ins : currentProgram.getListing().getInstructions(f.getBody(), true))
                        asm.append(ins.getAddress()).append("  ").append(ins).append('\n');
                    row.addProperty("assembly", asm.toString());
                    failed.incrementAndGet();
                }
                String address = f.getEntryPoint().toString();
                Path bucket = output.resolve(address.substring(0,4));
                Files.createDirectories(bucket);
                Files.writeString(bucket.resolve(address+".json"), json.toJson(row));
                int n = finished.incrementAndGet();
                if (n % 500 == 0) println("OMSI: " + n + " exported, " + queue.size() + " pending");
            }
        } finally {
            d.dispose();
        }
    }

    // This pass is read-only. End the C view of an exception fragment at its
    // recorded exit instead of letting decompilation reinterpret the caller's
    // entire remaining body with no frame setup. The listing and stored
    // database retain the original jumps and fallthroughs.
    private void isolate(Function f) throws Exception {
        var body = f.getBody();
        for (Instruction ins : currentProgram.getListing().getInstructions(body, true)) {
            var next = ins.getFallThrough();
            if (next != null && !body.contains(next)) {
                if (ins.getFlowType().isCall()) ins.setFlowOverride(FlowOverride.CALL_RETURN);
                else ins.setFallThrough(null);
            } else if (ins.getFlowType().isJump() && !ins.getFlowType().isConditional()) {
                var flows = ins.getFlows();
                if (flows.length == 1 && !body.contains(flows[0]) && getFunctionAt(flows[0]) == null)
                    ins.setFlowOverride(FlowOverride.CALL_RETURN);
            }
        }
    }

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        output = Path.of(args[0]);
        Files.createDirectories(output);
        Set<String> filter = new HashSet<>(Arrays.asList(args).subList(1, args.length));
        List<Function> all = new ArrayList<>();
        for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
            Address a = f.getEntryPoint();
            if (!filter.isEmpty() && !filter.contains(a.toString())) continue;
            var block = currentProgram.getMemory().getBlock(a);
            if (block != null && (block.getName().equals(".text") || block.getName().equals(".itext")))
                all.add(f);
        }
        for (Function f : all) if (f.getName().startsWith("SEH_")) isolate(f);
        try (PrintWriter list = new PrintWriter(Files.newBufferedWriter(output.resolve("exported.txt")))) {
            for (Function f : all) list.println(f.getEntryPoint());
        }
        // Spread expensive functions across independent decompilers.
        Map<Function,Long> sizes = new IdentityHashMap<>();
        for (Function f : all) sizes.put(f, f.getBody().getNumAddresses());
        all.sort(Comparator.comparingLong((Function f) -> sizes.get(f)).reversed());
        queue.addAll(all);
        println("OMSI: decompiling " + all.size() + " functions");
        ExecutorService pool = Executors.newFixedThreadPool(3);
        try {
            List<Future<Void>> tasks = new ArrayList<>();
            for (int i=0; i<3; ++i) {
                tasks.add(pool.submit(() -> {worker(); return null;}));
            }
            for (var job : tasks) job.get();
        } finally {
            pool.shutdownNow();
            pool.awaitTermination(2, TimeUnit.MINUTES);
        }
        println("OMSI: " + finished + " exports, " + failed + " disassembly fallbacks");
    }
}
