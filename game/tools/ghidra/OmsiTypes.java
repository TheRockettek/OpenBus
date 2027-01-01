// Transfer RTTI types and explicit Delphi storage to a local analysis project.
// @category OMSI
import java.io.*;
import java.nio.file.*;
import java.util.*;
import com.google.gson.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.data.*;
import ghidra.program.model.lang.Register;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.SourceType;
import ghidra.program.model.symbol.RefType;

public class OmsiTypes extends GhidraScript {
    private final Map<Integer, DataType> types = new HashMap<>();
    private final Map<Integer, Structure> structs = new HashMap<>();
    private final Set<String> names = new HashSet<>();
    private DataTypeManager dtm;
    private JsonObject info, classes;
    private final CategoryPath path = new CategoryPath("/OMSI");
    private static final SourceType SOURCE = SourceType.USER_DEFINED;
    private int members = 0;
    private int inherited = 0;

    private static String clean(String name) {
        return name.replaceAll("[^a-zA-Z0-9_]+", "_");
    }

    private static String str(JsonObject obj, String key) {
        return obj.get(key).getAsString();
    }

    private static int num(JsonObject obj, String key) {
        return obj.get(key).getAsInt();
    }

    private DataType ptr(DataType dt) {
        return new PointerDataType(dt, 4, dtm);
    }

    private DataType lookup(int n) {
        if (types.containsKey(n)) return types.get(n);
        JsonObject t = info.getAsJsonObject(Integer.toString(n));
        if (t == null) return Undefined4DataType.dataType;
        String kind = str(t, "kind");
        int size = t.has("size") ? num(t, "size") : 0;
        // Break cycles in recursive pointer declarations.
        types.put(n, Undefined4DataType.dataType);
        DataType dt;
        switch (kind) {
            case "float": dt = AbstractFloatDataType.getFloatDataType(size, dtm); break;
            case "set":
                if (size == 0) { dt = Undefined1DataType.dataType; break; }
                dt = AbstractIntegerDataType.getUnsignedDataType(size, dtm);
                break;
            case "integer":
            case "int64":
            case "char":
            case "wchar":
            case "enumeration":
                if (str(t, "name").equals("Boolean")) dt = BooleanDataType.dataType;
                else dt = t.has("signed") && t.get("signed").getAsBoolean()
                        ? AbstractIntegerDataType.getSignedDataType(size, dtm)
                        : AbstractIntegerDataType.getUnsignedDataType(size, dtm);
                break;
            case "ansistring": dt = ptr(CharDataType.dataType); break;
            case "unicode":
            case "widestring": dt = ptr(WideChar16DataType.dataType); break;
            case "pointer":
                dt = ptr(num(t, "target") == 0 ? VoidDataType.dataType : lookup(num(t, "target")));
                break;
            case "interface":
            case "procedure":
            case "classref": dt = ptr(VoidDataType.dataType); break;
            case "dynarray": {
                DataType element = num(t, "target") == 0 ? null : lookup(num(t, "target"));
                dt = ptr(element != null && element.getLength() == num(t, "stride")
                         ? element : VoidDataType.dataType);
                break;
            }
            case "array":
                DataType element = lookup(num(t, "target"));
                int count = num(t, "count");
                if (count > 0 && element.getLength() * count == size) {
                    dt = new ArrayDataType(element, count, element.getLength(), dtm);
                    break;
                }
                // Unknown element type: retain the true byte size.
            default: dt = size > 0 ? Undefined.getUndefinedDataType(size) : Undefined1DataType.dataType;
        }
        if (dt == null) dt = Undefined4DataType.dataType;
        types.put(n, dt);
        return dt;
    }

    private String unique(JsonObject obj, int id) {
        String name = clean(str(obj, "name"));
        if (!names.add(name)) name += "_" + Integer.toHexString(id);
        return name;
    }

    private DataType abiType(String name) throws IOException {
        if (name.endsWith("*")) return ptr(abiType(name.substring(0, name.length()-1)));
        return switch (name) {
            case "void" -> VoidDataType.dataType;
            case "char" -> CharDataType.dataType;
            case "utf16" -> WideChar16DataType.dataType;
            case "int" -> IntegerDataType.dataType;
            case "uint" -> UnsignedIntegerDataType.dataType;
            case "float" -> AbstractFloatDataType.getFloatDataType(4, dtm);
            default -> {
                DataType type = dtm.getDataType(path, name);
                if (type == null) throw new IOException("Unknown platform type " + name);
                yield type;
            }
        };
    }

    private Structure reserve(String name, int size) throws IOException {
        Structure s = (Structure)dtm.getDataType(path, name);
        if (s == null) s = (Structure)dtm.addDataType(new StructureDataType(path, name, size, dtm),
                                                       DataTypeConflictHandler.KEEP_HANDLER);
        if (s.getLength() != size) throw new IOException("Wrong platform type size for " + name);
        return s;
    }

    // The Delphi descriptors list how many additional slots each derived interface
    // declares. The checked table contains the complete, inherited vtable in ABI order.
    private void platform(Path input) throws Exception {
        Map<String, Structure> tables = new LinkedHashMap<>();
        for (String line : Files.readAllLines(input.resolve("interfaces.tsv"))) {
            if (line.startsWith("rtti\t")) continue;
            String[] row = line.split("\t");
            int slots = Integer.parseInt(row[7]);
            if (slots == 0) continue;
            String name = row[2];
            Structure object = reserve(name, 4);
            Structure table = reserve(name+"Vtbl", slots*4);
            tables.put(name, table);
            object.replaceAtOffset(0, ptr(table), 4, "lpVtbl", null);
            types.put(Integer.parseInt(row[0],16), ptr(object));
        }
        Map<String, String[]> imports = new TreeMap<>();
        int slots = 0;
        for (String line : Files.readAllLines(input.resolve("win32-abi.tsv"))) {
            if (line.startsWith("owner\t")) continue;
            String[] row = line.split("\t", -1);
            if (row[1].equals("-")) {
                imports.put(row[0]+"!"+row[2], row);
                continue;
            }
            var definition = new FunctionDefinitionDataType(new CategoryPath(path, "COM", row[0]), row[2], dtm);
            definition.setCallingConvention(row[3]);
            definition.setReturnType(abiType(row[4]));
            List<ParameterDefinition> parameters = new ArrayList<>();
            for (String arg : row[5].split(",")) {
                String[] spec = arg.split(":");
                parameters.add(new ParameterDefinitionImpl(spec[0],abiType(spec[1]),null));
            }
            definition.setArguments(parameters.toArray(new ParameterDefinition[0]));
            DataType method = dtm.addDataType(definition, DataTypeConflictHandler.REPLACE_HANDLER);
            tables.get(row[0]).replaceAtOffset(Integer.decode(row[1]), ptr(method), 4, row[2], null);
            slots++;
        }
        Set<String> found = new HashSet<>();
        int entries = 0;
        for (Function f : currentProgram.getFunctionManager().getExternalFunctions()) {
            String key = f.getParentNamespace().getName().toLowerCase(Locale.ROOT)+"!"+f.getName();
            String[] row = imports.get(key);
            if (row == null) continue;
            List<Parameter> parameters = new ArrayList<>();
            if (!row[5].isEmpty()) for (String arg : row[5].split(",")) {
                String[] spec = arg.split(":");
                DataType type = abiType(spec[1]);
                if (type.getLength() != 4) throw new IOException("Unexpected platform parameter size");
                parameters.add(new ParameterImpl(spec[0], type, 4 + 4*parameters.size(), currentProgram));
            }
            DataType result = abiType(row[4]);
            VariableStorage storage = row[4].equals("void") ? VariableStorage.VOID_STORAGE :
                new VariableStorage(currentProgram, currentProgram.getRegister(row[4].equals("float") ? "ST0" : "EAX"));
            f.updateFunction(row[3], new ReturnParameterImpl(result,storage,currentProgram), parameters,
                             Function.FunctionUpdateType.CUSTOM_STORAGE, true, SOURCE);
            f.setStackPurgeSize(row[3].equals("__stdcall") ? 4*parameters.size() : 0);
            found.add(key);
            entries++;
        }
        if (found.size() != imports.size()) {
            imports.keySet().removeAll(found);
            throw new IOException("Platform imports missing " + imports.keySet());
        }
        println("OMSI: " + found.size() + " supplemental platform signatures, " + entries +
                " external entries, " + tables.size() + " DirectX interfaces, " + slots + " vtable slots");
        if (tables.containsKey("IDirect3DDevice9")) {
            if (currentProgram.getMemory().getInt(toAddr(0x858824)) != 0x8627d0)
                throw new IOException("Unexpected Direct3D device reference");
            platformVar(0x8627d0, "ActiveDevice", "IDirect3DDevice9*");
            platformVar(0x858824, "ActiveDeviceRef", "IDirect3DDevice9**");
            platformVar(0x862ee0, "MainD3D", "IDirect3D9*");
            platformVar(0x862f88, "MainDevice", "IDirect3DDevice9*");
            platformVar(0x862eec, "Presentation", "TD3DPresent_Parameters");
        }
    }

    private void platformVar(int va, String name, String type) throws Exception {
        var a = toAddr(va);
        createLabel(a, "OMSI_" + name, true, SOURCE);
        DataType dt = abiType(type);
        var data = currentProgram.getListing().getDefinedDataContaining(a);
        if (data != null) {
            if (!data.getAddress().equals(a) || data.getLength() != dt.getLength())
                throw new IOException("Unexpected data at " + a);
            removeDataAt(a);
        }
        createData(a, dt);
    }

    private void createTypes() throws Exception {
        for (var entry : info.entrySet()) {
            int id = Integer.parseInt(entry.getKey());
            JsonObject t = entry.getValue().getAsJsonObject();
            String kind = str(t, "kind");
            if (kind.equals("class") || kind.equals("record")) {
                boolean clazz = kind.equals("class");
                JsonObject desc = clazz ? classes.getAsJsonObject("" + (num(t, "vmt")-88)) : t;
                String name = unique(t, id);
                if (num(desc, "size") == 0) continue;
                Structure s = (Structure)dtm.getDataType(path, name);
                if (s == null) {
                    var fresh = new StructureDataType(path, name, num(desc,"size"), dtm);
                    s = (Structure)dtm.addDataType(fresh, DataTypeConflictHandler.KEEP_HANDLER);
                }
                structs.put(id, s);
                types.put(id, clazz ? ptr(s) : s);
            } else if (kind.equals("enumeration") && t.has("values") &&
                       !str(t,"name").equals("Boolean")) {
                EnumDataType en = new EnumDataType(path, unique(t, id), num(t, "size"), dtm);
                for (var value : t.getAsJsonObject("values").entrySet()) {
                    String key = clean(value.getValue().getAsString());
                    if (!key.isBlank() && !en.contains(key))
                        en.add(key, Long.parseLong(value.getKey()));
                }
                types.put(id, dtm.addDataType(en, DataTypeConflictHandler.KEEP_HANDLER));
            }
        }
        platform(Path.of(getScriptArgs()[0]));
        for (var entry : structs.entrySet()) {
            monitor.checkCancelled();
            JsonObject t = info.getAsJsonObject(entry.getKey().toString());
            Structure s = entry.getValue();
            boolean clazz = str(t, "kind").equals("class");
            Set<String> seen = new HashSet<>();
            if (!clazz) {
                fill(s, t, seen, false);
                continue;
            }
            // Delphi descendants reuse the tail padding of the parent.
            // Flatten each ancestor's verified members at their original
            // instance offsets. The most-derived spelling wins on shadowing.
            s.replaceAtOffset(0, ptr(VoidDataType.dataType), 4, "vmt", null);
            int id = num(t,"vmt") - 88;
            Set<Integer> chain = new HashSet<>();
            for (int parent = id; parent != 0;) {
                if (!chain.add(parent)) throw new IOException("Class inheritance cycle at " + parent);
                JsonObject obj = classes.getAsJsonObject("" + parent);
                fill(s, obj, seen, parent != id);
                parent = num(obj, "parent");
            }
        }
    }

    private void fill(Structure s, JsonObject t, Set<String> seen, boolean ancestor) throws Exception {
        for (JsonElement field : t.getAsJsonArray("fields")) {
            var fld = field.getAsJsonObject();
            int offset = num(fld,"offset");
            if (num(fld,"type") == 0) continue;
            DataType dt = lookup(num(fld, "type"));
            if (offset + dt.getLength() > s.getLength()) continue;
            String name = clean(str(fld, "name"));
            if (!seen.add(name)) {
                if (!ancestor) continue;
                name = clean(str(t, "name")) + "_" + name;
                if (!seen.add(name)) continue;
            }
            // Unions are retained verbatim in records.tsv.
            if (!Undefined.isUndefined(s.getComponentContaining(offset).getDataType())) continue;
            s.replaceAtOffset(offset, dt, dt.getLength(), name, str(fld,"typename"));
            if (ancestor) inherited++; else members++;
        }
    }

    private void globals(Path input) throws Exception {
        int named = 0;
        for (String line : Files.readAllLines(input.resolve("globals.tsv"))) {
            if (line.startsWith("site")) continue;
            String[] row = line.split("\t");
            var variable = toAddr(Long.parseLong(row[2], 16));
            var indirect = toAddr(Long.parseLong(row[1], 16));
            DataType dt = lookup(Integer.parseInt(row[5], 16));
            if (currentProgram.getMemory().getInt(indirect) != variable.getOffset()) continue;
            String name = clean(row[3]+"_"+row[4]);
            createLabel(variable, "Global_" + name, true, SOURCE);
            createLabel(indirect, "Ref_" + name, true, SOURCE);
            if (currentProgram.getListing().getDefinedDataContaining(variable) == null)
                createData(variable, dt);
            named++;
        }
        println("OMSI: " + named + " typed application globals, " + inherited + " inherited fields");
    }

    private void formReferences(Path input) throws Exception {
        int count = 0;
        for (String line : Files.readAllLines(input.resolve("forms.tsv"))) {
            if (line.startsWith("address\t")) continue;
            String[] fields = line.split("\t", -1);
            var form = toAddr(Long.parseLong(fields[0], 16));
            createLabel(form, "DFM_" + clean(fields[4]), true, SOURCE);
        }
        for (String line : Files.readAllLines(input.resolve("events.tsv"))) {
            if (line.startsWith("site\t")) continue;
            String[] fields = line.split("\t", -1);
            if (fields[6].isBlank()) continue;
            var site = toAddr(Long.parseLong(fields[0], 16));
            var dest = toAddr(Long.parseLong(fields[6], 16));
            if (getFunctionAt(dest) == null) throw new IOException("Unresolved form handler " + dest);
            currentProgram.getReferenceManager().addMemoryReference(site, dest, RefType.DATA, SOURCE, -1);
            createLabel(site, "DFM_" + clean(fields[3] + "_" + fields[4]), true, SOURCE);
            count++;
        }
        println("OMSI: " + count + " form event references");
    }

    private Register reg(int i, int size) {
        String[] names = switch(size) {
            case 1 -> new String[]{"AL", "DL", "CL"};
            case 2 -> new String[]{"AX", "DX", "CX"};
            default -> new String[]{"EAX", "EDX", "ECX"};
        };
        return currentProgram.getRegister(names[i]);
    }

    private void signature(Function f, JsonObject m) throws Exception {
        int resultId = num(m, "result");
        int methodKind = num(m,"flags") & 7;
        boolean ctor = methodKind == 4;
        boolean destructor = methodKind == 5;
        List<Parameter> args = new ArrayList<>();
        boolean hidden = false, hasEdx = false;
        Set<String> params = new HashSet<>();
        for (var element : m.getAsJsonArray("args")) {
            var arg = element.getAsJsonObject();
            int pos = num(arg, "location");
            int flags = num(arg, "flags");
            boolean out = (flags & 64) != 0;
            hidden |= out;
            hasEdx |= pos == 1;
            String param = out ? "result_out" : clean(str(arg, "name"));
            if (param.isEmpty() || !params.add(param)) param = "argument_" + args.size();
            DataType dt = lookup(num(arg, "type"));
            if ((flags & (1|16|32|64)) != 0) dt = ptr(dt);
            if (pos < 3) {
                if (dt.getLength() > 4) throw new IOException("oversized register");
                args.add(new ParameterImpl(param, dt, reg(pos, dt.getLength()), currentProgram));
            } else {
                if (pos < 8) throw new IOException("unknown parameter storage");
                // RTTI stack positions are relative to the saved EBP. Ghidra
                // measures from ESP on entry, before PUSH EBP.
                args.add(new ParameterImpl(param, dt, pos - 4, currentProgram));
            }
        }
        if ((ctor || destructor) && !hasEdx && !args.isEmpty()) {
            args.add(1, new ParameterImpl("allocation_flag", ByteDataType.dataType, reg(1,1), currentProgram));
            if (ctor) resultId = num(classes.getAsJsonObject(str(m,"owner_addr")), "type");
        }
        ReturnParameterImpl ret;
        if (resultId == 0 || hidden) {
            ret = new ReturnParameterImpl(VoidDataType.dataType, VariableStorage.VOID_STORAGE, currentProgram);
        } else {
            DataType dt = lookup(resultId);
            String kind = str(info.getAsJsonObject("" + resultId),"kind");
            if (kind.equals("float")) {
                ret = new ReturnParameterImpl(dt, currentProgram.getRegister("ST0"), currentProgram);
            } else if (dt.getLength() == 8) {
                ret = new ReturnParameterImpl(dt, new VariableStorage(currentProgram,
                        reg(1,4), reg(0,4)), currentProgram);
            } else {
                if (dt.getLength() > 4) throw new IOException("unsupported wide result");
                ret = new ReturnParameterImpl(dt, reg(0, dt.getLength()), currentProgram);
            }
        }
        f.updateFunction("__register", ret, args, Function.FunctionUpdateType.CUSTOM_STORAGE, true, SOURCE);
        f.setStackPurgeSize(num(m,"stack") - 8);
    }

    @Override
    public void run() throws Exception {
        Path input = Path.of(getScriptArgs()[0]);
        if (!Files.readString(input.resolve("summary.json")).contains(currentProgram.getExecutableSHA256().toLowerCase()))
            throw new IOException("Mismatched metadata");
        JsonObject rtti;
        try (Reader in = Files.newBufferedReader(input.resolve("rtti.json"))) {
            rtti = JsonParser.parseReader(in).getAsJsonObject();
        }
        info = rtti.getAsJsonObject("types");
        classes = rtti.getAsJsonObject("classes");
        for (var entry : classes.entrySet()) {
            JsonObject c = entry.getValue().getAsJsonObject();
            String key = clean(str(c, "unit") + "_" + str(c, "name"));
            createLabel(toAddr(num(c,"vmt")), "VMT_" + key, true, SOURCE);
            createLabel(toAddr(Integer.parseInt(entry.getKey())), "Class_" + key, true, SOURCE);
        }
        dtm = currentProgram.getDataTypeManager();
        createTypes();
        globals(input);
        formReferences(input);
        int typed = 0;
        Set<Integer> seen = new HashSet<>();
        try (PrintWriter skipped = new PrintWriter(Files.newBufferedWriter(input.resolve("untyped.tsv")))) {
            skipped.println("address\tmethod\treason");
            for (var element : rtti.getAsJsonArray("methods")) {
                monitor.checkCancelled();
                var m = element.getAsJsonObject();
                int va = num(m, "va");
                Function f = getFunctionAt(toAddr(va));
                try {
                    if (f == null) throw new IOException("no function");
                    if (!m.has("args")) throw new IOException("no extended signature");
                    if (num(m,"callconv") != 0) throw new IOException("non-register call");
                    if (f.isThunk()) throw new IOException("thunk");
                    if (!seen.add(va)) throw new IOException("shared address");
                    signature(f, m);
                    typed++;
                } catch (Exception e) {
                    skipped.printf("%08x\t%s\t%s%n",va,str(m,"symbol"),e.getMessage());
                }
            }
        }
        println("OMSI: " + structs.size() + " layouts, " + members + " fields, " + typed + " signatures");
    }
}
