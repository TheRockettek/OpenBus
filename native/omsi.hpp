#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace openbus {
using Text = std::u16string;
using Numbers = std::unordered_map<std::string, float>;
using Curve = std::vector<std::pair<float, float>>;

Text from_utf8(std::string_view text);
std::string to_utf8(std::u16string_view text);
std::string read_text(const std::filesystem::path& file);
float numeric(std::string_view token);
std::string key(std::string_view name);
float interpolate(const Curve& points, float x);

// Ordinals correspond to the executable's TXPC_func RTTI and jump table.
enum class Op {
    Dup, Add, Sub, Div, Mod, Mul, Sin, Asin, Atan, Pi, Random, Abs,
    Eq, Lt, Gt, Le, Ge, And, Or, Not, Neg, Min, Max, Exp, Sqr, Sqrt,
    Sign, Trunc, Message, IntToStr, StrToFloat, IntToStrEnh, Concat,
    Repeat, Length, CutBegin, CutEnd, Right, Left, Center, StrEq,
    StrDup, StrLt, StrGt, StrLe, StrGe, RemoveSpaces, Dump
};

struct Instruction {
    enum class Kind {
        Number, String, Builtin, Load, Store, LoadString, StoreString, System,
        Constant, CurveValue, Macro, Callback, Sound, SoundFile,
        CacheLoad, CacheStore, CachePop, IfFalse, Else, EndIf
    } kind;
    std::size_t line;
    std::string name;
    Text text;
    float number = 0;
    std::size_t index = 0;
    Op op = Op::Dup;
    std::size_t next = 0;
};

struct Block {
    std::string source;
    std::vector<Instruction> instructions;
    std::size_t first = 0;
};

enum class ScriptPolicy { Strict, Installed };

struct Program {
    Numbers constants;
    std::unordered_map<std::string, Curve> curves;
    std::unordered_map<std::string, Block> blocks;
    std::vector<std::string> notes;
    std::size_t scripts = 0;
    std::size_t constant_files = 0;

    static Program vehicle(const std::filesystem::path& file, const std::filesystem::path& parent = {},
                           ScriptPolicy policy = ScriptPolicy::Installed);
    static Program expression(std::string_view expression);
    void add_script(std::string_view source, const std::string& name);
    void add_constants(std::string_view source, const std::string& name);
};

struct Machine {
    std::array<float, 8> stack{};
    std::array<Text, 8> strings{};
    std::array<float, 10> cache{};
    Numbers locals;
    Numbers system;
    std::unordered_map<std::string, Text> string_vars;
    std::uint32_t seed = 1;
    std::uint64_t executed = 0;
    std::size_t event_count = 0;
    std::unordered_map<std::string, std::size_t> unhandled;

    // The caller supplies the vehicle, timetable, UI and sound integrations.
    std::function<bool(std::string_view, Machine&)> callback;
    std::function<void(std::string_view, std::string_view)> event;

    void push(float value);
    void push(Text value);
    float take_number();
    Text take_string();
    void operate(Op opcode);
    float vehicle_random(std::u16string_view number, float selector);
    void run(const Program& program, const std::string& entry, std::size_t budget = 1000000);
    void notify(std::string_view kind, std::string_view name);
private:
    void execute(const Program& program, const std::string& entry, std::size_t& budget, unsigned depth);
};
} // namespace openbus
