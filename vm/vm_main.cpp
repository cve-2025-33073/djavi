// ============================================================================
//  Djavi VM - executor de bytecode Djavi
//  Autor: JavaNunes Rosenberg <javanunes@gmail.com> - 05/12/2026 - GPLv2
//
//  Este executavel e embutido no compilador djavi. Ao compilar um programa
//  .dj, o Djavi copia estes bytes e anexa o bytecode, sem chamar g++/clang++.
// ============================================================================
#include "bytecode.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#ifndef _WIN32
#include <unistd.h>
#define DJAVI_POPEN popen
#define DJAVI_PCLOSE pclose
#else
#include <windows.h>
#define DJAVI_POPEN _popen
#define DJAVI_PCLOSE _pclose
#endif

namespace {

using djavi::bc::Op;

struct Value;
using Cell = std::shared_ptr<Value>;

struct Array {
    std::vector<Cell> items;
};

struct Value {
    enum class Kind : std::uint8_t {
        Null,
        Bool,
        Int,
        Float,
        Char,
        String,
        Array,
        Ref
    };

    Kind kind = Kind::Null;
    bool b = false;
    std::int64_t i = 0;
    double f = 0.0;
    std::uint32_t c = 0;
    std::string s;
    std::shared_ptr<Array> arr;
    Cell ref;

    static Value null() { return Value{}; }

    static Value boolean(bool v) {
        Value x;
        x.kind = Kind::Bool;
        x.b = v;
        return x;
    }

    static Value integer(std::int64_t v) {
        Value x;
        x.kind = Kind::Int;
        x.i = v;
        return x;
    }

    static Value floating(double v) {
        Value x;
        x.kind = Kind::Float;
        x.f = v;
        return x;
    }

    static Value character(std::uint32_t v) {
        Value x;
        x.kind = Kind::Char;
        x.c = v;
        return x;
    }

    static Value string(std::string v) {
        Value x;
        x.kind = Kind::String;
        x.s = std::move(v);
        return x;
    }

    static Value array(std::shared_ptr<Array> v) {
        Value x;
        x.kind = Kind::Array;
        x.arr = std::move(v);
        return x;
    }

    static Value reference(Cell v) {
        Value x;
        x.kind = Kind::Ref;
        x.ref = std::move(v);
        return x;
    }
};

Cell makeCell(Value v) { return std::make_shared<Value>(std::move(v)); }

[[noreturn]] void runtimeError(const std::string& msg) {
    std::cerr << "Erro em tempo de execucao: " << msg << "\n";
    std::exit(1);
}

const Value& deref(const Value& v) {
    const Value* p = &v;
    while (p->kind == Value::Kind::Ref) {
        if (!p->ref) runtimeError("referencia invalida");
        p = p->ref.get();
    }
    return *p;
}

Value derefCopy(const Value& v) {
    const Value& r = deref(v);
    return r;
}

Value deepCopy(const Value& v) {
    const Value& r = deref(v);
    if (r.kind != Value::Kind::Array) return r;
    auto out = std::make_shared<Array>();
    out->items.reserve(r.arr->items.size());
    for (const auto& item : r.arr->items)
        out->items.push_back(makeCell(deepCopy(*item)));
    return Value::array(std::move(out));
}

Value normalize(const Value& v) { return derefCopy(v); }

bool truthy(const Value& v) {
    const Value& r = deref(v);
    switch (r.kind) {
    case Value::Kind::Null: return false;
    case Value::Kind::Bool: return r.b;
    case Value::Kind::Int: return r.i != 0;
    case Value::Kind::Float: return r.f != 0.0;
    case Value::Kind::Char: return r.c != 0;
    case Value::Kind::String: return !r.s.empty();
    case Value::Kind::Array: return r.arr && !r.arr->items.empty();
    case Value::Kind::Ref: return false;
    }
    return false;
}

std::string formatFloat(double d) {
    std::ostringstream os;
    os << d;
    return os.str();
}

std::string toString(const Value& v);

std::string toString(const Value& v) {
    const Value& r = deref(v);
    switch (r.kind) {
    case Value::Kind::Null: return "null";
    case Value::Kind::Bool: return r.b ? "true" : "false";
    case Value::Kind::Int: return std::to_string(r.i);
    case Value::Kind::Float: return formatFloat(r.f);
    case Value::Kind::Char: return std::string(1, static_cast<char>(r.c));
    case Value::Kind::String: return r.s;
    case Value::Kind::Array: {
        std::string out = "[";
        for (std::size_t i = 0; i < r.arr->items.size(); ++i) {
            if (i) out += ", ";
            out += toString(*r.arr->items[i]);
        }
        out += "]";
        return out;
    }
    case Value::Kind::Ref: return toString(*r.ref);
    }
    return "";
}

bool isNumeric(const Value& v) {
    const Value& r = deref(v);
    return r.kind == Value::Kind::Bool || r.kind == Value::Kind::Int ||
           r.kind == Value::Kind::Float || r.kind == Value::Kind::Char;
}

bool isIntegral(const Value& v) {
    const Value& r = deref(v);
    return r.kind == Value::Kind::Bool || r.kind == Value::Kind::Int ||
           r.kind == Value::Kind::Char;
}

std::int64_t asInt(const Value& v) {
    const Value& r = deref(v);
    switch (r.kind) {
    case Value::Kind::Bool: return r.b ? 1 : 0;
    case Value::Kind::Int: return r.i;
    case Value::Kind::Char: return static_cast<std::int64_t>(r.c);
    case Value::Kind::Float: return static_cast<std::int64_t>(r.f);
    default: runtimeError("o valor '" + toString(r) + "' nao e um numero");
    }
}

double asFloat(const Value& v) {
    const Value& r = deref(v);
    switch (r.kind) {
    case Value::Kind::Bool: return r.b ? 1.0 : 0.0;
    case Value::Kind::Int: return static_cast<double>(r.i);
    case Value::Kind::Float: return r.f;
    case Value::Kind::Char: return static_cast<double>(r.c);
    default: runtimeError("o valor '" + toString(r) + "' nao e um numero");
    }
}

int requireIndex(const Value& v) {
    if (!isIntegral(v))
        runtimeError("indice de vetor precisa ser inteiro");
    std::int64_t i = asInt(v);
    if (i < 0 || i > std::numeric_limits<int>::max())
        runtimeError("indice de vetor fora dos limites");
    return static_cast<int>(i);
}

bool equalValues(const Value& a, const Value& b) {
    const Value& x = deref(a);
    const Value& y = deref(b);
    if (isNumeric(x) && isNumeric(y)) {
        if (isIntegral(x) && isIntegral(y)) return asInt(x) == asInt(y);
        return asFloat(x) == asFloat(y);
    }
    if (x.kind == Value::Kind::String && y.kind == Value::Kind::String)
        return x.s == y.s;
    if (x.kind == Value::Kind::Null && y.kind == Value::Kind::Null) return true;
    if (x.kind == Value::Kind::Array && y.kind == Value::Kind::Array)
        return x.arr == y.arr;
    return false;
}

int compareValues(const Value& a, const Value& b) {
    const Value& x = deref(a);
    const Value& y = deref(b);
    if (x.kind == Value::Kind::String && y.kind == Value::Kind::String) {
        if (x.s < y.s) return -1;
        if (x.s > y.s) return 1;
        return 0;
    }
    if (isNumeric(x) && isNumeric(y)) {
        if (isIntegral(x) && isIntegral(y)) {
            std::int64_t xi = asInt(x), yi = asInt(y);
            if (xi < yi) return -1;
            if (xi > yi) return 1;
            return 0;
        }
        double xd = asFloat(x), yd = asFloat(y);
        if (xd < yd) return -1;
        if (xd > yd) return 1;
        return 0;
    }
    runtimeError("nao consigo comparar '" + toString(x) + "' com '" +
                 toString(y) + "'");
}

Value applyBinary(Op op, const Value& aa, const Value& bb) {
    Value a = derefCopy(aa);
    Value b = derefCopy(bb);

    switch (op) {
    case Op::Concat:
        return Value::string(toString(a) + toString(b));
    case Op::Add:
        if (a.kind == Value::Kind::String || b.kind == Value::Kind::String)
            return Value::string(toString(a) + toString(b));
        if (a.kind == Value::Kind::Float || b.kind == Value::Kind::Float)
            return Value::floating(asFloat(a) + asFloat(b));
        return Value::integer(asInt(a) + asInt(b));
    case Op::Sub:
        if (a.kind == Value::Kind::Float || b.kind == Value::Kind::Float)
            return Value::floating(asFloat(a) - asFloat(b));
        return Value::integer(asInt(a) - asInt(b));
    case Op::Mul:
        if (a.kind == Value::Kind::Float || b.kind == Value::Kind::Float)
            return Value::floating(asFloat(a) * asFloat(b));
        return Value::integer(asInt(a) * asInt(b));
    case Op::Div:
        if (a.kind == Value::Kind::Float || b.kind == Value::Kind::Float) {
            double d = asFloat(b);
            if (d == 0.0) runtimeError("divisao por zero");
            return Value::floating(asFloat(a) / d);
        }
        if (asInt(b) == 0) runtimeError("divisao por zero");
        return Value::integer(asInt(a) / asInt(b));
    case Op::Mod:
        if (asInt(b) == 0) runtimeError("divisao por zero");
        return Value::integer(asInt(a) % asInt(b));
    case Op::BitAnd: return Value::integer(asInt(a) & asInt(b));
    case Op::BitOr: return Value::integer(asInt(a) | asInt(b));
    case Op::BitXor: return Value::integer(asInt(a) ^ asInt(b));
    case Op::Shl: return Value::integer(asInt(a) << asInt(b));
    case Op::Shr: return Value::integer(asInt(a) >> asInt(b));
    case Op::Eq: return Value::boolean(equalValues(a, b));
    case Op::Ne: return Value::boolean(!equalValues(a, b));
    case Op::Lt: return Value::boolean(compareValues(a, b) < 0);
    case Op::Le: return Value::boolean(compareValues(a, b) <= 0);
    case Op::Gt: return Value::boolean(compareValues(a, b) > 0);
    case Op::Ge: return Value::boolean(compareValues(a, b) >= 0);
    default: runtimeError("operador binario invalido no bytecode");
    }
}

std::string nowString() {
    std::time_t t = std::time(nullptr);
    std::tm tmv{};
#ifdef _WIN32
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    char buf[64];
    std::strftime(buf, sizeof(buf), "%d/%m/%Y %H:%M", &tmv);
    return std::string(buf);
}

std::string runCommand(const std::string& command) {
    FILE* pipe = DJAVI_POPEN(command.c_str(), "r");
    if (!pipe) runtimeError("nao consegui executar o comando: " + command);

    std::string output;
    char buf[4096];
    while (std::fgets(buf, sizeof(buf), pipe)) output += buf;
    DJAVI_PCLOSE(pipe);
    return output;
}

std::string stripLeftCopy(std::string s) {
    std::size_t i = 0;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    return s.substr(i);
}

std::string stripRightCopy(std::string s) {
    std::size_t n = s.size();
    while (n > 0 && std::isspace(static_cast<unsigned char>(s[n - 1]))) --n;
    return s.substr(0, n);
}

std::string stripCopy(std::string s) {
    return stripLeftCopy(stripRightCopy(std::move(s)));
}

std::string lowerCopy(std::string s) {
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string upperCopy(std::string s) {
    for (char& c : s)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string chompCopy(std::string s) {
    if (!s.empty() && s.back() == '\n') s.pop_back();
    if (!s.empty() && s.back() == '\r') s.pop_back();
    return s;
}

std::string osName() {
#if defined(_WIN32)
    return "Windows";
#elif defined(__APPLE__)
    return "macOS";
#elif defined(__linux__)
    return "Linux";
#elif defined(__FreeBSD__)
    return "FreeBSD";
#elif defined(__OpenBSD__)
    return "OpenBSD";
#elif defined(__NetBSD__)
    return "NetBSD";
#elif defined(__sun)
    return "Solaris";
#else
    return "Unix";
#endif
}

std::string cpuName() {
#if defined(_WIN32)
    const char* env = std::getenv("PROCESSOR_IDENTIFIER");
    if (env && *env) return std::string(env);
    return "x86/x64 (Windows)";
#else
    std::ifstream f("/proc/cpuinfo");
    std::string line;
    while (std::getline(f, line)) {
        if (line.rfind("model name", 0) == 0 ||
            line.rfind("Hardware", 0) == 0) {
            std::string::size_type p = line.find(':');
            if (p != std::string::npos) {
                std::string v = line.substr(p + 1);
                std::string::size_type a = v.find_first_not_of(" \t");
                if (a != std::string::npos) v = v.substr(a);
                std::string::size_type b = v.find_last_not_of(" \t\r\n");
                if (b != std::string::npos) v = v.substr(0, b + 1);
                if (!v.empty()) return v;
            }
        }
    }
#if defined(__x86_64__) || defined(_M_X64)
    return "x86_64";
#elif defined(__i386__) || defined(_M_IX86)
    return "x86";
#else
    return "CPU desconhecida";
#endif
#endif
}

class VM {
public:
    int run(const djavi::bc::Program& program, int argc, char** argv) {
        program_ = &program;
        globals_.clear();
        globals_.reserve(program.globals.size());
        for (std::size_t i = 0; i < program.globals.size(); ++i)
            globals_.push_back(makeCell(Value::null()));

        std::vector<Value> none;
        (void)callRoot(0, none);

        std::vector<Value> mainArgs;
        if (program.entryPassArgs) {
            auto arr = std::make_shared<Array>();
            for (int i = 0; i < argc; ++i)
                arr->items.push_back(makeCell(Value::string(argv[i] ? argv[i] : "")));
            mainArgs.push_back(Value::array(std::move(arr)));
        }

        Value result = callRoot(program.entry, mainArgs);
        const Value& r = deref(result);
        if (r.kind == Value::Kind::Int) return static_cast<int>(r.i);
        if (r.kind == Value::Kind::Bool) return r.b ? 1 : 0;
        return 0;
    }

private:
    struct Frame {
        std::uint32_t funcIndex = 0;
        std::size_t pc = 0;
        std::size_t argc = 0;
        std::size_t stackBase = 0;
        std::vector<Cell> slots;
    };

    const djavi::bc::Program* program_ = nullptr;
    std::vector<Cell> globals_;
    std::vector<Value> stack_;
    std::vector<Frame> frames_;

    Value pop() {
        if (stack_.empty()) runtimeError("pilha vazia");
        Value v = stack_.back();
        stack_.pop_back();
        return v;
    }

    void push(Value v) { stack_.push_back(std::move(v)); }

    void pushFrame(std::uint32_t id, const std::vector<Value>& args) {
        if (id >= program_->functions.size())
            runtimeError("funcao invalida no bytecode");
        const auto& fn = program_->functions[id];
        if (args.size() > fn.paramCount)
            runtimeError("argumentos demais para a funcao '" + fn.name + "'");

        Frame fr;
        fr.funcIndex = id;
        fr.argc = args.size();
        fr.stackBase = stack_.size();
        fr.slots.resize(fn.localCount);
        for (auto& slot : fr.slots) slot = makeCell(Value::null());

        for (std::size_t i = 0; i < args.size(); ++i) {
            bool byRef = i < fn.byRef.size() && fn.byRef[i] != 0;
            if (byRef) {
                const Value& a = args[i];
                if (a.kind != Value::Kind::Ref || !a.ref)
                    runtimeError("a funcao '" + fn.name +
                                 "' espera uma referencia no argumento " +
                                 std::to_string(i + 1));
                fr.slots[i] = a.ref;
            } else {
                fr.slots[i] = makeCell(normalize(args[i]));
            }
        }
        frames_.push_back(std::move(fr));
    }

    void doReturn() {
        Value v = pop();
        Frame fr = frames_.back();
        frames_.pop_back();
        if (stack_.size() > fr.stackBase) stack_.resize(fr.stackBase);
        getValue(v);
        push(v);
    }

    void getValue(Value& v) { v = normalize(v); }

    Value callRoot(std::uint32_t id, const std::vector<Value>& args) {
        std::size_t depth = frames_.size();
        std::size_t base = stack_.size();
        pushFrame(id, args);
        while (frames_.size() > depth) step();
        if (stack_.size() <= base) return Value::null();
        Value r = stack_.back();
        stack_.pop_back();
        return r;
    }

    std::uint8_t readU8(const std::vector<std::uint8_t>& code, std::size_t& pc) {
        if (pc >= code.size()) runtimeError("bytecode truncado");
        return code[pc++];
    }

    std::uint32_t readU32(const std::vector<std::uint8_t>& code,
                          std::size_t& pc) {
        std::uint32_t v = 0;
        for (int i = 0; i < 4; ++i)
            v |= static_cast<std::uint32_t>(readU8(code, pc)) << (i * 8);
        return v;
    }

    std::int32_t readI32(const std::vector<std::uint8_t>& code,
                         std::size_t& pc) {
        return static_cast<std::int32_t>(readU32(code, pc));
    }

    std::int64_t readI64(const std::vector<std::uint8_t>& code,
                         std::size_t& pc) {
        std::uint64_t v = 0;
        for (int i = 0; i < 8; ++i)
            v |= static_cast<std::uint64_t>(readU8(code, pc)) << (i * 8);
        return static_cast<std::int64_t>(v);
    }

    double readF64(const std::vector<std::uint8_t>& code, std::size_t& pc) {
        std::uint64_t bits = 0;
        for (int i = 0; i < 8; ++i)
            bits |= static_cast<std::uint64_t>(readU8(code, pc)) << (i * 8);
        double v = 0;
        std::memcpy(&v, &bits, sizeof(v));
        return v;
    }

    void step() {
        if (frames_.empty()) return;
        Frame& f = frames_.back();
        const auto& fn = program_->functions[f.funcIndex];
        const auto& code = fn.code;
        if (f.pc >= code.size()) {
            push(Value::null());
            doReturn();
            return;
        }

        Op op = static_cast<Op>(readU8(code, f.pc));
        switch (op) {
        case Op::Nop: break;
        case Op::Pop: (void)pop(); break;
        case Op::Dup: {
            if (stack_.empty()) runtimeError("pilha vazia");
            push(stack_.back());
            break;
        }
        case Op::LoadRef: {
            Value r = pop();
            if (r.kind != Value::Kind::Ref || !r.ref)
                runtimeError("referencia invalida");
            push(derefCopy(*r.ref));
            break;
        }
        case Op::PushNull: push(Value::null()); break;
        case Op::PushBool: push(Value::boolean(readU8(code, f.pc) != 0)); break;
        case Op::PushInt: push(Value::integer(readI64(code, f.pc))); break;
        case Op::PushFloat: push(Value::floating(readF64(code, f.pc))); break;
        case Op::PushChar:
            push(Value::character(readU32(code, f.pc)));
            break;
        case Op::PushStr: {
            std::uint32_t idx = readU32(code, f.pc);
            if (idx >= program_->strings.size())
                runtimeError("texto invalido no bytecode");
            push(Value::string(program_->strings[idx]));
            break;
        }
        case Op::LoadLocal: {
            std::uint32_t idx = readU32(code, f.pc);
            if (idx >= f.slots.size()) runtimeError("variavel local invalida");
            push(derefCopy(*f.slots[idx]));
            break;
        }
        case Op::StoreLocal: {
            std::uint32_t idx = readU32(code, f.pc);
            if (idx >= f.slots.size()) runtimeError("variavel local invalida");
            Value v = pop();
            *f.slots[idx] = normalize(v);
            break;
        }
        case Op::LoadLocalRef: {
            std::uint32_t idx = readU32(code, f.pc);
            if (idx >= f.slots.size()) runtimeError("variavel local invalida");
            push(Value::reference(f.slots[idx]));
            break;
        }
        case Op::BindLocalRef: {
            std::uint32_t idx = readU32(code, f.pc);
            if (idx >= f.slots.size()) runtimeError("variavel local invalida");
            Value r = pop();
            if (r.kind != Value::Kind::Ref || !r.ref)
                runtimeError("referencia invalida no foreach");
            f.slots[idx] = r.ref;
            break;
        }
        case Op::LoadGlobal: {
            std::uint32_t idx = readU32(code, f.pc);
            if (idx >= globals_.size()) runtimeError("variavel global invalida");
            push(derefCopy(*globals_[idx]));
            break;
        }
        case Op::StoreGlobal: {
            std::uint32_t idx = readU32(code, f.pc);
            if (idx >= globals_.size()) runtimeError("variavel global invalida");
            Value v = pop();
            *globals_[idx] = normalize(v);
            break;
        }
        case Op::LoadGlobalRef: {
            std::uint32_t idx = readU32(code, f.pc);
            if (idx >= globals_.size()) runtimeError("variavel global invalida");
            push(Value::reference(globals_[idx]));
            break;
        }
        case Op::MakeArray: {
            std::uint32_t n = readU32(code, f.pc);
            auto arr = std::make_shared<Array>();
            arr->items.resize(n);
            for (std::uint32_t i = 0; i < n; ++i) {
                std::uint32_t pos = n - 1 - i;
                arr->items[pos] = makeCell(normalize(pop()));
            }
            push(Value::array(std::move(arr)));
            break;
        }
        case Op::IndexGet: {
            Value idx = pop();
            Value base = pop();
            const Value& b = deref(base);
            int i = requireIndex(idx);
            if (b.kind == Value::Kind::Array) {
                if (i < 0 || static_cast<std::size_t>(i) >= b.arr->items.size())
                    runtimeError("indice " + std::to_string(i) +
                                 " fora dos limites do vetor");
                push(derefCopy(*b.arr->items[static_cast<std::size_t>(i)]));
            } else if (b.kind == Value::Kind::String) {
                if (i < 0 || static_cast<std::size_t>(i) >= b.s.size())
                    runtimeError("indice fora dos limites do texto");
                push(Value::character(
                    static_cast<unsigned char>(b.s[static_cast<std::size_t>(i)])));
            } else {
                runtimeError("so posso indexar vetores ou textos");
            }
            break;
        }
        case Op::IndexRef: {
            Value idx = pop();
            Value base = pop();
            Cell cell;
            Value normalized;
            const Value* arrValue = nullptr;
            if (base.kind == Value::Kind::Ref) {
                arrValue = &deref(*base.ref);
            } else {
                normalized = normalize(base);
                arrValue = &normalized;
            }
            if (arrValue->kind != Value::Kind::Array)
                runtimeError("so posso alterar elementos de vetores");
            int i = requireIndex(idx);
            if (i < 0 || static_cast<std::size_t>(i) >= arrValue->arr->items.size())
                runtimeError("indice " + std::to_string(i) +
                             " fora dos limites do vetor");
            cell = arrValue->arr->items[static_cast<std::size_t>(i)];
            push(Value::reference(cell));
            break;
        }
        case Op::Len: {
            Value v = pop();
            const Value& r = deref(v);
            if (r.kind == Value::Kind::Array)
                push(Value::integer(static_cast<std::int64_t>(r.arr->items.size())));
            else if (r.kind == Value::Kind::String)
                push(Value::integer(static_cast<std::int64_t>(r.s.size())));
            else
                runtimeError("length so funciona em vetores e textos");
            break;
        }
        case Op::Copy: {
            Value v = pop();
            push(deepCopy(v));
            break;
        }
        case Op::Assign: {
            Value v = pop();
            Value ref = pop();
            if (ref.kind != Value::Kind::Ref || !ref.ref)
                runtimeError("atribuicao para um alvo invalido");
            Value n = normalize(v);
            *ref.ref = n;
            push(n);
            break;
        }
        case Op::Add:
        case Op::Sub:
        case Op::Mul:
        case Op::Div:
        case Op::Mod:
        case Op::BitAnd:
        case Op::BitOr:
        case Op::BitXor:
        case Op::Shl:
        case Op::Shr:
        case Op::Concat:
        case Op::Eq:
        case Op::Ne:
        case Op::Lt:
        case Op::Le:
        case Op::Gt:
        case Op::Ge: {
            Value b = pop();
            Value a = pop();
            push(applyBinary(op, a, b));
            break;
        }
        case Op::Neg: {
            Value v = pop();
            const Value& r = deref(v);
            if (r.kind == Value::Kind::Float)
                push(Value::floating(-r.f));
            else
                push(Value::integer(-asInt(r)));
            break;
        }
        case Op::Not: {
            Value v = pop();
            push(Value::boolean(!truthy(v)));
            break;
        }
        case Op::BitNot: {
            Value v = pop();
            push(Value::integer(~asInt(v)));
            break;
        }
        case Op::ToString: {
            Value v = pop();
            push(Value::string(toString(v)));
            break;
        }
        case Op::ToBool: {
            Value v = pop();
            push(Value::boolean(truthy(v)));
            break;
        }
        case Op::Jump: {
            std::int32_t target = readI32(code, f.pc);
            if (target < 0 || static_cast<std::size_t>(target) > code.size())
                runtimeError("salto invalido no bytecode");
            f.pc = static_cast<std::size_t>(target);
            break;
        }
        case Op::JumpIfFalse: {
            std::int32_t target = readI32(code, f.pc);
            Value v = pop();
            if (!truthy(v)) {
                if (target < 0 || static_cast<std::size_t>(target) > code.size())
                    runtimeError("salto invalido no bytecode");
                f.pc = static_cast<std::size_t>(target);
            }
            break;
        }
        case Op::JumpIfTrue: {
            std::int32_t target = readI32(code, f.pc);
            Value v = pop();
            if (truthy(v)) {
                if (target < 0 || static_cast<std::size_t>(target) > code.size())
                    runtimeError("salto invalido no bytecode");
                f.pc = static_cast<std::size_t>(target);
            }
            break;
        }
        case Op::Call: {
            std::uint32_t id = readU32(code, f.pc);
            std::uint32_t argc = readU32(code, f.pc);
            std::vector<Value> args(argc);
            for (std::uint32_t i = 0; i < argc; ++i)
                args[argc - 1 - i] = pop();
            pushFrame(id, args);
            break;
        }
        case Op::Return:
            doReturn();
            break;
        case Op::ArgCount: {
            push(Value::integer(static_cast<std::int64_t>(f.argc)));
            break;
        }
        case Op::Write: {
            std::uint32_t count = readU32(code, f.pc);
            std::uint8_t newline = readU8(code, f.pc);
            std::vector<Value> vals(count);
            for (std::uint32_t i = 0; i < count; ++i)
                vals[count - 1 - i] = pop();
            for (const auto& v : vals) std::cout << toString(v);
            if (newline) std::cout << '\n';
            break;
        }
        case Op::Assert: {
            std::uint32_t fileIdx = readU32(code, f.pc);
            std::uint32_t line = readU32(code, f.pc);
            Value v = pop();
            if (!truthy(v)) {
                std::string file = fileIdx < program_->strings.size()
                                       ? program_->strings[fileIdx]
                                       : "?";
                std::cerr << "Falha de verificacao (assert) em " << file << ":"
                          << line << "\n";
                std::abort();
            }
            break;
        }
        case Op::BuiltinTime: push(Value::string(nowString())); break;
        case Op::BuiltinOs: push(Value::string(osName())); break;
        case Op::BuiltinCpu: push(Value::string(cpuName())); break;
        case Op::System: {
            Value command = pop();
            push(Value::string(runCommand(toString(command))));
            break;
        }
        case Op::ReadLine: {
            std::string line;
            if (std::getline(std::cin, line)) line += '\n';
            push(Value::string(std::move(line)));
            break;
        }
        case Op::StringStrip: {
            Value v = pop();
            push(Value::string(stripCopy(toString(v))));
            break;
        }
        case Op::StringStripLeft: {
            Value v = pop();
            push(Value::string(stripLeftCopy(toString(v))));
            break;
        }
        case Op::StringStripRight: {
            Value v = pop();
            push(Value::string(stripRightCopy(toString(v))));
            break;
        }
        case Op::StringToLower: {
            Value v = pop();
            push(Value::string(lowerCopy(toString(v))));
            break;
        }
        case Op::StringToUpper: {
            Value v = pop();
            push(Value::string(upperCopy(toString(v))));
            break;
        }
        case Op::StringChomp: {
            Value v = pop();
            push(Value::string(chompCopy(toString(v))));
            break;
        }
        }
    }
};

std::vector<std::uint8_t> readFileBytes(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    in.seekg(0, std::ios::end);
    std::streamoff n = in.tellg();
    if (n < 0) return {};
    in.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> data(static_cast<std::size_t>(n));
    in.read(reinterpret_cast<char*>(data.data()), n);
    if (!in) return {};
    return data;
}

std::string selfPath(const char* argv0) {
#ifdef _WIN32
    char buf[MAX_PATH];
    DWORD n = GetModuleFileNameA(nullptr, buf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) return std::string(buf, n);
#elif defined(__linux__)
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        return std::string(buf);
    }
#endif
    return argv0 ? std::string(argv0) : std::string();
}

void printVmHelp() {
    std::cout << "Djavi VM - executor de bytecode Djavi\n"
                 "Este executavel e a maquina virtual usada pelo compilador "
                 "djavi.\n"
                 "Para criar um programa, use: djavi arquivo.dj -o programa\n";
}

} // namespace

int main(int argc, char** argv) {
    std::string self = selfPath(argc > 0 ? argv[0] : nullptr);
    std::vector<std::uint8_t> data = readFileBytes(self);
    if (data.size() < djavi::bc::FOOTER_SIZE) {
        printVmHelp();
        return 0;
    }

    djavi::bc::Footer footer;
    const std::size_t footerPos = data.size() - djavi::bc::FOOTER_SIZE;
    if (!djavi::bc::decodeFooter(data.data() + footerPos, footer)) {
        printVmHelp();
        return 0;
    }

    if (footer.offset > data.size() ||
        footer.size > data.size() - footer.offset ||
        footer.offset + footer.size > footerPos) {
        std::cerr << "Erro: executavel Djavi corrompido.\n";
        return 1;
    }

    try {
        auto program = djavi::bc::deserialize(
            data.data() + static_cast<std::size_t>(footer.offset),
            static_cast<std::size_t>(footer.size));
        VM vm;
        return vm.run(program, argc, argv);
    } catch (const std::exception& e) {
        std::cerr << "Erro: " << e.what() << "\n";
        return 1;
    }
}
