#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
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

// A hot interpreter can keep a small index of numeric map nodes. Insertion
// and rehash preserve their addresses. Erasure and replacement drop the
// borrowed entries before they can dangle. Readers see the ordinary map.
class LocalVariables {
    using Index = std::array<Numbers::value_type*,4096>;
    Numbers values;
    std::unique_ptr<Index> slots;
    friend struct Machine;
    float& lookup(const Instruction&);
public:
    LocalVariables() = default;
    LocalVariables(Numbers source):values(std::move(source)) {}
    LocalVariables(const LocalVariables& other):values(other.values) {
        if (other.slots) enable_index();
    }
    LocalVariables(LocalVariables&&) = default;
    LocalVariables& operator=(LocalVariables other) {
        slots.swap(other.slots);
        values.swap(other.values);
        return *this;
    }
    void enable_index() { if (!slots) slots = std::make_unique<Index>(); }
    operator const Numbers&() const { return values; }
    Numbers release() && { slots.reset(); return std::move(values); }
    bool operator==(const LocalVariables& other) const { return values == other.values; }
    float& operator[](const std::string& name) { return values[name]; }
    auto try_emplace(const std::string& name,float value) { return values.try_emplace(name,value); }
    auto find(const std::string& name) { return values.find(name); }
    auto find(const std::string& name) const { return values.find(name); }
    bool contains(const std::string& name) const { return values.contains(name); }
    float& at(const std::string& name) { return values.at(name); }
    const float& at(const std::string& name) const { return values.at(name); }
    auto begin() { return values.begin(); }
    auto end() { return values.end(); }
    auto begin() const { return values.begin(); }
    auto end() const { return values.end(); }
    auto size() const { return values.size(); }
    bool empty() const { return values.empty(); }
    void reserve(std::size_t size) { values.reserve(size); }
    void clear() {
        if (slots) slots->fill(nullptr);
        values.clear();
    }
    auto erase(const std::string& name) {
        if (slots) slots->fill(nullptr);
        return values.erase(name);
    }
};

struct Machine {
    std::array<float, 8> stack{};
    std::array<Text, 8> strings{};
    std::array<float, 10> cache{};
    LocalVariables locals;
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
