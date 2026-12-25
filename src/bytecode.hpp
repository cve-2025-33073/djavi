// ============================================================================
//  Djavi - formato de bytecode compartilhado
//  Autor: JavaNunes Rosenberg <javanunes@gmail.com> - 05/12/2026 - GPLv2
//
//  O compilador Djavi gera bytecode e o anexa a uma copia do executavel
//  djavi-vm. Assim o compilador nunca chama g++/clang++ para produzir o
//  programa final: ele apenas monta um executavel autocontido.
// ============================================================================
#ifndef DJAVI_BYTECODE_HPP
#define DJAVI_BYTECODE_HPP

#include <array>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace djavi {
namespace bc {

constexpr char MAGIC[8] = {'D', 'J', 'A', 'V', 'I', 'B', 'C', '1'};
constexpr char FOOTER_MAGIC[8] = {'D', 'J', 'A', 'V', 'I', 'F', 'T', 'R'};
constexpr std::uint32_t VERSION = 1;
constexpr std::size_t FOOTER_SIZE = 32;

enum class Op : std::uint8_t {
    Nop = 0,
    Pop,
    Dup,
    LoadRef,

    PushNull,
    PushBool,
    PushInt,
    PushFloat,
    PushChar,
    PushStr,

    LoadLocal,
    StoreLocal,
    LoadLocalRef,
    BindLocalRef,
    LoadGlobal,
    StoreGlobal,
    LoadGlobalRef,

    MakeArray,
    IndexGet,
    IndexRef,
    Len,
    Copy,
    Assign,

    Add,
    Sub,
    Mul,
    Div,
    Mod,
    BitAnd,
    BitOr,
    BitXor,
    Shl,
    Shr,
    Neg,
    Not,
    BitNot,
    Concat,
    ToString,
    ToBool,

    Eq,
    Ne,
    Lt,
    Le,
    Gt,
    Ge,

    Jump,
    JumpIfFalse,
    JumpIfTrue,

    Call,
    Return,
    ArgCount,

    Write,
    Assert,

    BuiltinTime,
    BuiltinOs,
    BuiltinCpu,

    System,
    ReadLine,
    StringStrip,
    StringStripLeft,
    StringStripRight,
    StringToLower,
    StringToUpper,
    StringChomp,

    NewObject,
    Invoke,
    ObjectField,
    NativeCall,
    TryBegin,
    TryEnd,
    Throw,
    StringIndexOf,
    StringCanFind,
    StringReplace,
    ThreadSleep,
    ThreadStart,
    ThreadStop,
    AddrOf,
    Deref,
    DeleteRef,
    LoadLibrary,
    ForeignCall,
    BuiltinMe,
    JsonGet,
    JsonStatus,
    StringSubstring,
    StringCount,
    Exit,
    ToStringNum,
    MakeAssoc,
    IndexHas,
    IndexDel,
    StringLastIndexOf,
    StringSplit,
    ObjectFieldRef,
    SuperInit,
    SuperInvoke,
    QuanticAll,
    ToFifo,
    ToQuantic,
    JsonPut,
    JsonGetLocal,
};

struct FunctionInfo {
    std::string name;
    std::uint32_t paramCount = 0;
    std::uint32_t localCount = 0;
    std::vector<std::uint8_t> byRef;
    bool hasBody = false;
    bool isSafe = false;
    std::vector<std::uint8_t> code;
};

struct GlobalInfo {
    std::string name;
};

struct MethodInfo {
    std::string name;
    std::uint32_t arity = 0;
    std::uint32_t funcId = 0;
};

struct ClassInfo {
    std::string name;
    std::string base;
    std::vector<std::string> interfaces;
    std::vector<std::string> fields;
    std::vector<MethodInfo> methods;
    std::vector<MethodInfo> ctors;
};

struct Program {
    std::uint32_t entry = 0;
    bool entryPassArgs = false;
    std::vector<std::string> strings;
    std::vector<GlobalInfo> globals;
    std::vector<FunctionInfo> functions;
    std::vector<ClassInfo> classes;
};

struct Footer {
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
    std::uint32_t version = VERSION;
};

inline void putU8(std::vector<std::uint8_t>& out, std::uint8_t v) {
    out.push_back(v);
}

inline void putU32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(std::uint8_t((v >> (i * 8)) & 0xFF));
}

inline void putI32(std::vector<std::uint8_t>& out, std::int32_t v) {
    putU32(out, static_cast<std::uint32_t>(v));
}

inline void putU64(std::vector<std::uint8_t>& out, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) out.push_back(std::uint8_t((v >> (i * 8)) & 0xFF));
}

inline void putI64(std::vector<std::uint8_t>& out, std::int64_t v) {
    putU64(out, static_cast<std::uint64_t>(v));
}

inline void putF64(std::vector<std::uint8_t>& out, double v) {
    std::uint64_t bits = 0;
    std::memcpy(&bits, &v, sizeof(bits));
    putU64(out, bits);
}

inline void putStr(std::vector<std::uint8_t>& out, const std::string& s) {
    putU32(out, static_cast<std::uint32_t>(s.size()));
    out.insert(out.end(), s.begin(), s.end());
}

inline void putBytes(std::vector<std::uint8_t>& out,
                     const std::vector<std::uint8_t>& bytes) {
    putU32(out, static_cast<std::uint32_t>(bytes.size()));
    out.insert(out.end(), bytes.begin(), bytes.end());
}

class Reader {
public:
    Reader(const std::uint8_t* data, std::size_t size) : data_(data), size_(size) {}

    std::size_t pos() const { return pos_; }
    bool eof() const { return pos_ >= size_; }
    std::size_t remaining() const { return size_ - pos_; }

    std::uint8_t u8() {
        need(1);
        return data_[pos_++];
    }

    std::uint32_t u32() {
        need(4);
        std::uint32_t v = 0;
        for (int i = 0; i < 4; ++i)
            v |= static_cast<std::uint32_t>(data_[pos_++]) << (i * 8);
        return v;
    }

    std::int32_t i32() { return static_cast<std::int32_t>(u32()); }

    std::uint64_t u64() {
        need(8);
        std::uint64_t v = 0;
        for (int i = 0; i < 8; ++i)
            v |= static_cast<std::uint64_t>(data_[pos_++]) << (i * 8);
        return v;
    }

    std::int64_t i64() { return static_cast<std::int64_t>(u64()); }

    double f64() {
        std::uint64_t bits = u64();
        double v = 0;
        std::memcpy(&v, &bits, sizeof(v));
        return v;
    }

    std::string str() {
        std::uint32_t n = u32();
        need(n);
        std::string s(reinterpret_cast<const char*>(data_ + pos_), n);
        pos_ += n;
        return s;
    }

    std::vector<std::uint8_t> bytes() {
        std::uint32_t n = u32();
        need(n);
        std::vector<std::uint8_t> v(data_ + pos_, data_ + pos_ + n);
        pos_ += n;
        return v;
    }

    void expectMagic() {
        need(8);
        if (std::memcmp(data_ + pos_, MAGIC, 8) != 0)
            throw std::runtime_error("bytecode Djavi invalido");
        pos_ += 8;
    }

private:
    const std::uint8_t* data_;
    std::size_t size_;
    std::size_t pos_ = 0;

    void need(std::size_t n) {
        if (pos_ + n > size_)
            throw std::runtime_error("bytecode Djavi truncado");
    }
};

inline std::vector<std::uint8_t> serialize(const Program& p) {
    std::vector<std::uint8_t> out;
    out.insert(out.end(), MAGIC, MAGIC + 8);
    putU32(out, VERSION);
    putU32(out, p.entry);
    putU8(out, p.entryPassArgs ? 1 : 0);

    putU32(out, static_cast<std::uint32_t>(p.strings.size()));
    for (const auto& s : p.strings) putStr(out, s);

    putU32(out, static_cast<std::uint32_t>(p.globals.size()));
    for (const auto& g : p.globals) putStr(out, g.name);

    putU32(out, static_cast<std::uint32_t>(p.functions.size()));
    for (const auto& f : p.functions) {
        putStr(out, f.name);
        putU32(out, f.paramCount);
        putU32(out, f.localCount);
        putBytes(out, f.byRef);
        putU8(out, f.hasBody ? 1 : 0);
        putU8(out, f.isSafe ? 1 : 0);
        putBytes(out, f.code);
    }

    putU32(out, static_cast<std::uint32_t>(p.classes.size()));
    for (const auto& c : p.classes) {
        putStr(out, c.name);
        putStr(out, c.base);
        putU32(out, static_cast<std::uint32_t>(c.interfaces.size()));
        for (const auto& i : c.interfaces) putStr(out, i);
        putU32(out, static_cast<std::uint32_t>(c.fields.size()));
        for (const auto& f : c.fields) putStr(out, f);
        auto putMethods = [&](const std::vector<MethodInfo>& ms) {
            putU32(out, static_cast<std::uint32_t>(ms.size()));
            for (const auto& m : ms) {
                putStr(out, m.name);
                putU32(out, m.arity);
                putU32(out, m.funcId);
            }
        };
        putMethods(c.methods);
        putMethods(c.ctors);
    }
    return out;
}

inline Program deserialize(const std::uint8_t* data, std::size_t size) {
    Reader r(data, size);
    r.expectMagic();
    std::uint32_t version = r.u32();
    if (version != VERSION)
        throw std::runtime_error("versao de bytecode Djavi incompativel");

    Program p;
    p.entry = r.u32();
    p.entryPassArgs = r.u8() != 0;

    std::uint32_t stringCount = r.u32();
    p.strings.reserve(stringCount);
    for (std::uint32_t i = 0; i < stringCount; ++i) p.strings.push_back(r.str());

    std::uint32_t globalCount = r.u32();
    p.globals.reserve(globalCount);
    for (std::uint32_t i = 0; i < globalCount; ++i) {
        GlobalInfo g;
        g.name = r.str();
        p.globals.push_back(std::move(g));
    }

    std::uint32_t functionCount = r.u32();
    p.functions.reserve(functionCount);
    for (std::uint32_t i = 0; i < functionCount; ++i) {
        FunctionInfo f;
        f.name = r.str();
        f.paramCount = r.u32();
        f.localCount = r.u32();
        f.byRef = r.bytes();
        f.hasBody = r.u8() != 0;
        f.isSafe = r.u8() != 0;
        f.code = r.bytes();
        p.functions.push_back(std::move(f));
    }

    if (r.remaining() > 0) {
        std::uint32_t classCount = r.u32();
        p.classes.reserve(classCount);
        for (std::uint32_t i = 0; i < classCount; ++i) {
            ClassInfo c;
            c.name = r.str();
            c.base = r.str();
            std::uint32_t ic = r.u32();
            for (std::uint32_t j = 0; j < ic; ++j) c.interfaces.push_back(r.str());
            std::uint32_t fc = r.u32();
            for (std::uint32_t j = 0; j < fc; ++j) c.fields.push_back(r.str());
            auto readMethods = [&](std::vector<MethodInfo>& ms) {
                std::uint32_t mc = r.u32();
                for (std::uint32_t j = 0; j < mc; ++j) {
                    MethodInfo m;
                    m.name = r.str();
                    m.arity = r.u32();
                    m.funcId = r.u32();
                    ms.push_back(std::move(m));
                }
            };
            readMethods(c.methods);
            readMethods(c.ctors);
            p.classes.push_back(std::move(c));
        }
    }
    return p;
}

inline std::array<std::uint8_t, FOOTER_SIZE> encodeFooter(const Footer& f) {
    std::vector<std::uint8_t> out;
    out.insert(out.end(), FOOTER_MAGIC, FOOTER_MAGIC + 8);
    putU64(out, f.offset);
    putU64(out, f.size);
    putU32(out, f.version);
    putU32(out, 0);
    std::array<std::uint8_t, FOOTER_SIZE> a{};
    std::memcpy(a.data(), out.data(), FOOTER_SIZE);
    return a;
}

inline bool decodeFooter(const std::uint8_t* data, Footer& f) {
    if (std::memcmp(data, FOOTER_MAGIC, 8) != 0) return false;
    Reader r(data + 8, FOOTER_SIZE - 8);
    f.offset = r.u64();
    f.size = r.u64();
    f.version = r.u32();
    return f.version == VERSION;
}

} // namespace bc
} // namespace djavi

#endif // DJAVI_BYTECODE_HPP
