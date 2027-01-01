// Model high-frequency, non-RTTI Delphi helpers on this build only.
// @category OMSI
import java.io.*;
import java.nio.file.*;
import java.util.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.data.*;
import ghidra.program.model.lang.Register;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.SourceType;

public class OmsiRuntime extends GhidraScript {
    private static final String SHA = "7de4dee3a03384b53ee5b77e60596886a0374e7edaa1f674648b81b2198f8b18";
    private DataTypeManager dtm;
    private PrintWriter report;
    private int count;

    private DataType type(String name) throws IOException {
        if (name.endsWith("*"))
            return new PointerDataType(type(name.substring(0, name.length()-1)), 4, dtm);
        if (name.endsWith("[8]")) {
            DataType elem = type(name.substring(0, name.length()-3));
            return new ArrayDataType(elem, 8, elem.getLength(), dtm);
        }
        return switch (name) {
            case "void", "stop" -> VoidDataType.dataType;
            case "char" -> CharDataType.dataType;
            case "utf16" -> WideChar16DataType.dataType;
            case "byte" -> ByteDataType.dataType;
            case "word" -> WordDataType.dataType;
            case "int" -> IntegerDataType.dataType;
            case "uint" -> UnsignedIntegerDataType.dataType;
            case "int64" -> LongLongDataType.dataType;
            case "float" -> AbstractFloatDataType.getFloatDataType(4, dtm);
            case "double" -> AbstractFloatDataType.getFloatDataType(8, dtm);
            case "extended" -> AbstractFloatDataType.getFloatDataType(10, dtm);
            case "equal" -> BooleanDataType.dataType;
            default -> {
                DataType type = dtm.getDataType(new CategoryPath("/OMSI"), name);
                if (type == null) throw new IOException("Unknown type " + name);
                yield type;
            }
        };
    }

    private Register reg(String name) throws IOException {
        Register r = currentProgram.getRegister(name);
        if (r == null) throw new IOException("Unknown register " + name);
        return r;
    }

    private void fn(int addr, String result, int purge, String... arguments) throws Exception {
        Function f = getFunctionAt(toAddr(addr));
        // These wrappers set AL before jumping. Their callers supply no arguments.
        if (f != null && f.isThunk() && (addr == 0x40695c || addr == 0x406964))
            f.setThunkedFunction(null);
        if (f == null || f.isThunk()) throw new IOException("Missing helper " + Long.toHexString(addr));
        List<Parameter> params = new ArrayList<>();
        for (String arg : arguments) {
            String[] spec = arg.split(":");
            DataType dt = type(spec[1]);
            if (spec[0].startsWith("+")) {
                params.add(new ParameterImpl(spec[2], dt, Integer.parseInt(spec[0]), currentProgram));
            } else {
                params.add(new ParameterImpl(spec[2], dt, reg(spec[0]), currentProgram));
            }
        }
        DataType ret = type(result);
        VariableStorage storage = switch (result) {
            case "stop", "void" -> VariableStorage.VOID_STORAGE;
            case "float", "double", "extended" -> new VariableStorage(currentProgram, reg("ST0"));
            case "equal" -> new VariableStorage(currentProgram, reg("ZF"));
            case "byte" -> new VariableStorage(currentProgram, reg("AL"));
            case "int64" -> new VariableStorage(currentProgram, reg("EDX"), reg("EAX"));
            default -> new VariableStorage(currentProgram, reg("EAX"));
        };
        f.updateFunction("__register", new ReturnParameterImpl(ret, storage, currentProgram), params,
                         Function.FunctionUpdateType.CUSTOM_STORAGE, true, SourceType.USER_DEFINED);
        f.setStackPurgeSize(purge);
        if (result.equals("stop")) f.setNoReturn(true);
        report.printf("%08x\t%s\t%s\t%d\t%s%n",addr,f.getName(),result,purge,String.join(", ", arguments));
        count++;
    }

    @Override
    public void run() throws Exception {
        if (!SHA.equalsIgnoreCase(currentProgram.getExecutableSHA256())) {
            println("OMSI: 0 helper signatures on an unrecognized build");
            return;
        }
        dtm = currentProgram.getDataTypeManager();
        try (PrintWriter out = new PrintWriter(Files.newBufferedWriter(Path.of(getScriptArgs()[0], "helpers.tsv")))) {
            report = out;
            out.println("address\tname\tresult\tstack_purge\tparameters");
            fn(0x404698, "void*", 0);
            fn(0x404c18, "extended", 12, "+4:extended:value");
            fn(0x407efc, "void", 0);
            fn(0x407f50, "void", 0);
            fn(0x45a370, "extended", 4, "+4:float:base", "EAX:int:power");
            fn(0x7f0e5c, "void", 0, "EAX:TD3DVector*:position", "EDX:TPoint*:result_out");
            fn(0x7f24b0, "double", 4, "EAX:int:index", "EDX:int:zoom", "+4:float:fraction");
            fn(0x7f26a0, "double", 4, "EAX:int:row", "EDX:int:zoom", "+4:float:fraction");
            fn(0x7f283c, "float", 0, "EAX:int:row", "EDX:int:zoom");
            fn(0x802794, "void", 0, "EAX:char*:message", "DL:byte:severity");
            fn(0x40509c, "void", 0, "EAX:void*:file", "EDX:utf16*:path");
            fn(0x4052a0, "void", 4, "EAX:void*:file", "EDX:void*:dest", "ECX:int:count", "+4:int*:read_count");
            fn(0x4052c0, "void", 4, "EAX:void*:file", "EDX:void*:source", "ECX:int:count", "+4:int*:written_count");
            fn(0x40541c, "void", 0, "EAX:void*:dest", "EDX:int:count", "CL:byte:value");
            fn(0x406048, "void", 0, "EAX:void*:file", "EDX:int:record_size");
            fn(0x406064, "void", 0, "EAX:void*:file", "EDX:int:record_size");
            fn(0x406dc8, "byte", 0, "EAX:void*:obj", "EDX:void*:class_vmt");
            fn(0x407168, "void", 0, "EAX:void*:instance");
            fn(0x4071c0, "void*", 0, "EAX:void*:instance", "DL:byte:flag");
            fn(0x40884c, "char*", 0, "EAX:char*:text");
            fn(0x4088e0, "void", 0, "EAX:utf16**:dest", "EDX:utf16*:data", "ECX:int:length");
            fn(0x409004, "void", 0, "EAX:char**:dest", "EDX:char*:left", "ECX:char*:right");
            fn(0x409958, "void", 4, "EAX:utf16*:source", "EDX:int:index", "ECX:int:count", "+4:utf16**:dest");
            fn(0x410280, "void*", 8, "+4:void*:module", "+8:utf16*:name_or_ordinal");
            fn(0x422c98, "byte", 0, "EAX:utf16*:path", "DL:byte:follow_links");
            fn(0x424ec4, "void", 12, "+4:extended:value", "EAX:void*:format_settings", "EDX:utf16**:dest");
            fn(0x424f2c, "void", 20, "+12:extended:value", "AL:byte:format", "EDX:int:precision", "ECX:int:digits", "+8:void*:format_settings", "+4:utf16**:dest");
            fn(0x47622c, "TCanvas*", 0, "EAX:TBitmap*:bitmap");
            fn(0x48f0d0, "void", 0, "EAX:TControl*:control", "EDX:utf16**:dest");
            fn(0x48f12c, "void", 0, "EAX:TControl*:control", "EDX:utf16*:text");
            fn(0x49828c, "void*", 0, "EAX:TWinControl*:control");
            fn(0x562af8, "void", 0, "EAX:void*:section");
            fn(0x562b30, "void", 0, "EAX:void*:section");
            fn(0x5680c8, "void", 12, "+12:float:x", "+8:float:y", "+4:float:z", "EAX:TD3DVector*:dest");
            fn(0x64cbb0, "void", 4, "EAX:void*:context", "EDX:int:selector", "ECX:utf16*:name", "+4:float:value");
            fn(0x64cc30, "float", 0, "EAX:void*:context", "EDX:int:selector", "ECX:utf16*:name");
            fn(0x64cf98, "void", 0, "EAX:TTutorialManInterface*:tutorial", "EDX:utf16*:command");
            fn(0x64d004, "void", 0, "EAX:TTutorialManInterface*:tutorial", "EDX:utf16*:command");
            fn(0x64d050, "void", 0, "EAX:TTutorialManInterface*:tutorial", "EDX:utf16*:command");
            fn(0x64d0f4, "byte", 0, "EAX:TTutorialManInterface*:tutorial");
            fn(0x76bb14, "void", 0, "EAX:char*:identifier", "EDX:uint*:cached_index", "ECX:utf16**:result_out");
            fn(0x404718, "stop", 0, "EAX:int:error_code", "EDX:void*:site");
            fn(0x404724, "stop", 0, "AL:byte:error_kind", "EDX:void*:site");
            fn(0x404770, "stop", 0, "AL:byte:error_kind");
            fn(0x404788, "void", 0);
            fn(0x4048b4, "void", 0, "EAX:void*:source", "EDX:void*:dest", "ECX:int:bytes");
            fn(0x404b58, "int", 0, "EAX:int:limit");
            for (int a : new int[]{0x404bf8, 0x404c28, 0x404c5c, 0x404c6c})
                fn(a, "extended", 12, "+4:extended:value");
            fn(0x404c7c, "int64", 0, "ST0:extended:value");
            fn(0x404c88, "int64", 0, "ST0:extended:value");
            fn(0x404cac, "stop", 0);
            fn(0x4052e0, "void", 0, "EAX:void*:file");
            fn(0x405380, "int", 0, "EAX:void*:file");
            fn(0x4053d0, "int", 0, "EAX:void*:file");
            fn(0x405c58, "void", 0, "EAX:void*:file", "EDX:char**:dest", "CX:word:code_page");
            fn(0x405ecc, "void", 0, "EAX:void*:file");
            fn(0x406530, "void", 0, "EAX:void*:file", "EDX:utf16*:value");
            fn(0x406538, "void", 0, "EAX:void*:file", "EDX:utf16*:value", "ECX:int:width");
            fn(0x40673c, "void", 0, "EAX:void*:file");
            fn(0x40695c, "stop", 0);
            fn(0x406964, "stop", 0);
            fn(0x408488, "stop", 0);
            fn(0x4085b4, "stop", 0, "EAX:int:exit_code");
            fn(0x4085c0, "stop", 0, "AL:byte:exit_code");
            fn(0x4086ac, "utf16*", 0, "EAX:int:length");
            fn(0x4086ec, "char*", 0, "EAX:int:length", "DX:word:code_page");
            fn(0x408758, "void", 0, "EAX:utf16**:dest");
            fn(0x40877c, "void", 0, "EAX:char**:dest");
            fn(0x4087b8, "void", 0, "EAX:utf16**:dest", "EDX:int:count");
            fn(0x4087e8, "void", 0, "EAX:char**:dest", "EDX:int:count");
            fn(0x408b38, "void", 0, "EAX:utf16**:dest", "EDX:utf16*:source");
            fn(0x408b80, "void", 0, "EAX:utf16**:dest", "EDX:utf16*:source");
            fn(0x408bd4, "void", 0, "EAX:char**:dest", "EDX:char*:source");
            fn(0x408c1c, "void", 0, "EAX:char**:dest", "EDX:char*:source");
            fn(0x4091d0, "char*", 0, "EAX:char*:source");
            fn(0x409150, "equal", 0, "EAX:char*:left", "EDX:char*:right");
            fn(0x4092cc, "void", 0, "EAX:char**:dest", "EDX:utf16*:source", "CX:word:code_page");
            fn(0x40951c, "utf16*", 0, "EAX:utf16*:source");
            fn(0x4095f4, "void", 0, "EAX:utf16**:dest", "EDX:char*:source");
            fn(0x409730, "void", 0, "EAX:utf16**:dest", "EDX:utf16*:suffix");
            fn(0x409788, "void", 0, "EAX:utf16**:dest", "EDX:utf16*:left", "ECX:utf16*:right");
            fn(0x409920, "equal", 0, "EAX:utf16*:left", "EDX:utf16*:right");
            fn(0x40a7fc, "int", 0, "EAX:void*:array");
            fn(0x40a804, "int", 0, "EAX:void*:array");
            fn(0x40aad4, "void", 0, "EAX:void**:array", "EDX:void*:type_info");
            fn(0x40c050, "void**", 0, "EAX:void**:dest");
            fn(0x40c068, "void", 0, "EAX:void**:dest", "EDX:void*:source");
            fn(0x422180, "void", 0, "EAX:int:value", "EDX:utf16**:dest");
            fn(0x42237c, "int", 0, "EAX:utf16*:value");
            fn(0x424f68, "extended", 0, "EAX:utf16*:value", "EDX:void*:format_settings");
            fn(0x45a3ec, "extended", 4, "+4:float:value");
            fn(0x45a644, "int", 4, "+4:float:value");
            fn(0x561760, "void", 0, "EAX:uint:sdk_version", "EDX:IDirect3D9**:dest");
            fn(0x6793a8, "byte", 24, "EAX:void*:window", "DL:byte:fullscreen", "ECX:int:width",
               "+24:int:height", "+20:int:color_bits", "+16:byte:hardware",
               "+12:IDirect3D9**:d3d", "+8:IDirect3DDevice9**:device", "+4:TD3DPresent_Parameters*:presentation");
            fn(0x5d13cc, "void", 0, "EAX:float[8]*:stack");
            fn(0x5d13e0, "void", 0, "EAX:float[8]*:stack");
            fn(0x5d13f4, "void", 0, "EAX:utf16*[8]*:stack");
            fn(0x5d1418, "void", 0, "EAX:utf16*[8]*:stack");
            fn(0x7ef7e4, "void", 0, "EAX:void*:file", "EDX:utf16**:dest");
            fn(0x7efa4c, "void", 0, "EAX:void*:file", "EDX:utf16*:value");
            fn(0x7f0aa0, "extended", 40, "+36:double:x0", "+28:double:x1", "+20:double:y0",
               "+12:double:y1", "+4:double:x");
            fn(0x7f21c0, "extended", 0, "EAX:utf16*:vehicle", "EDX:int:selector");
        }
        println("OMSI: " + count + " helper signatures");
    }
}
