// ============================================================================
//  Djavi VM - executor de bytecode Djavi
//  Autor: JavaNunes Rosenberg <javanunes@gmail.com> - 05/12/2026 - GPLv2
//
//  Este executavel e embutido no compilador djavi. Ao compilar um programa
//  .dj, o Djavi copia estes bytes e anexa o bytecode, sem chamar g++/clang++.
// ============================================================================
#include "bytecode.hpp"
#include "webapi.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>
#include <thread>
#include <chrono>
#include <atomic>
#include <mutex>
#include <random>
#include <array>
#include <unordered_map>
#include <cstdint>

#ifndef _WIN32
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#include <dlfcn.h>
#define DJAVI_POPEN popen
#define DJAVI_PCLOSE pclose
#define DJAVI_SOCKET int
#define DJAVI_INVALID_SOCKET (-1)
#else
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#define DJAVI_POPEN _popen
#define DJAVI_PCLOSE _pclose
#define DJAVI_SOCKET SOCKET
#define DJAVI_INVALID_SOCKET INVALID_SOCKET
#endif

namespace {

using djavi::bc::Op;

// Caminho absoluto do executavel atual (comando interno __me__).
std::string g_selfPath;

// Contexto da requisicao web em andamento (nulo fora do modo web).
djavi::WebRequest* g_web = nullptr;
thread_local bool g_djaviSafe = false;

struct SafeFlagGuard {
    bool previous;
    explicit SafeFlagGuard(bool enabled) : previous(g_djaviSafe) {
        g_djaviSafe = enabled;
    }
    ~SafeFlagGuard() { g_djaviSafe = previous; }
};

struct Value;
using Cell = std::shared_ptr<Value>;

struct VmException : std::exception {
    std::string message;
    explicit VmException(std::string msg) : message(std::move(msg)) {}
    const char* what() const noexcept override { return message.c_str(); }
};

struct Array {
    std::vector<Cell> items;
};

struct AssocArray {
    std::vector<std::string> order;
    std::unordered_map<std::string, Cell> items;
};

struct Object {
    std::string type;
    std::string message;
    std::string path;
    std::string mode;
    std::string host;
    std::int64_t port = 0;
    std::shared_ptr<std::fstream> stream;
    DJAVI_SOCKET fd = DJAVI_INVALID_SOCKET;
    DJAVI_SOCKET listenFd = DJAVI_INVALID_SOCKET;
    bool closed = false;
    void* nativeHandle = nullptr;
    // MySQL
    std::string dbUser;
    std::string dbPass;
    std::string dbName;
    bool mysqlConnected = false;
    bool mysqlQueried = false;
    std::int64_t mysqlAffected = 0;
    std::vector<std::vector<std::pair<std::string, std::string>>> mysqlRows;
    std::size_t mysqlCursor = 0;
    std::vector<std::string> mysqlCols;
    // Samba
    std::string smbUser;
    std::string smbPass;
    bool smbConnected = false;
    // Properties (arquivos no estilo /etc/samba/smb.conf)
    struct PropLine {
        enum class Kind { Section, Property, Other } kind = Kind::Other;
        std::string section;
        std::string key;
        std::string value;
        std::string raw;
    };
    std::vector<PropLine> propLines;
    // user-defined class instance
    std::string className;
    std::unordered_map<std::string, Cell> fields;

    ~Object() {
        if (stream) stream->close();
#ifdef _WIN32
        if (fd != DJAVI_INVALID_SOCKET) closesocket(fd);
        if (listenFd != DJAVI_INVALID_SOCKET) closesocket(listenFd);
        if (nativeHandle) FreeLibrary(static_cast<HMODULE>(nativeHandle));
#else
        if (fd != DJAVI_INVALID_SOCKET) ::close(fd);
        if (listenFd != DJAVI_INVALID_SOCKET) ::close(listenFd);
        if (nativeHandle) dlclose(nativeHandle);
#endif
    }
};
using ObjectPtr = std::shared_ptr<Object>;

struct FifoState {
    std::string data;
};
struct QuanticState {
    std::int8_t state = 2; // 0=false,1=true,2=all
    std::int8_t first = -1;
    std::uint32_t obs = 0;
    std::uint64_t lastTick = 0;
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
        Object,
        Ref,
        Pointer,
        Deleted,
        AssocArray,
        Fifo,
        Quantic
    };

    Kind kind = Kind::Null;
    bool b = false;
    std::int64_t i = 0;
    double f = 0.0;
    std::uint32_t c = 0;
    // Codigo HTTP associado a um valor vindo de getJson() (0 se nao houver).
    std::int64_t status = 0;
    std::string s;
    std::shared_ptr<Array> arr;
    std::shared_ptr<AssocArray> aarr;
    ObjectPtr obj;
    Cell ref;
    std::shared_ptr<FifoState> fifo;
    std::shared_ptr<QuanticState> q;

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

    static Value assoc(std::shared_ptr<AssocArray> v) {
        Value x;
        x.kind = Kind::AssocArray;
        x.aarr = std::move(v);
        return x;
    }

    static Value object(ObjectPtr v) {
        Value x;
        x.kind = Kind::Object;
        x.obj = std::move(v);
        return x;
    }

    static Value reference(Cell v) {
        Value x;
        x.kind = Kind::Ref;
        x.ref = std::move(v);
        return x;
    }

    static Value pointer(Cell v) {
        Value x;
        x.kind = Kind::Pointer;
        x.ref = std::move(v);
        return x;
    }

    static Value deleted() {
        Value x;
        x.kind = Kind::Deleted;
        return x;
    }

    static Value makeFifo(const std::string& v) {
        Value x;
        x.kind = Kind::Fifo;
        x.fifo = std::make_shared<FifoState>();
        x.fifo->data = v;
        return x;
    }

    static Value quantic(int state) {
        Value x;
        x.kind = Kind::Quantic;
        x.q = std::make_shared<QuanticState>();
        x.q->state = static_cast<std::int8_t>(state);
        x.q->first = -1;
        x.q->obs = 0;
        return x;
    }
};

Cell makeCell(Value v) { return std::make_shared<Value>(std::move(v)); }

[[noreturn]] void runtimeError(const std::string& msg) {
    throw VmException(msg);
}

const Value& deref(const Value& v) {
    const Value* p = &v;
    while (p->kind == Value::Kind::Ref) {
        if (!p->ref) runtimeError("referencia invalida");
        p = p->ref.get();
    }
    if (p->kind == Value::Kind::Deleted)
        runtimeError("Amiguinho(a), você fez merda com um ponteiro! Evite usar isso, você não está em 1980!");
    return *p;
}

Value derefCopy(const Value& v) {
    const Value& r = deref(v);
    return r;
}


Value deepCopy(const Value& v) {
    const Value& r = deref(v);
    if (r.kind == Value::Kind::Array) {
        auto out = std::make_shared<Array>();
        out->items.reserve(r.arr->items.size());
        for (const auto& item : r.arr->items)
            out->items.push_back(makeCell(deepCopy(*item)));
        return Value::array(std::move(out));
    }
    if (r.kind == Value::Kind::AssocArray) {
        auto out = std::make_shared<AssocArray>();
        out->order = r.aarr->order;
        for (const auto& k : out->order) {
            auto it = r.aarr->items.find(k);
            if (it != r.aarr->items.end())
                out->items[k] = makeCell(deepCopy(*it->second));
        }
        return Value::assoc(std::move(out));
    }
    return r;
}

Value normalize(const Value& v) { return derefCopy(v); }

static constexpr const char* FIFO_OVERFLOW =
    "Você estorou uma varíavel fifo, ela recebeu mais do que aguenta! Trate isso!";

std::string quanticName(std::int8_t s) {
    if (s == 0) return "false";
    if (s == 1) return "true";
    return "all";
}

static std::mt19937& rng() {
    static thread_local std::mt19937 gen((std::random_device())());
    return gen;
}

static std::uint64_t nowNs() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
}

void quanticMaybeDrift(QuanticState& q) {
    std::uint64_t t = nowNs();
    if (q.lastTick == 0) { q.lastTick = t; return; }
    std::uint64_t dt = t - q.lastTick;
    std::uint64_t window = 200000000ULL + static_cast<std::uint64_t>(q.obs) * 300000000ULL;
    if (dt < window) return;
    q.lastTick = t;
    std::uniform_int_distribution<int> d(0, static_cast<int>(q.obs + 3));
    if (d(rng()) == 0) {
        std::uniform_int_distribution<int> d3(0, 2);
        q.state = static_cast<std::int8_t>(d3(rng()));
    }
}

int quanticObserve(Value& v) {
    if (!v.q) v.q = std::make_shared<QuanticState>();
    QuanticState& q = *v.q;
    quanticMaybeDrift(q);
    if (q.obs == 0) {
        if (q.state == 2) {
            std::uniform_int_distribution<int> d(0, 2);
            q.state = static_cast<std::int8_t>(d(rng()));
        }
        q.first = q.state;
        q.obs = 1;
        q.lastTick = nowNs();
        return q.state;
    }
    std::uniform_int_distribution<int> d(0, static_cast<int>(q.obs + 3));
    int r = d(rng());
    q.obs++;
    if (r < static_cast<int>(q.obs)) {
        q.state = q.first;
    } else {
        std::uniform_int_distribution<int> d3(0, 2);
        q.state = static_cast<std::int8_t>(d3(rng()));
    }
    q.lastTick = nowNs();
    return q.state;
}

int quanticObserveCopy(const Value& v0) {
    Value& v = const_cast<Value&>(v0);
    return quanticObserve(v);
}

int quanticCurrent(const Value& v) {
    if (!v.q) return 2;
    QuanticState& q = *v.q;
    quanticMaybeDrift(q);
    return q.state;
}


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
    case Value::Kind::AssocArray: return r.aarr && !r.aarr->items.empty();
    case Value::Kind::Object: return r.obj != nullptr;
    case Value::Kind::Pointer: return r.ref != nullptr;
    case Value::Kind::Deleted: return false;
    case Value::Kind::Ref: return false;
    case Value::Kind::Fifo: return r.fifo && !r.fifo->data.empty();
    case Value::Kind::Quantic: {
        int st = quanticObserveCopy(r);
        return st == 1 || st == 2; // true or all
    }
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
    case Value::Kind::Fifo: {
        if (!r.fifo) return "";
        return r.fifo->data;
    }
    case Value::Kind::Quantic: {
        int st = quanticObserveCopy(r);
        return quanticName(static_cast<std::int8_t>(st));
    }
    case Value::Kind::Array: {
        std::string out = "[";
        for (std::size_t i = 0; i < r.arr->items.size(); ++i) {
            if (i) out += ", ";
            out += toString(*r.arr->items[i]);
        }
        out += "]";
        return out;
    }
    case Value::Kind::AssocArray: {
        std::string out = "[";
        for (std::size_t i = 0; i < r.aarr->order.size(); ++i) {
            if (i) out += ", ";
            const std::string& k = r.aarr->order[i];
            out += "\"" + k + "\":";
            auto it = r.aarr->items.find(k);
            out += (it == r.aarr->items.end()) ? "null" : toString(*it->second);
        }
        out += "]";
        return out;
    }
    case Value::Kind::Object: {
        if (!r.obj) return "null";
        if (r.obj->type == "Exception") return r.obj->message;
        if (r.obj->type == "File")
            return "File(" + r.obj->path + ")";
        if (r.obj->type == "TcpSocket")
            return "TcpSocket(" + r.obj->host + ":" +
                   std::to_string(r.obj->port) + ")";
        if (r.obj->type == "Library")
            return "Library(" + r.obj->path + ")";
        if (r.obj->type == "MySQL")
            return "MySQL(" + r.obj->host + ")";
        if (r.obj->type == "Samba")
            return "Samba(" + r.obj->host + ")";
        return r.obj->type;
    }
    case Value::Kind::Ref: return toString(*r.ref);
    case Value::Kind::Pointer: {
        std::ostringstream os;
        os << "0x" << std::hex << reinterpret_cast<std::uintptr_t>(r.ref.get());
        return os.str();
    }
    case Value::Kind::Deleted: return "<deleted>";
    }
    return "";
}

bool isNumericValue(const Value& v) {
    const Value& r = deref(v);
    return r.kind == Value::Kind::Int || r.kind == Value::Kind::Float ||
           r.kind == Value::Kind::Bool || r.kind == Value::Kind::Char;
}

std::int64_t stringCharCount(const std::string& s) {
    return static_cast<std::int64_t>(s.size());
}

void substringBounds(const std::string& s, std::int64_t start, std::int64_t end,
                     std::size_t& a, std::size_t& b) {
    std::int64_t len = stringCharCount(s);
    if (start < 0 || start >= len)
        runtimeError("Ei cara! Você está tentando começar ler de um lugar que não existe nessa string! Você tá doido? Parece gente doida mexendo com ponteiro de C!");
    if (end >= len)
        runtimeError("Ei cara! Você está tentendo ver caracter onde já não existe mais nada! parece programador doido mexendo com ponteiro de C!");
    if (end < start)
        runtimeError("Ei cara! Você está tentendo ver caracter onde já não existe mais nada! parece programador doido mexendo com ponteiro de C!");
    a = static_cast<std::size_t>(start);
    b = static_cast<std::size_t>(end) + 1; // inclusivo
}

std::string djSubstring(const std::string& s, std::int64_t start, std::int64_t end) {
    std::size_t a = 0, b = 0;
    substringBounds(s, start, end, a, b);
    return s.substr(a, b - a);
}

std::int64_t djCount(const std::string& text, const std::string& needle) {
    if (needle.empty()) return static_cast<std::int64_t>(text.size() + 1);
    std::int64_t n = 0;
    std::size_t pos = 0;
    while (true) {
        std::size_t found = text.find(needle, pos);
        if (found == std::string::npos) break;
        ++n;
        pos = found + needle.size();
    }
    return n;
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

static std::string assocKeyString(const Value& v) {
    const Value& r = deref(v);
    if (r.kind == Value::Kind::String) return r.s;
    if (isIntegral(r)) return std::to_string(asInt(r));
    if (r.kind == Value::Kind::Float) return formatFloat(r.f);
    if (r.kind == Value::Kind::Bool) return r.b ? "true" : "false";
    if (r.kind == Value::Kind::Char) return std::string(1, static_cast<char>(r.c));
    if (r.kind == Value::Kind::Null) return "null";
    runtimeError("chave de array associativo precisa ser texto ou numero");
}


int requireIndex(const Value& v) {
    if (!isIntegral(v))
        runtimeError("indice de vetor precisa ser inteiro");
    std::int64_t i = asInt(v);
    if (i < 0 || i > std::numeric_limits<int>::max())
        runtimeError("indice de vetor fora dos limites");
    return static_cast<int>(i);
}


static bool quanticEqualsConst(const Value& q, const Value& other) {
    // comparacao observa/le o valor quantico, mas "all" casa com true e false.
    const Value& r = deref(q);
    const Value& o = deref(other);
    // aplica drift/observacao
    int qs = quanticCurrent(r);
    // conta observacao (estabiliza) sem destruir semantica de all
    if (r.q) {
        QuanticState& st = *r.q;
        if (st.obs == 0) {
            if (st.state == 2) {
                st.first = 2; // primeiro observado foi all
            } else {
                st.first = st.state;
            }
            st.obs = 1;
            st.lastTick = nowNs();
        } else {
            // observacao extra tende ao primeiro
            std::uniform_int_distribution<int> d(0, static_cast<int>(st.obs + 3));
            int rr = d(rng());
            st.obs++;
            if (rr >= static_cast<int>(st.obs)) {
                std::uniform_int_distribution<int> d3(0, 2);
                st.state = static_cast<std::int8_t>(d3(rng()));
            } else {
                st.state = st.first;
            }
            st.lastTick = nowNs();
        }
        qs = st.state;
    }
    if (o.kind == Value::Kind::Quantic) {
        int os = quanticCurrent(o);
        if (qs == 2 || os == 2) return true;
        return qs == os;
    }
    if (o.kind == Value::Kind::Bool) {
        if (qs == 2) return true; // all == true e all == false
        return (qs == 1) == o.b;
    }
    if (isNumeric(o)) {
        if (qs == 2) return (asInt(o) == 0 || asInt(o) == 1);
        return asInt(o) == (qs == 1 ? 1 : 0);
    }
    return false;
}

bool equalValues(const Value& a, const Value& b) {
    const Value& x = deref(a);
    const Value& y = deref(b);
    if (x.kind == Value::Kind::Quantic || y.kind == Value::Kind::Quantic) {
        if (x.kind == Value::Kind::Quantic) return quanticEqualsConst(x, y);
        return quanticEqualsConst(y, x);
    }
    if (x.kind == Value::Kind::Fifo || y.kind == Value::Kind::Fifo) {
        auto fstr = [](const Value& v)->std::string { return v.fifo ? v.fifo->data : std::string(); };
        if (x.kind == Value::Kind::Fifo && y.kind == Value::Kind::Fifo)
            return fstr(x) == fstr(y);
        if (x.kind == Value::Kind::Fifo) return fstr(x) == toString(y);
        return fstr(y) == toString(x);
    }
    if (isNumeric(x) && isNumeric(y)) {
        if (isIntegral(x) && isIntegral(y)) return asInt(x) == asInt(y);
        return asFloat(x) == asFloat(y);
    }
    if (x.kind == Value::Kind::String && y.kind == Value::Kind::String)
        return x.s == y.s;
    if (x.kind == Value::Kind::Null && y.kind == Value::Kind::Null) return true;
    if (x.kind == Value::Kind::Array && y.kind == Value::Kind::Array)
        return x.arr == y.arr;
    if (x.kind == Value::Kind::Object && y.kind == Value::Kind::Object)
        return x.obj == y.obj;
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
    // system() devolve apenas a saida padrao e nunca imprime nada na tela.
    // Redirecionar o stderr evita mensagens como "sh: 1: ... not found"
    // quando o comando pedido nao existe.
#ifdef _WIN32
    std::string full = command + " 2>NUL";
#else
    std::string full = command + " 2>/dev/null";
#endif
    FILE* pipe = DJAVI_POPEN(full.c_str(), "r");
    if (!pipe) return "";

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


namespace fs = std::filesystem;

void checkArgs(const std::vector<Value>& args, std::size_t minCount,
               std::size_t maxCount, const std::string& name) {
    if (args.size() < minCount || args.size() > maxCount)
        runtimeError("o metodo/funcao '" + name + "' espera entre " +
                     std::to_string(minCount) + " e " +
                     std::to_string(maxCount) + " argumento(s)");
}

std::string argString(const std::vector<Value>& args, std::size_t i,
                      const std::string& name) {
    if (i >= args.size()) runtimeError("faltou argumento para '" + name + "'");
    return toString(args[i]);
}

std::int64_t argInt(const std::vector<Value>& args, std::size_t i,
                    const std::string& name) {
    if (i >= args.size()) runtimeError("faltou argumento para '" + name + "'");
    return asInt(args[i]);
}

Object& requireObject(const Value& v, const std::string& /*expected*/) {
    const Value& r = deref(v);
    if (r.kind != Value::Kind::Object || !r.obj)
        runtimeError("Erro de interpolação quântica: Você tentou chamar um método ou objeto quântico, algo que não existe mas existe ao mesmo tempo em sua mente e não na hora em que eu fui medir ou usar!");
    return *r.obj;
}

std::string readWholeFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        runtimeError("nao consegui abrir o arquivo '" + path + "' para leitura");
    std::ostringstream ss;
    ss << in.rdbuf();
    if (!in && !in.eof())
        runtimeError("falha ao ler o arquivo '" + path + "'");
    return ss.str();
}

void writeWholeFile(const std::string& path, const std::string& data,
                    bool append) {
    std::ios::openmode mode = std::ios::binary | std::ios::out;
    mode |= append ? std::ios::app : std::ios::trunc;
    std::ofstream out(path, mode);
    if (!out)
        runtimeError("nao consegui abrir o arquivo '" + path + "' para escrita");
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    if (!out)
        runtimeError("falha ao escrever no arquivo '" + path + "'");
}

ObjectPtr makeException(const std::string& message) {
    auto obj = std::make_shared<Object>();
    obj->type = "Exception";
    obj->message = message;
    return obj;
}

void closeObject(Object& obj) {
    if (obj.stream) obj.stream->close();
#ifdef _WIN32
    if (obj.fd != DJAVI_INVALID_SOCKET) closesocket(obj.fd);
    if (obj.listenFd != DJAVI_INVALID_SOCKET) closesocket(obj.listenFd);
#else
    if (obj.fd != DJAVI_INVALID_SOCKET) ::close(obj.fd);
    if (obj.listenFd != DJAVI_INVALID_SOCKET) ::close(obj.listenFd);
#endif
    obj.fd = DJAVI_INVALID_SOCKET;
    obj.listenFd = DJAVI_INVALID_SOCKET;
    obj.closed = true;
}

void ensureOpenStream(Object& obj) {
    if (!obj.stream || !obj.stream->is_open() || obj.closed)
        runtimeError("o arquivo '" + obj.path + "' ja esta fechado");
}

void ensureNetwork() {
#ifdef _WIN32
    static bool started = false;
    if (!started) {
        WSADATA wsa;
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0)
            runtimeError("nao consegui iniciar o suporte a sockets no Windows");
        started = true;
    }
#endif
}

bool socketInterrupted() {
#ifdef _WIN32
    return WSAGetLastError() == WSAEINTR;
#else
    return errno == EINTR;
#endif
}

std::string socketErrorText() {
#ifdef _WIN32
    return "codigo " + std::to_string(WSAGetLastError());
#else
    return std::strerror(errno);
#endif
}

// ---------------------------------------------------------------------------
// getJson(): cliente HTTP(S) minimo, leitor de JSON e navegacao por caminho.
// Caminhos usam pontos e indices, por exemplo "root.casadocom.bolsas[1].nome".
// ---------------------------------------------------------------------------
struct HttpResponse {
    int status = 0;
    std::string body;
};

std::string shellQuoteArg(const std::string& s) {
#ifdef _WIN32
    std::string r = "\"";
    for (char c : s) {
        if (c == '"') r += "\\\"";
        else r += c;
    }
    r += "\"";
    return r;
#else
    std::string r = "'";
    for (char c : s) {
        if (c == '\'') r += "'\\''";
        else r += c;
    }
    r += "'";
    return r;
#endif
}

bool parseUrl(const std::string& url, std::string& scheme, std::string& host,
              int& port, std::string& path) {
    std::size_t p = url.find("://");
    if (p == std::string::npos) return false;
    scheme = lowerCopy(url.substr(0, p));
    std::size_t start = p + 3;
    std::size_t slash = url.find('/', start);
    std::string authority =
        slash == std::string::npos ? url.substr(start)
                                   : url.substr(start, slash - start);
    path = slash == std::string::npos ? "/" : url.substr(slash);
    if (authority.empty()) return false;

    std::size_t at = authority.rfind('@');
    if (at != std::string::npos) authority = authority.substr(at + 1);

    port = 0;
    if (!authority.empty() && authority[0] == '[') {
        std::size_t close = authority.find(']');
        if (close == std::string::npos) return false;
        host = authority.substr(1, close - 1);
        if (close + 1 < authority.size() && authority[close + 1] == ':')
            port = std::atoi(authority.c_str() + close + 2);
    } else {
        std::size_t colon = authority.rfind(':');
        if (colon != std::string::npos) {
            host = authority.substr(0, colon);
            port = std::atoi(authority.c_str() + colon + 1);
        } else {
            host = authority;
        }
    }
    if (host.empty()) return false;
    if (port == 0) port = (scheme == "https") ? 443 : 80;
    if (path.empty()) path = "/";
    return scheme == "http" || scheme == "https";
}

std::string decodeChunked(const std::string& in) {
    std::string out;
    std::size_t i = 0;
    while (i < in.size()) {
        std::size_t lineEnd = in.find("\r\n", i);
        if (lineEnd == std::string::npos) break;
        std::string hex = stripCopy(in.substr(i, lineEnd - i));
        std::size_t semi = hex.find(';');
        if (semi != std::string::npos) hex = hex.substr(0, semi);
        if (hex.empty()) break;
        char* end = nullptr;
        unsigned long n = std::strtoul(hex.c_str(), &end, 16);
        if (end == hex.c_str()) break;
        i = lineEnd + 2;
        if (n == 0) break;
        if (i + n > in.size()) n = in.size() - i;
        out.append(in, i, n);
        i += n;
        if (i + 1 < in.size() && in[i] == '\r' && in[i + 1] == '\n') i += 2;
    }
    return out;
}

HttpResponse httpGetPlain(const std::string& host, int port,
                          const std::string& path) {
    ensureNetwork();
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* found = nullptr;
    std::string portStr = std::to_string(port);
    int rc = getaddrinfo(host.c_str(), portStr.c_str(), &hints, &found);
    if (rc != 0)
        runtimeError("getJson: nao consegui resolver o host '" + host + "': " +
                     gai_strerror(rc));

    DJAVI_SOCKET s = DJAVI_INVALID_SOCKET;
    for (addrinfo* a = found; a; a = a->ai_next) {
        DJAVI_SOCKET cand =
            ::socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (cand == DJAVI_INVALID_SOCKET) continue;
        if (::connect(cand, a->ai_addr, static_cast<int>(a->ai_addrlen)) == 0) {
            s = cand;
            break;
        }
#ifdef _WIN32
        closesocket(cand);
#else
        ::close(cand);
#endif
    }
    freeaddrinfo(found);
    if (s == DJAVI_INVALID_SOCKET)
        runtimeError("getJson: nao consegui conectar em '" + host + ":" +
                     portStr + "'");

    bool ipv6 = host.find(':') != std::string::npos;
    std::string request = "GET " + path + " HTTP/1.1\r\nHost: ";
    request += ipv6 ? "[" + host + "]" : host;
    if ((port != 80 && port != 443) || ipv6)
        request += ":" + portStr;
    request += "\r\nUser-Agent: Djavi\r\nAccept: application/json\r\n"
               "Connection: close\r\n\r\n";

    const char* p = request.data();
    std::size_t left = request.size();
    while (left > 0) {
        int chunk = static_cast<int>(std::min<std::size_t>(left, 1 << 20));
        int n = static_cast<int>(::send(s, p, chunk, 0));
        if (n <= 0) {
            if (n < 0 && socketInterrupted()) continue;
#ifdef _WIN32
            closesocket(s);
#else
            ::close(s);
#endif
            runtimeError("getJson: falha ao enviar a requisicao: " +
                         socketErrorText());
        }
        p += n;
        left -= static_cast<std::size_t>(n);
    }
#ifdef _WIN32
    shutdown(s, SD_SEND);
#else
    shutdown(s, SHUT_WR);
#endif

    std::string raw;
    char buf[4096];
    for (;;) {
        int n = static_cast<int>(::recv(s, buf, sizeof(buf), 0));
        if (n > 0) {
            raw.append(buf, static_cast<std::size_t>(n));
            if (g_djaviSafe && raw.size() > 50 * 1024 * 1024) {
#ifdef _WIN32
                closesocket(s);
#else
                ::close(s);
#endif
                runtimeError("Modo @safe: getJson() buffer excedeu o limite de 50 megabytes (recebido: " +
                             std::to_string(raw.size()) + " bytes).");
            }
        } else if (n == 0) {
            break;
        } else if (socketInterrupted()) {
            continue;
        } else {
#ifdef _WIN32
            closesocket(s);
#else
            ::close(s);
#endif
            runtimeError("getJson: falha ao receber a resposta: " +
                         socketErrorText());
        }
    }
#ifdef _WIN32
    closesocket(s);
#else
    ::close(s);
#endif

    HttpResponse resp;
    std::size_t headerEnd = raw.find("\r\n\r\n");
    std::string head =
        headerEnd == std::string::npos ? raw : raw.substr(0, headerEnd);
    std::string body =
        headerEnd == std::string::npos ? std::string() : raw.substr(headerEnd + 4);

    std::size_t sp = head.find(' ');
    if (sp != std::string::npos) resp.status = std::atoi(head.c_str() + sp + 1);
    if (lowerCopy(head).find("transfer-encoding: chunked") != std::string::npos)
        body = decodeChunked(body);
    resp.body = std::move(body);
    return resp;
}

HttpResponse httpsGetCurl(const std::string& url) {
    HttpResponse resp;
    const std::string marker = "__DJAVI_STATUS_MARKER__";
#ifdef _WIN32
    std::string cmd = "curl -sS -L --max-time 60 -w \"" + marker +
                      "%{http_code}\" " + shellQuoteArg(url) + " 2>NUL";
#else
    std::string cmd = "curl -sS -L --max-time 60 -w '" + marker +
                      "%{http_code}' " + shellQuoteArg(url) + " 2>/dev/null";
#endif
    FILE* pipe = DJAVI_POPEN(cmd.c_str(), "r");
    if (!pipe) return resp;

    std::string out;
    char buf[4096];
    while (std::fgets(buf, sizeof(buf), pipe)) {
        out += buf;
        if (g_djaviSafe && out.size() > 50 * 1024 * 1024) {
            DJAVI_PCLOSE(pipe);
            runtimeError("Modo @safe: getJson() buffer excedeu o limite de 50 megabytes (recebido: " +
                         std::to_string(out.size()) + " bytes).");
        }
    }
    DJAVI_PCLOSE(pipe);

    std::size_t p = out.rfind(marker);
    if (p == std::string::npos) return resp;
    resp.status = std::atoi(out.c_str() + p + marker.size());
    resp.body = out.substr(0, p);
    return resp;
}

struct JVal {
    enum class T { Null, Bool, Num, Str, Arr, Obj } t = T::Null;
    bool b = false;
    std::string text;
    std::vector<JVal> arr;
    std::vector<std::pair<std::string, JVal>> obj;
};

void appendUtf8(std::string& out, unsigned cp) {
    if (cp <= 0x7F) {
        out += static_cast<char>(cp);
    } else if (cp <= 0x7FF) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp <= 0xFFFF) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

class JsonParser {
public:
    explicit JsonParser(const std::string& s) : s_(s) {}

    JVal parse() {
        skipWs();
        JVal v = value();
        skipWs();
        if (pos_ != s_.size()) fail("sobrou texto depois do valor principal");
        return v;
    }

private:
    const std::string& s_;
    std::size_t pos_ = 0;

    [[noreturn]] void fail(const std::string& msg) const {
        runtimeError("JSON invalido: " + msg);
    }

    char peek() const { return pos_ < s_.size() ? s_[pos_] : '\0'; }

    char get() {
        if (pos_ >= s_.size()) fail("fim inesperado do texto");
        return s_[pos_++];
    }

    void expect(char c) {
        if (get() != c) fail(std::string("esperava '") + c + "'");
    }

    void skipWs() {
        while (pos_ < s_.size() &&
               std::isspace(static_cast<unsigned char>(s_[pos_])))
            ++pos_;
    }

    static int hexDigit(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    unsigned hex4() {
        unsigned v = 0;
        for (int i = 0; i < 4; ++i) {
            int d = hexDigit(get());
            if (d < 0) fail("escape \\u invalido");
            v = v * 16 + static_cast<unsigned>(d);
        }
        return v;
    }

    std::string stringValue() {
        expect('"');
        std::string out;
        for (;;) {
            if (pos_ >= s_.size()) fail("texto sem aspas de fechamento");
            char c = get();
            if (c == '"') break;
            if (c != '\\') {
                out += c;
                continue;
            }
            char e = get();
            switch (e) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                unsigned cp = hex4();
                if (cp >= 0xD800 && cp <= 0xDBFF && pos_ + 1 < s_.size() &&
                    s_[pos_] == '\\' && s_[pos_ + 1] == 'u') {
                    pos_ += 2;
                    unsigned lo = hex4();
                    if (lo >= 0xDC00 && lo <= 0xDFFF)
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    else
                        cp = 0xFFFD;
                }
                appendUtf8(out, cp);
                break;
            }
            default: fail("escape invalido no texto");
            }
        }
        return out;
    }

    JVal value() {
        skipWs();
        char c = peek();
        if (c == '{') return object();
        if (c == '[') return array();
        if (c == '"') {
            JVal v;
            v.t = JVal::T::Str;
            v.text = stringValue();
            return v;
        }
        if (c == 't' || c == 'f' || c == 'n') return literal();
        JVal v;
        v.t = JVal::T::Num;
        v.text = number();
        return v;
    }

    JVal literal() {
        JVal v;
        if (s_.compare(pos_, 4, "true") == 0) {
            pos_ += 4;
            v.t = JVal::T::Bool;
            v.b = true;
            return v;
        }
        if (s_.compare(pos_, 5, "false") == 0) {
            pos_ += 5;
            v.t = JVal::T::Bool;
            v.b = false;
            return v;
        }
        if (s_.compare(pos_, 4, "null") == 0) {
            pos_ += 4;
            v.t = JVal::T::Null;
            return v;
        }
        fail("valor desconhecido");
    }

    std::string number() {
        std::size_t start = pos_;
        bool hasDigit = false;
        if (peek() == '-') ++pos_;
        while (pos_ < s_.size() &&
               std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
            ++pos_;
            hasDigit = true;
        }
        if (peek() == '.') {
            ++pos_;
            while (pos_ < s_.size() &&
                   std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
                ++pos_;
                hasDigit = true;
            }
        }
        if (peek() == 'e' || peek() == 'E') {
            ++pos_;
            if (peek() == '+' || peek() == '-') ++pos_;
            bool expDigit = false;
            while (pos_ < s_.size() &&
                   std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
                ++pos_;
                expDigit = true;
            }
            if (!expDigit) fail("expoente incompleto no numero");
        }
        if (!hasDigit) fail("numero invalido");
        return s_.substr(start, pos_ - start);
    }

    JVal object() {
        JVal v;
        v.t = JVal::T::Obj;
        expect('{');
        skipWs();
        if (peek() == '}') {
            get();
            return v;
        }
        for (;;) {
            skipWs();
            if (peek() != '"') fail("esperava nome de campo entre aspas");
            std::string key = stringValue();
            skipWs();
            expect(':');
            JVal item = value();
            v.obj.emplace_back(std::move(key), std::move(item));
            skipWs();
            char c = get();
            if (c == '}') break;
            if (c != ',') fail("esperava ',' ou '}' no objeto");
        }
        return v;
    }

    JVal array() {
        JVal v;
        v.t = JVal::T::Arr;
        expect('[');
        skipWs();
        if (peek() == ']') {
            get();
            return v;
        }
        for (;;) {
            v.arr.push_back(value());
            skipWs();
            char c = get();
            if (c == ']') break;
            if (c != ',') fail("esperava ',' ou ']' no vetor");
        }
        return v;
    }
};

std::string jsonEscape(const std::string& s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                out += buf;
            } else {
                out += static_cast<char>(c);
            }
        }
    }
    out += '"';
    return out;
}

std::string jsonFormat(const JVal& v) {
    switch (v.t) {
    case JVal::T::Null: return "null";
    case JVal::T::Bool: return v.b ? "true" : "false";
    case JVal::T::Num: return v.text;
    case JVal::T::Str: return jsonEscape(v.text);
    case JVal::T::Arr: {
        std::string out = "[";
        for (std::size_t i = 0; i < v.arr.size(); ++i) {
            if (i) out += ",";
            out += jsonFormat(v.arr[i]);
        }
        out += "]";
        return out;
    }
    case JVal::T::Obj: {
        std::string out = "{";
        for (std::size_t i = 0; i < v.obj.size(); ++i) {
            if (i) out += ",";
            out += jsonEscape(v.obj[i].first);
            out += ":";
            out += jsonFormat(v.obj[i].second);
        }
        out += "}";
        return out;
    }
    }
    return "null";
}

std::string jsonScalarText(const JVal& v) {
    switch (v.t) {
    case JVal::T::Str:
    case JVal::T::Num: return v.text;
    case JVal::T::Bool: return v.b ? "true" : "false";
    case JVal::T::Null: return "null";
    default: return jsonFormat(v);
    }
}

const JVal* jsonChild(const JVal& v, const std::string& key) {
    if (v.t != JVal::T::Obj) return nullptr;
    for (const auto& kv : v.obj)
        if (kv.first == key) return &kv.second;
    return nullptr;
}


HttpResponse httpPostPlain(const std::string& host, int port,
                           const std::string& path, const std::string& body) {
    ensureNetwork();
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* found = nullptr;
    std::string portStr = std::to_string(port);
    int rc = getaddrinfo(host.c_str(), portStr.c_str(), &hints, &found);
    if (rc != 0)
        runtimeError("putJson: nao consegui resolver o host '" + host + "': " +
                     gai_strerror(rc));

    DJAVI_SOCKET s = DJAVI_INVALID_SOCKET;
    for (addrinfo* a = found; a; a = a->ai_next) {
        DJAVI_SOCKET cand =
            ::socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (cand == DJAVI_INVALID_SOCKET) continue;
        if (::connect(cand, a->ai_addr, static_cast<int>(a->ai_addrlen)) == 0) {
            s = cand;
            break;
        }
#ifdef _WIN32
        closesocket(cand);
#else
        ::close(cand);
#endif
    }
    freeaddrinfo(found);
    if (s == DJAVI_INVALID_SOCKET)
        runtimeError("putJson: nao consegui conectar em '" + host + ":" +
                     portStr + "'");

    bool ipv6 = host.find(':') != std::string::npos;
    std::string request = "POST " + path + " HTTP/1.1\r\nHost: ";
    request += ipv6 ? "[" + host + "]" : host;
    if ((port != 80 && port != 443) || ipv6)
        request += ":" + portStr;
    request += "\r\nUser-Agent: Djavi\r\nAccept: application/json\r\n"
               "Content-Type: application/json\r\nContent-Length: " +
               std::to_string(body.size()) +
               "\r\nConnection: close\r\n\r\n";
    request += body;

    const char* p = request.data();
    std::size_t left = request.size();
    while (left > 0) {
        int chunk = static_cast<int>(std::min<std::size_t>(left, 1 << 20));
        int n = static_cast<int>(::send(s, p, chunk, 0));
        if (n <= 0) {
            if (n < 0 && socketInterrupted()) continue;
#ifdef _WIN32
            closesocket(s);
#else
            ::close(s);
#endif
            runtimeError("putJson: falha ao enviar a requisicao: " +
                         socketErrorText());
        }
        p += n;
        left -= static_cast<std::size_t>(n);
    }
#ifdef _WIN32
    shutdown(s, SD_SEND);
#else
    shutdown(s, SHUT_WR);
#endif

    std::string raw;
    char buf[4096];
    for (;;) {
        int n = static_cast<int>(::recv(s, buf, sizeof(buf), 0));
        if (n > 0) {
            raw.append(buf, static_cast<std::size_t>(n));
            if (g_djaviSafe && raw.size() > 50 * 1024 * 1024) {
#ifdef _WIN32
                closesocket(s);
#else
                ::close(s);
#endif
                runtimeError("Modo @safe: putJson() buffer excedeu o limite de 50 megabytes (recebido: " +
                             std::to_string(raw.size()) + " bytes).");
            }
        } else if (n == 0) {
            break;
        } else if (socketInterrupted()) {
            continue;
        } else {
#ifdef _WIN32
            closesocket(s);
#else
            ::close(s);
#endif
            runtimeError("putJson: falha ao receber a resposta: " +
                         socketErrorText());
        }
    }
#ifdef _WIN32
    closesocket(s);
#else
    ::close(s);
#endif

    HttpResponse resp;
    std::size_t headerEnd = raw.find("\r\n\r\n");
    std::string head =
        headerEnd == std::string::npos ? raw : raw.substr(0, headerEnd);
    std::string respBody =
        headerEnd == std::string::npos ? std::string() : raw.substr(headerEnd + 4);

    std::size_t sp = head.find(' ');
    if (sp != std::string::npos) resp.status = std::atoi(head.c_str() + sp + 1);
    if (lowerCopy(head).find("transfer-encoding: chunked") != std::string::npos)
        respBody = decodeChunked(respBody);
    resp.body = std::move(respBody);
    return resp;
}

HttpResponse httpsPostCurl(const std::string& url, const std::string& body) {
    HttpResponse resp;
    const std::string marker = "__DJAVI_STATUS_MARKER__";
#ifdef _WIN32
    std::string cmd = "curl -sS -L --max-time 60 -X POST -H \"Content-Type: application/json\" --data " +
                      shellQuoteArg(body) + " -w \"" + marker +
                      "%{http_code}\" " + shellQuoteArg(url) + " 2>NUL";
#else
    std::string cmd = "curl -sS -L --max-time 60 -X POST -H 'Content-Type: application/json' --data " +
                      shellQuoteArg(body) + " -w '" + marker +
                      "%{http_code}' " + shellQuoteArg(url) + " 2>/dev/null";
#endif
    FILE* pipe = DJAVI_POPEN(cmd.c_str(), "r");
    if (!pipe) return resp;

    std::string out;
    char buf[4096];
    while (std::fgets(buf, sizeof(buf), pipe)) {
        out += buf;
        if (g_djaviSafe && out.size() > 50 * 1024 * 1024) {
            DJAVI_PCLOSE(pipe);
            runtimeError("Modo @safe: putJson() buffer excedeu o limite de 50 megabytes (recebido: " +
                         std::to_string(out.size()) + " bytes).");
        }
    }
    DJAVI_PCLOSE(pipe);

    std::size_t p = out.rfind(marker);
    if (p == std::string::npos) return resp;
    resp.status = std::atoi(out.c_str() + p + marker.size());
    resp.body = out.substr(0, p);
    return resp;
}

std::string jsonNavigate(const JVal& root, const std::string& path) {
    std::string p = stripCopy(path);
    if (p.empty()) return jsonScalarText(root);
    const JVal* cur = &root;
    bool first = true;
    std::size_t i = 0;
    while (i < p.size()) {
        if (p[i] == '.') {
            ++i;
            continue;
        }
        std::size_t start = i;
        while (i < p.size() && p[i] != '.' && p[i] != '[') ++i;
        std::string key = p.substr(start, i - start);
        bool isRoot = first && key == "root";
        first = false;
        if (!isRoot && !key.empty()) {
            const JVal* next = jsonChild(*cur, key);
            if (!next) return "";
            cur = next;
        }
        while (i < p.size() && p[i] == '[') {
            std::size_t close = p.find(']', i + 1);
            if (close == std::string::npos) return "";
            std::string idxText = stripCopy(p.substr(i + 1, close - i - 1));
            if (idxText.empty()) return "";
            char* end = nullptr;
            long n = std::strtol(idxText.c_str(), &end, 10);
            if (*end != '\0' || n < 0) return "";
            if (cur->t != JVal::T::Arr ||
                static_cast<std::size_t>(n) >= cur->arr.size())
                return "";
            cur = &cur->arr[static_cast<std::size_t>(n)];
            i = close + 1;
        }
        if (i < p.size() && p[i] == '.') ++i;
    }
    return jsonScalarText(*cur);
}

Value getJsonValue(const std::string& url, const std::string& path, bool safeMode=false) {
    std::string scheme, host, reqPath;
    int port = 0;
    if (!parseUrl(url, scheme, host, port, reqPath))
        runtimeError("getJson: URL invalida '" + url + "'");

    HttpResponse resp = (scheme == "https") ? httpsGetCurl(url)
                                             : httpGetPlain(host, port, reqPath);
    Value out = Value::string("");
    out.status = resp.status;
    if (resp.body.empty()) return out;
    if (safeMode && resp.body.size() > 50 * 1024 * 1024)
        runtimeError("Modo @safe: getJson() buffer excedeu o limite de 50 megabytes (recebido: " +
                     std::to_string(resp.body.size()) + " bytes).");

    try {
        JsonParser parser(resp.body);
        JVal root = parser.parse();
        out.s = jsonNavigate(root, path);
    } catch (const VmException&) {
        out.s = "";
    }
    return out;
}

Value putJsonValue(const std::string& url, const std::string& body, bool safeMode=false) {
    std::string scheme, host, reqPath;
    int port = 0;
    if (!parseUrl(url, scheme, host, port, reqPath))
        runtimeError("putJson: URL invalida '" + url + "'");

    if (safeMode && body.size() > 50 * 1024 * 1024)
        runtimeError("Modo @safe: putJson() envio excedeu o limite de 50 megabytes (recebido: " +
                     std::to_string(body.size()) + " bytes).");

    HttpResponse resp = (scheme == "https") ? httpsPostCurl(url, body)
                                             : httpPostPlain(host, port, reqPath, body);
    Value out = Value::string(resp.body);
    out.status = resp.status;
    return out;
}

Value getJsonLocalValue(const std::string& jsonText, const std::string& path, bool safeMode=false) {
    Value out = Value::string("");
    if (jsonText.empty()) return out;
    if (safeMode && jsonText.size() > 50 * 1024 * 1024)
        runtimeError("Modo @safe: getJsonLocal() entrada excedeu o limite de 50 megabytes (recebido: " +
                     std::to_string(jsonText.size()) + " bytes).");
    try {
        JsonParser parser(jsonText);
        JVal root = parser.parse();
        out.s = jsonNavigate(root, path);
    } catch (const VmException&) {
        out.s = "";
    }
    return out;
}

void setupListener(Object& obj) {
    ensureNetwork();
    DJAVI_SOCKET s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s == DJAVI_INVALID_SOCKET)
        runtimeError("nao consegui criar o socket TCP: " + socketErrorText());

    int yes = 1;
#ifdef _WIN32
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR,
               reinterpret_cast<const char*>(&yes), sizeof(yes));
#else
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
#endif

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(static_cast<unsigned short>(obj.port));

    if (::bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        int e = errno;
#ifdef _WIN32
        closesocket(s);
#else
        ::close(s);
#endif
        runtimeError("nao consegui escutar na porta " +
                     std::to_string(obj.port) + ": " +
                     (e ? std::strerror(e) : socketErrorText()));
    }
    if (::listen(s, 4) != 0) {
#ifdef _WIN32
        closesocket(s);
#else
        ::close(s);
#endif
        runtimeError("nao consegui colocar o socket em modo de escuta: " +
                     socketErrorText());
    }
    obj.listenFd = s;
    obj.closed = false;
}

void connectObject(Object& obj) {
    if (obj.fd != DJAVI_INVALID_SOCKET) return;
    if (obj.host.empty()) {
        if (obj.listenFd == DJAVI_INVALID_SOCKET) setupListener(obj);
        return;
    }

    ensureNetwork();
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* found = nullptr;
    std::string port = std::to_string(obj.port);
    int rc = getaddrinfo(obj.host.c_str(), port.c_str(), &hints, &found);
    if (rc != 0)
        runtimeError("nao consegui resolver o host '" + obj.host + "': " +
                     gai_strerror(rc));

    for (addrinfo* p = found; p; p = p->ai_next) {
        DJAVI_SOCKET s = ::socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (s == DJAVI_INVALID_SOCKET) continue;
        if (::connect(s, p->ai_addr, static_cast<int>(p->ai_addrlen)) == 0) {
            obj.fd = s;
            obj.closed = false;
            break;
        }
#ifdef _WIN32
        closesocket(s);
#else
        ::close(s);
#endif
    }
    freeaddrinfo(found);
    if (obj.fd == DJAVI_INVALID_SOCKET)
        runtimeError("nao consegui conectar em '" + obj.host + ":" +
                     std::to_string(obj.port) + "': " + socketErrorText());
}

void acceptClient(Object& obj) {
    if (obj.listenFd == DJAVI_INVALID_SOCKET) setupListener(obj);
    DJAVI_SOCKET c = ::accept(obj.listenFd, nullptr, nullptr);
    if (c == DJAVI_INVALID_SOCKET)
        runtimeError("falha ao aceitar conexao na porta " +
                     std::to_string(obj.port) + ": " + socketErrorText());
    obj.fd = c;
    obj.closed = false;
}

void sendText(Object& obj, const std::string& text) {
    if (obj.fd == DJAVI_INVALID_SOCKET) {
        if (obj.host.empty()) {
            if (obj.listenFd == DJAVI_INVALID_SOCKET) setupListener(obj);
            runtimeError("nenhum cliente conectado para enviar dados");
        }
        connectObject(obj);
    }
    const char* p = text.data();
    std::size_t left = text.size();
    while (left > 0) {
        int chunk = static_cast<int>(std::min<std::size_t>(left, 1 << 20));
        int n = static_cast<int>(::send(obj.fd, p, chunk, 0));
        if (n <= 0) {
            if (n < 0 && socketInterrupted()) continue;
            runtimeError("falha ao enviar dados pelo socket: " +
                         socketErrorText());
        }
        p += n;
        left -= static_cast<std::size_t>(n);
    }
}

std::string receiveText(Object& obj, bool oneLine, std::size_t safeMax = 0) {
    if (obj.host.empty() && obj.fd == DJAVI_INVALID_SOCKET) acceptClient(obj);
    if (obj.fd == DJAVI_INVALID_SOCKET) connectObject(obj);

    std::string out;
    char buf[4096];
    for (;;) {
        int n = static_cast<int>(::recv(obj.fd, buf, sizeof(buf), 0));
        if (n > 0) {
            if (oneLine) {
                for (int i = 0; i < n; ++i) {
                    if (buf[i] == '\n') {
                        if (safeMax > 0 && out.size() > safeMax)
                            runtimeError("Modo @safe: receiveLine() excedeu o limite de " +
                                         std::to_string(safeMax) + " bytes (recebido: " +
                                         std::to_string(out.size()) + " bytes).");
                        return out;
                    }
                    out.push_back(buf[i]);
                    if (safeMax > 0 && out.size() > safeMax)
                        runtimeError("Modo @safe: receiveLine() excedeu o limite de " +
                                     std::to_string(safeMax) + " bytes (recebido: " +
                                     std::to_string(out.size()) + " bytes).");
                }
            } else {
                out.append(buf, static_cast<std::size_t>(n));
                if (safeMax > 0 && out.size() > safeMax)
                    runtimeError("Modo @safe: receive() excedeu o limite de " +
                                 std::to_string(safeMax) + " bytes (recebido: " +
                                 std::to_string(out.size()) + " bytes).");
            }
        } else if (n == 0) {
            break;
        } else if (socketInterrupted()) {
            continue;
        } else {
            runtimeError("falha ao receber dados pelo socket: " +
                         socketErrorText());
        }
    }
    if (safeMax > 0 && out.size() > safeMax)
        runtimeError("Modo @safe: receive() excedeu o limite de " +
                     std::to_string(safeMax) + " bytes (recebido: " +
                     std::to_string(out.size()) + " bytes).");
    return out;
}

static std::string shellQuote(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    out += "'";
    return out;
}

static std::string findSmbclientBin() {
    static std::string cached;
    static bool checked = false;
    if (checked) return cached;
    checked = true;
    const char* cands[] = {"smbclient", nullptr};
    for (int i = 0; cands[i]; ++i) {
        std::string cmd = std::string("command -v ") + cands[i] + " >/dev/null 2>&1";
        if (std::system(cmd.c_str()) == 0) { cached = cands[i]; return cached; }
    }
    cached = "smbclient";
    return cached;
}

struct SmbRunResult { int exitCode = 0; std::string out; };

static SmbRunResult runSmbRaw(const std::string& fullCmd) {
    SmbRunResult r;
    FILE* pipe = DJAVI_POPEN((fullCmd + "; echo __DJAVI_SMB_STATUS__:$?").c_str(), "r");
    if (!pipe) { r.exitCode = -1; return r; }
    char buf[4096];
    std::string all;
    while (std::fgets(buf, sizeof(buf), pipe)) all += buf;
    DJAVI_PCLOSE(pipe);
    std::string marker = "__DJAVI_SMB_STATUS__:";
    std::size_t p = all.rfind(marker);
    if (p != std::string::npos) {
        std::string code = all.substr(p + marker.size());
        while (!code.empty() && (code.back()=='\n'||code.back()=='\r'||code.back()==' ')) code.pop_back();
        try { r.exitCode = std::stoi(code); } catch (...) { r.exitCode = -1; }
        r.out = all.substr(0, p);
    } else {
        r.out = all;
        r.exitCode = 0;
    }
    while (!r.out.empty() && (r.out.back()=='\n' || r.out.back()=='\r')) r.out.pop_back();
    return r;
}

static SmbRunResult runSmbListShares(const Object& obj) {
    std::string bin = findSmbclientBin();
    std::string cmd = bin + " -L " + shellQuote("//" + obj.host)
        + " -U " + shellQuote(obj.smbUser + "%" + obj.smbPass)
        + " -g 2>&1";
    return runSmbRaw(cmd);
}

static SmbRunResult runSmbShareCommand(const Object& obj, const std::string& share,
                                       const std::string& command) {
    std::string bin = findSmbclientBin();
    std::string full = "printf %s " + shellQuote(command + "\nquit\n") +
        " | " + bin + " " + shellQuote("//" + obj.host + "/" + share) +
        " -U " + shellQuote(obj.smbUser + "%" + obj.smbPass) +
        " 2>&1";
    return runSmbRaw(full);
}

static void smbEnsureConnected(Object& obj) {
    if (!obj.smbConnected || obj.closed)
        runtimeError("Ops! A conexao Samba nao esta aberta.");
}

static std::string smbCheckError(const std::string& out) {
    if (out.find("NT_STATUS_LOGON_FAILURE") != std::string::npos ||
        out.find("NT_STATUS_ACCESS_DENIED") != std::string::npos)
        return "acesso negado no servidor Samba (usuario/senha ou permissao)";
    if (out.find("NT_STATUS_BAD_NETWORK_NAME") != std::string::npos)
        return "compartilhamento/pasta nao encontrado no servidor Samba";
    if (out.find("NT_STATUS_OBJECT_NAME_NOT_FOUND") != std::string::npos ||
        out.find("NT_STATUS_NO_SUCH_FILE") != std::string::npos)
        return "arquivo ou pasta nao encontrado no servidor Samba";
    if (out.find("NT_STATUS_") != std::string::npos)
        return "erro ao acessar o servidor Samba: " + out;
    return "";
}

static std::string trimSmb(const std::string& s) {
    std::size_t a = 0, b = s.size();
    while (a < b && (s[a]==' '||s[a]=='\t'||s[a]=='\r'||s[a]=='\n')) ++a;
    while (b > a && (s[b-1]==' '||s[b-1]=='\t'||s[b-1]=='\r'||s[b-1]=='\n')) --b;
    return s.substr(a, b-a);
}

static std::vector<std::string> splitSmbPath(const std::string& path) {
    std::vector<std::string> parts;
    std::string cur;
    for (char c : path) {
        if (c == '/' || c == '\\') {
            if (!cur.empty()) { parts.push_back(cur); cur.clear(); }
        } else cur.push_back(c);
    }
    if (!cur.empty()) parts.push_back(cur);
    return parts;
}

static std::string findMysqlBin() {
    static std::string cached;
    static bool checked = false;
    if (checked) return cached;
    checked = true;
    const char* cands[] = {"mariadb", "mysql", nullptr};
    for (int i = 0; cands[i]; ++i) {
        std::string cmd = std::string("command -v ") + cands[i] + " >/dev/null 2>&1";
        if (std::system(cmd.c_str()) == 0) { cached = cands[i]; return cached; }
    }
    cached = "mysql";
    return cached;
}

struct MysqlRunResult { int exitCode = 0; std::string out; std::string err; };

static MysqlRunResult runMysqlCommand(const Object& obj, const std::string& sql, bool /*captureRows*/) {
    std::string bin = findMysqlBin();
    std::string cmd = bin + " --batch --raw";
    cmd += " -h " + shellQuote(obj.host);
    cmd += " -P " + std::to_string(obj.port);
    cmd += " -u " + shellQuote(obj.dbUser);
    if (!obj.dbName.empty()) cmd += " " + shellQuote(obj.dbName);
    std::string prefix = "";
    if (!obj.dbPass.empty()) prefix = "MYSQL_PWD=" + shellQuote(obj.dbPass) + " ";
    std::string full = "printf '%s' " + shellQuote(sql) + " | " + prefix + cmd + " 2>&1; echo __DJAVI_MYSQL_STATUS__:$?";
    FILE* pipe = DJAVI_POPEN(full.c_str(), "r");
    MysqlRunResult r;
    if (!pipe) { r.exitCode = -1; r.err = "popen falhou"; return r; }
    char buf[4096];
    std::string all;
    while (std::fgets(buf, sizeof(buf), pipe)) all += buf;
    DJAVI_PCLOSE(pipe);
    std::string marker = "__DJAVI_MYSQL_STATUS__:";
    std::size_t p = all.rfind(marker);
    if (p != std::string::npos) {
        std::string code = all.substr(p + marker.size());
        while (!code.empty() && (code.back()=='\n'||code.back()=='\r'||code.back()==' ')) code.pop_back();
        try { r.exitCode = std::stoi(code); } catch (...) { r.exitCode = -1; }
        r.out = all.substr(0, p);
    } else {
        r.out = all;
        r.exitCode = 0;
    }
    while (!r.out.empty() && (r.out.back()=='\n' || r.out.back()=='\r')) r.out.pop_back();
    return r;
}

static void mysqlEnsureConnected(Object& obj) {
    if (!obj.mysqlConnected || obj.closed)
        runtimeError("Ops! A conexao com o banco MySQL nao esta aberta.");
}

static void mysqlEnsureQueried(Object& obj) {
    mysqlEnsureConnected(obj);
    if (!obj.mysqlQueried)
        runtimeError("Ops! Você jogou o carro na frente dos bois ao querer gerenciar um banco sem usar query!");
}

static std::size_t approxMemAvailable() {
    // estimativa simples: RAM total + swap total via /proc/meminfo (Linux)
    std::ifstream in("/proc/meminfo");
    std::string key, unit;
    std::size_t kb = 0;
    std::size_t memTotal=0, swapTotal=0;
    while (in >> key >> kb >> unit) {
        if (key == "MemTotal:") memTotal = kb;
        else if (key == "SwapTotal:") swapTotal = kb;
    }
    if (memTotal == 0) return static_cast<std::size_t>(-1);
    return (memTotal + swapTotal) * 1024;
}

static Value mysqlConnect(const std::vector<Value>& args) {
    checkArgs(args, 5, 5, "mysql_connect");
    auto obj = std::make_shared<Object>();
    obj->type = "MySQL";
    obj->host = argString(args, 0, "mysql_connect");
    obj->port = argInt(args, 1, "mysql_connect");
    obj->dbUser = argString(args, 2, "mysql_connect");
    obj->dbPass = argString(args, 3, "mysql_connect");
    obj->dbName = argString(args, 4, "mysql_connect");
    obj->closed = false;
    obj->mysqlConnected = true;
    obj->mysqlQueried = false;
    if (obj->host == "__mock__") {
        return Value::object(obj);
    }
    // testa conexao com query trivial
    MysqlRunResult r = runMysqlCommand(*obj, "SELECT 1", true);
    if (r.exitCode != 0) {
        std::string msg = r.out;
        runtimeError("Nao consegui conectar ao MySQL: " + (msg.empty() ? std::string("erro desconhecido") : msg));
    }
    return Value::object(obj);
}

Value objectField(const Value& receiver, const std::string& field) {
    Object& obj = requireObject(receiver, "objeto");
    if (!obj.className.empty()) {
        auto it = obj.fields.find(field);
        if (it != obj.fields.end()) return derefCopy(*it->second);
        runtimeError("o campo '." + field + "' nao existe em " + obj.className);
    }
    if (field == "message") return Value::string(obj.message);
    if (field == "name" || field == "path") return Value::string(obj.path);
    if (field == "mode") return Value::string(obj.mode);
    if (field == "closed") return Value::boolean(obj.closed);
    if (field == "connected")
        return Value::boolean(obj.fd != DJAVI_INVALID_SOCKET);
    if (field == "host") return Value::string(obj.host);
    if (field == "port") return Value::integer(obj.port);
    if (obj.type == "File" && (field == "isOpen" || field == "is_open"))
        return Value::boolean(obj.stream && obj.stream->is_open() &&
                              !obj.closed);
    if (obj.type == "File" && field == "size") {
        std::error_code ec;
        auto n = fs::file_size(obj.path, ec);
        if (ec) runtimeError("nao consegui obter o tamanho de '" +
                             obj.path + "'");
        return Value::integer(static_cast<std::int64_t>(n));
    }
    if (obj.type == "Library" && (field == "name" || field == "path")) return Value::string(obj.path);
    if (obj.type == "Library" && field == "closed") return Value::boolean(obj.closed);
    runtimeError("o campo '." + field + "' nao existe em " + obj.type);
}

Value objectFieldRef(const Value& receiver, const std::string& field) {
    Object& obj = requireObject(receiver, "objeto");
    if (!obj.className.empty()) {
        auto it = obj.fields.find(field);
        if (it == obj.fields.end())
            runtimeError("o campo '." + field + "' nao existe em " + obj.className);
        return Value::reference(it->second);
    }
    // builtin object mutable fields are limited; support common ones if needed
    runtimeError("o campo '." + field + "' nao pode ser atribuido em " + obj.type);
}

static void* openNativeLibrary(const std::string& name) {
#ifdef _WIN32
    HMODULE h = LoadLibraryA(name.c_str());
    if (!h) runtimeError("nao consegui carregar a biblioteca '" + name + "'");
    return static_cast<void*>(h);
#else
    void* h = dlopen(name.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        const char* err = dlerror();
        runtimeError("nao consegui carregar a biblioteca '" + name + "'" + (err ? std::string(": ") + err : ""));
    }
    return h;
#endif
}

static void* resolveNativeSymbol(void* handle, const std::string& sym) {
#ifdef _WIN32
    FARPROC p = GetProcAddress(static_cast<HMODULE>(handle), sym.c_str());
    if (!p) runtimeError("simbolo nao encontrado: " + sym);
    return reinterpret_cast<void*>(p);
#else
    dlerror();
    void* p = dlsym(handle, sym.c_str());
    const char* err = dlerror();
    if (err || !p) runtimeError("simbolo nao encontrado: " + sym + (err ? std::string(": ") + err : ""));
    return p;
#endif
}

Value foreignCall(const Value& base, const std::string& method, const std::vector<Value>& args) {
    Object& obj = requireObject(base, "objeto");
    if (obj.type != "Library")
        runtimeError("chamada externa ':::' so funciona com LoadLibraryA");
    if (obj.closed || !obj.nativeHandle)
        runtimeError("a biblioteca '" + obj.path + "' ja foi fechada");
    void* sym = resolveNativeSymbol(obj.nativeHandle, method);
    // Convenio suportado (seguro/simples): funcoes C com 0..4 args inteiros/pointers e retorno long long.
    // Ponteiros Djavi sao passados como endereco do Cell (uso baixo nivel).
    using F0 = long long (*)();
    using F1 = long long (*)(long long);
    using F2 = long long (*)(long long,long long);
    using F3 = long long (*)(long long,long long,long long);
    using F4 = long long (*)(long long,long long,long long,long long);
    auto argv = [&](std::size_t i)->long long {
        if (i >= args.size()) return 0;
        const Value& a = deref(args[i]);
        if (a.kind == Value::Kind::Pointer) return static_cast<long long>(reinterpret_cast<std::intptr_t>(a.ref.get()));
        if (isNumeric(a)) return static_cast<long long>(asInt(a));
        if (a.kind == Value::Kind::String) return static_cast<long long>(reinterpret_cast<std::intptr_t>(a.s.c_str()));
        if (a.kind == Value::Kind::Null) return 0;
        runtimeError("argumento " + std::to_string(i+1) + " de '" + method + "' nao e suportado na chamada externa");
    };
    long long r = 0;
    switch (args.size()) {
        case 0: r = reinterpret_cast<F0>(sym)(); break;
        case 1: r = reinterpret_cast<F1>(sym)(argv(0)); break;
        case 2: r = reinterpret_cast<F2>(sym)(argv(0), argv(1)); break;
        case 3: r = reinterpret_cast<F3>(sym)(argv(0), argv(1), argv(2)); break;
        case 4: r = reinterpret_cast<F4>(sym)(argv(0), argv(1), argv(2), argv(3)); break;
        default: runtimeError("chamada externa suporta no maximo 4 argumentos");
    }
    return Value::integer(static_cast<std::int64_t>(r));
}

// ---------------------------------------------------------------------------
// AES-128 (CBC + PKCS#7) usado por encrypt()/decrypt().
// Implementacao propria para manter a VM sem dependencias externas: apenas
// libc/libstdc++/libgcc, como exige a filosofia do Djavi.
// ---------------------------------------------------------------------------
const std::uint8_t AES_SBOX[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16};

const std::uint8_t AES_INV_SBOX[256] = {
    0x52,0x09,0x6a,0xd5,0x30,0x36,0xa5,0x38,0xbf,0x40,0xa3,0x9e,0x81,0xf3,0xd7,0xfb,
    0x7c,0xe3,0x39,0x82,0x9b,0x2f,0xff,0x87,0x34,0x8e,0x43,0x44,0xc4,0xde,0xe9,0xcb,
    0x54,0x7b,0x94,0x32,0xa6,0xc2,0x23,0x3d,0xee,0x4c,0x95,0x0b,0x42,0xfa,0xc3,0x4e,
    0x08,0x2e,0xa1,0x66,0x28,0xd9,0x24,0xb2,0x76,0x5b,0xa2,0x49,0x6d,0x8b,0xd1,0x25,
    0x72,0xf8,0xf6,0x64,0x86,0x68,0x98,0x16,0xd4,0xa4,0x5c,0xcc,0x5d,0x65,0xb6,0x92,
    0x6c,0x70,0x48,0x50,0xfd,0xed,0xb9,0xda,0x5e,0x15,0x46,0x57,0xa7,0x8d,0x9d,0x84,
    0x90,0xd8,0xab,0x00,0x8c,0xbc,0xd3,0x0a,0xf7,0xe4,0x58,0x05,0xb8,0xb3,0x45,0x06,
    0xd0,0x2c,0x1e,0x8f,0xca,0x3f,0x0f,0x02,0xc1,0xaf,0xbd,0x03,0x01,0x13,0x8a,0x6b,
    0x3a,0x91,0x11,0x41,0x4f,0x67,0xdc,0xea,0x97,0xf2,0xcf,0xce,0xf0,0xb4,0xe6,0x73,
    0x96,0xac,0x74,0x22,0xe7,0xad,0x35,0x85,0xe2,0xf9,0x37,0xe8,0x1c,0x75,0xdf,0x6e,
    0x47,0xf1,0x1a,0x71,0x1d,0x29,0xc5,0x89,0x6f,0xb7,0x62,0x0e,0xaa,0x18,0xbe,0x1b,
    0xfc,0x56,0x3e,0x4b,0xc6,0xd2,0x79,0x20,0x9a,0xdb,0xc0,0xfe,0x78,0xcd,0x5a,0xf4,
    0x1f,0xdd,0xa8,0x33,0x88,0x07,0xc7,0x31,0xb1,0x12,0x10,0x59,0x27,0x80,0xec,0x5f,
    0x60,0x51,0x7f,0xa9,0x19,0xb5,0x4a,0x0d,0x2d,0xe5,0x7a,0x9f,0x93,0xc9,0x9c,0xef,
    0xa0,0xe0,0x3b,0x4d,0xae,0x2a,0xf5,0xb0,0xc8,0xeb,0xbb,0x3c,0x83,0x53,0x99,0x61,
    0x17,0x2b,0x04,0x7e,0xba,0x77,0xd6,0x26,0xe1,0x69,0x14,0x63,0x55,0x21,0x0c,0x7d};

std::uint8_t aesXtime(std::uint8_t x) {
    return static_cast<std::uint8_t>((x << 1) ^ ((x & 0x80) ? 0x1b : 0x00));
}

std::uint8_t aesMul(std::uint8_t a, std::uint8_t b) {
    std::uint8_t r = 0;
    while (b) {
        if (b & 1) r ^= a;
        a = aesXtime(a);
        b >>= 1;
    }
    return r;
}

void aesExpandKey(const std::uint8_t key[16], std::uint8_t rk[176]) {
    static const std::uint8_t rcon[11] = {0x00, 0x01, 0x02, 0x04, 0x08,
                                          0x10, 0x20, 0x40, 0x80, 0x1b, 0x36};
    std::memcpy(rk, key, 16);
    for (int i = 4; i < 44; ++i) {
        std::uint8_t t[4];
        std::memcpy(t, rk + (i - 1) * 4, 4);
        if (i % 4 == 0) {
            std::uint8_t first = t[0];
            t[0] = AES_SBOX[t[1]] ^ rcon[i / 4];
            t[1] = AES_SBOX[t[2]];
            t[2] = AES_SBOX[t[3]];
            t[3] = AES_SBOX[first];
        }
        for (int j = 0; j < 4; ++j)
            rk[i * 4 + j] = rk[(i - 4) * 4 + j] ^ t[j];
    }
}

void aesAddRoundKey(std::uint8_t* s, const std::uint8_t* rk) {
    for (int i = 0; i < 16; ++i) s[i] ^= rk[i];
}

void aesSubBytes(std::uint8_t* s) {
    for (int i = 0; i < 16; ++i) s[i] = AES_SBOX[s[i]];
}

void aesInvSubBytes(std::uint8_t* s) {
    for (int i = 0; i < 16; ++i) s[i] = AES_INV_SBOX[s[i]];
}

void aesShiftRows(std::uint8_t* s) {
    std::uint8_t t[16];
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r)
            t[4 * c + r] = s[4 * ((c + r) & 3) + r];
    std::memcpy(s, t, 16);
}

void aesInvShiftRows(std::uint8_t* s) {
    std::uint8_t t[16];
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r)
            t[4 * ((c + r) & 3) + r] = s[4 * c + r];
    std::memcpy(s, t, 16);
}

void aesMixColumns(std::uint8_t* s) {
    for (int c = 0; c < 4; ++c) {
        std::uint8_t* col = s + 4 * c;
        std::uint8_t a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
        col[0] = aesXtime(a0) ^ aesXtime(a1) ^ a1 ^ a2 ^ a3;
        col[1] = a0 ^ aesXtime(a1) ^ aesXtime(a2) ^ a2 ^ a3;
        col[2] = a0 ^ a1 ^ aesXtime(a2) ^ aesXtime(a3) ^ a3;
        col[3] = aesXtime(a0) ^ a0 ^ a1 ^ a2 ^ aesXtime(a3);
    }
}

void aesInvMixColumns(std::uint8_t* s) {
    for (int c = 0; c < 4; ++c) {
        std::uint8_t* col = s + 4 * c;
        std::uint8_t a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
        col[0] = aesMul(a0, 14) ^ aesMul(a1, 11) ^ aesMul(a2, 13) ^ aesMul(a3, 9);
        col[1] = aesMul(a0, 9) ^ aesMul(a1, 14) ^ aesMul(a2, 11) ^ aesMul(a3, 13);
        col[2] = aesMul(a0, 13) ^ aesMul(a1, 9) ^ aesMul(a2, 14) ^ aesMul(a3, 11);
        col[3] = aesMul(a0, 11) ^ aesMul(a1, 13) ^ aesMul(a2, 9) ^ aesMul(a3, 14);
    }
}

void aesEncryptBlock(const std::uint8_t rk[176], const std::uint8_t in[16],
                     std::uint8_t out[16]) {
    std::uint8_t s[16];
    std::memcpy(s, in, 16);
    aesAddRoundKey(s, rk);
    for (int round = 1; round <= 9; ++round) {
        aesSubBytes(s);
        aesShiftRows(s);
        aesMixColumns(s);
        aesAddRoundKey(s, rk + round * 16);
    }
    aesSubBytes(s);
    aesShiftRows(s);
    aesAddRoundKey(s, rk + 160);
    std::memcpy(out, s, 16);
}

void aesDecryptBlock(const std::uint8_t rk[176], const std::uint8_t in[16],
                     std::uint8_t out[16]) {
    std::uint8_t s[16];
    std::memcpy(s, in, 16);
    aesAddRoundKey(s, rk + 160);
    for (int round = 9; round >= 1; --round) {
        aesInvShiftRows(s);
        aesInvSubBytes(s);
        aesAddRoundKey(s, rk + round * 16);
        aesInvMixColumns(s);
    }
    aesInvShiftRows(s);
    aesInvSubBytes(s);
    aesAddRoundKey(s, rk);
    std::memcpy(out, s, 16);
}

std::array<std::uint8_t, 16> aesKeyFromString(const std::string& key) {
    std::array<std::uint8_t, 16> out{};
    if (key.empty()) return out;
    for (std::size_t i = 0; i < out.size(); ++i)
        out[i] = static_cast<std::uint8_t>(key[i % key.size()]);
    return out;
}

std::vector<std::uint8_t> aesEncryptText(const std::string& key,
                                         const std::string& text) {
    std::array<std::uint8_t, 16> k = aesKeyFromString(key);
    std::uint8_t rk[176];
    aesExpandKey(k.data(), rk);

    std::vector<std::uint8_t> out(16);
    std::random_device rd;
    for (std::size_t i = 0; i < out.size(); ++i)
        out[i] = static_cast<std::uint8_t>(rd() & 0xFF);

    std::vector<std::uint8_t> data(text.begin(), text.end());
    std::size_t pad = 16 - (data.size() % 16);
    data.insert(data.end(), pad, static_cast<std::uint8_t>(pad));

    std::uint8_t prev[16];
    std::memcpy(prev, out.data(), 16);
    for (std::size_t off = 0; off < data.size(); off += 16) {
        std::uint8_t block[16];
        for (std::size_t i = 0; i < 16; ++i)
            block[i] = data[off + i] ^ prev[i];
        std::uint8_t enc[16];
        aesEncryptBlock(rk, block, enc);
        out.insert(out.end(), enc, enc + 16);
        std::memcpy(prev, enc, 16);
    }
    return out;
}

std::string aesDecryptText(const std::string& key,
                           const std::vector<std::uint8_t>& in) {
    if (in.size() < 32 || (in.size() % 16) != 0)
        runtimeError("dados criptografados invalidos: use o ubyte[] retornado "
                     "por encrypt()");
    std::array<std::uint8_t, 16> k = aesKeyFromString(key);
    std::uint8_t rk[176];
    aesExpandKey(k.data(), rk);

    std::uint8_t prev[16];
    std::memcpy(prev, in.data(), 16);
    std::vector<std::uint8_t> out;
    out.reserve(in.size() - 16);
    for (std::size_t off = 16; off < in.size(); off += 16) {
        std::uint8_t dec[16];
        aesDecryptBlock(rk, in.data() + off, dec);
        for (std::size_t i = 0; i < 16; ++i)
            out.push_back(static_cast<std::uint8_t>(dec[i] ^ prev[i]));
        std::memcpy(prev, in.data() + off, 16);
    }

    std::uint8_t pad = out.empty() ? 0 : out.back();
    if (pad == 0 || pad > 16 || pad > out.size())
        runtimeError("chave incorreta ou texto criptografado corrompido");
    for (std::size_t i = out.size() - pad; i < out.size(); ++i)
        if (out[i] != pad)
            runtimeError("chave incorreta ou texto criptografado corrompido");
    out.resize(out.size() - pad);
    return std::string(out.begin(), out.end());
}

Value bytesToArrayValue(const std::vector<std::uint8_t>& bytes) {
    auto arr = std::make_shared<Array>();
    arr->items.reserve(bytes.size());
    for (std::uint8_t b : bytes)
        arr->items.push_back(makeCell(Value::integer(static_cast<std::int64_t>(b))));
    return Value::array(std::move(arr));
}

std::vector<std::uint8_t> valueToBytes(const Value& v,
                                       const std::string& who) {
    const Value& r = deref(v);
    std::vector<std::uint8_t> out;
    if (r.kind == Value::Kind::Array && r.arr) {
        out.reserve(r.arr->items.size());
        for (const auto& item : r.arr->items)
            out.push_back(static_cast<std::uint8_t>(asInt(*item) & 0xFF));
        return out;
    }
    if (r.kind == Value::Kind::String) {
        out.assign(r.s.begin(), r.s.end());
        return out;
    }
    runtimeError("'" + who + "' espera um ubyte[] (array de bytes)");
}

// ---------------------------------------------------------------------------
//  MD5: mesma saida de md5() do PHP (32 caracteres hexadecimais minusculos).
// ---------------------------------------------------------------------------
std::uint32_t md5Rotl(std::uint32_t x, int c) {
    return (x << c) | (x >> (32 - c));
}

std::string md5Hex(const std::string& input) {
    static const std::uint32_t K[64] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf,
        0x4787c62a, 0xa8304613, 0xfd469501, 0x698098d8, 0x8b44f7af,
        0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e,
        0x49b40821, 0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa,
        0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8, 0x21e1cde6,
        0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8,
        0x676f02d9, 0x8d2a4c8a, 0xfffa3942, 0x8771f681, 0x6d9d6122,
        0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
        0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039,
        0xe6db99e5, 0x1fa27cf8, 0xc4ac5665, 0xf4292244, 0x432aff97,
        0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d,
        0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1,
        0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
    static const int S[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
                              7, 12, 17, 22, 5, 9,  14, 20, 5, 9,  14, 20,
                              5, 9,  14, 20, 5, 9,  14, 20, 4, 11, 16, 23,
                              4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
                              6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21,
                              6, 10, 15, 21};

    std::uint32_t a0 = 0x67452301, b0 = 0xefcdab89;
    std::uint32_t c0 = 0x98badcfe, d0 = 0x10325476;

    std::vector<unsigned char> msg(input.begin(), input.end());
    std::uint64_t bitLen = static_cast<std::uint64_t>(msg.size()) * 8u;
    msg.push_back(0x80);
    while (msg.size() % 64 != 56) msg.push_back(0x00);
    for (int i = 0; i < 8; ++i)
        msg.push_back(static_cast<unsigned char>((bitLen >> (8 * i)) & 0xFF));

    for (std::size_t off = 0; off < msg.size(); off += 64) {
        std::uint32_t M[16];
        for (int j = 0; j < 16; ++j)
            M[j] = static_cast<std::uint32_t>(msg[off + j * 4]) |
                   (static_cast<std::uint32_t>(msg[off + j * 4 + 1]) << 8) |
                   (static_cast<std::uint32_t>(msg[off + j * 4 + 2]) << 16) |
                   (static_cast<std::uint32_t>(msg[off + j * 4 + 3]) << 24);
        std::uint32_t A = a0, B = b0, C = c0, D = d0;
        for (int i = 0; i < 64; ++i) {
            std::uint32_t F;
            int g;
            if (i < 16) {
                F = (B & C) | (~B & D);
                g = i;
            } else if (i < 32) {
                F = (D & B) | (~D & C);
                g = (5 * i + 1) % 16;
            } else if (i < 48) {
                F = B ^ C ^ D;
                g = (3 * i + 5) % 16;
            } else {
                F = C ^ (B | ~D);
                g = (7 * i) % 16;
            }
            F = F + A + K[i] + M[g];
            A = D;
            D = C;
            C = B;
            B = B + md5Rotl(F, S[i]);
        }
        a0 += A;
        b0 += B;
        c0 += C;
        d0 += D;
    }

    auto encode = [](std::uint32_t v) {
        static const char hex[] = "0123456789abcdef";
        std::string out(8, '0');
        for (int i = 0; i < 4; ++i) {
            unsigned char b = static_cast<unsigned char>((v >> (8 * i)) & 0xFF);
            out[i * 2] = hex[(b >> 4) & 0xF];
            out[i * 2 + 1] = hex[b & 0xF];
        }
        return out;
    };
    return encode(a0) + encode(b0) + encode(c0) + encode(d0);
}

bool inWebMode() { return g_web != nullptr && g_web->active; }

void requireWeb(const std::string& who) {
    if (!inWebMode())
        runtimeError("'" + who + "' so funciona no modo web. Inicie o servidor "
                     "com: djavi --web <porta>");
}

static void safeNativeLimit(std::size_t got, std::size_t maxBytes, const std::string& what) {
    if (g_djaviSafe && got > maxBytes)
        runtimeError("Modo @safe: " + what + " excedeu o limite de " +
                     std::to_string(maxBytes) + " bytes (recebido: " +
                     std::to_string(got) + " bytes).");
}

Value nativeCall(const std::string& name, const std::vector<Value>& args) {
    if (name == "md5") {
        checkArgs(args, 1, 1, "md5");
        return Value::string(md5Hex(argString(args, 0, "md5")));
    }
    if (name == "setCookie") {
        checkArgs(args, 3, 3, "setCookie");
        requireWeb("setCookie");
        std::string cookieName = argString(args, 0, "setCookie");
        std::string cookieValue = argString(args, 1, "setCookie");
        std::int64_t age = asInt(args[2]);
        auto safe = [](std::string s) {
            for (char& c : s)
                if (c == '\r' || c == '\n' || c == ';') c = ' ';
            return s;
        };
        cookieName = safe(cookieName);
        cookieValue = safe(cookieValue);
        std::string header = cookieName + "=" + cookieValue + "; Max-Age=" +
                             std::to_string(age) + "; Path=/";
        g_web->setCookies.push_back(header);
        return Value::null();
    }
    if (name == "getCookie") {
        checkArgs(args, 1, 1, "getCookie");
        requireWeb("getCookie");
        std::string cookieName = argString(args, 0, "getCookie");
        auto it = g_web->cookies.find(cookieName);
        std::string out = it == g_web->cookies.end() ? "" : it->second;
        safeNativeLimit(out.size(), 1024, "getCookie() retorno");
        return Value::string(std::move(out));
    }
    if (name == "webGet") {
        checkArgs(args, 1, 1, "webGet");
        requireWeb("webGet");
        std::string field = argString(args, 0, "webGet");
        std::string out;
        auto p = g_web->get.find(field);
        if (p != g_web->get.end()) out = p->second;
        else {
            auto q = g_web->post.find(field);
            if (q != g_web->post.end()) out = q->second;
        }
        safeNativeLimit(out.size(), 400, "webGet() retorno");
        return Value::string(std::move(out));
    }
    if (name == "webGetFile") {
        checkArgs(args, 1, 1, "webGetFile");
        requireWeb("webGetFile");
        std::string field = argString(args, 0, "webGetFile");
        auto it = g_web->files.find(field);
        if (it == g_web->files.end()) {
            auto arr = std::make_shared<Array>();
            return Value::array(std::move(arr));
        }
        safeNativeLimit(it->second.size(), 8 * 1024 * 1024, "webGetFile() retorno");
        return bytesToArrayValue(it->second);
    }
    if (name == "uniform") {
        checkArgs(args, 2, 2, "uniform");
        std::int64_t lo = asInt(args[0]);
        std::int64_t hi = asInt(args[1]);
        if (lo > hi) std::swap(lo, hi);
        static thread_local std::mt19937_64 rng(std::random_device{}());
        std::uniform_int_distribution<std::int64_t> dist(lo, hi);
        return Value::integer(dist(rng));
    }
    if (name == "encrypt") {
        checkArgs(args, 2, 2, "encrypt");
        std::string key = argString(args, 0, "encrypt");
        std::string text = argString(args, 1, "encrypt");
        return bytesToArrayValue(aesEncryptText(key, text));
    }
    if (name == "decrypt") {
        checkArgs(args, 2, 2, "decrypt");
        std::string key = argString(args, 0, "decrypt");
        std::vector<std::uint8_t> data = valueToBytes(args[1], "decrypt");
        return Value::string(aesDecryptText(key, data));
    }
    if (name == "mysql_connect") {
        return mysqlConnect(args);
    }
    if (name == "environment.get") {
        checkArgs(args, 1, 2, "environment.get");
        std::string key = argString(args, 0, "environment.get");
        const char* v = std::getenv(key.c_str());
        if (v) return Value::string(v);
        return Value::string(args.size() == 2 ? argString(args, 1, "environment.get")
                                              : "");
    }
    if (name == "environment.has") {
        checkArgs(args, 1, 1, "environment.has");
        return Value::boolean(
            std::getenv(argString(args, 0, "environment.has").c_str()) != nullptr);
    }
    if (name == "environment.set") {
        checkArgs(args, 2, 2, "environment.set");
        std::string key = argString(args, 0, "environment.set");
        std::string value = argString(args, 1, "environment.set");
#ifdef _WIN32
        if (_putenv_s(key.c_str(), value.c_str()) != 0)
            runtimeError("nao consegui definir a variavel de ambiente '" + key + "'");
#else
        if (setenv(key.c_str(), value.c_str(), 1) != 0)
            runtimeError("nao consegui definir a variavel de ambiente '" + key + "'");
#endif
        return Value::null();
    }
    if (name == "environment.remove") {
        checkArgs(args, 1, 1, "environment.remove");
        std::string key = argString(args, 0, "environment.remove");
#ifdef _WIN32
        _putenv_s(key.c_str(), "");
#else
        unsetenv(key.c_str());
#endif
        return Value::null();
    }

    if (name == "hardware") {
        checkArgs(args, 3, 3, "hardware");
        std::int64_t valor = asInt(args[0]);
        std::string reg = toString(args[1]);
        static const char* regsOk[] = {"al","ah","ax","bl","bh","bx","cl","ch","cx","dl","dh","dx","si","di","bp","sp","eax","ebx","ecx","edx","esi","edi","ebp","esp","rax","rbx","rcx","rdx","rsi","rdi","rbp","rsp","r8","r9","r10","r11","r12","r13","r14","r15","flags","eflags","rflags",nullptr};
        bool regOk = false;
        for (int i=0; regsOk[i]; ++i) if (reg == regsOk[i]) { regOk = true; break; }
        if (!regOk) runtimeError("registrador desconhecido em hardware(): " + reg);
        static std::unordered_map<std::string, std::int64_t> regs;
        regs[reg] = valor;
        if (args[2].kind != Value::Kind::Null) {
            std::int64_t intr = asInt(args[2]);
            if (intr < 0 || intr > 0xFF) runtimeError("interrupcao invalida em hardware(): " + std::to_string(intr));
            regs["__last_interrupt__"] = intr;
            // Subconjunto seguro: BIOS real nao e chamada na VM Linux.
        }
        return Value::null();
    }

    if (name == "exists") {
        checkArgs(args, 1, 1, "exists");
        std::error_code ec;
        return Value::boolean(fs::exists(argString(args, 0, "exists"), ec));
    }
    if (name == "isFile") {
        checkArgs(args, 1, 1, "isFile");
        std::error_code ec;
        return Value::boolean(fs::is_regular_file(argString(args, 0, "isFile"), ec));
    }
    if (name == "isDir") {
        checkArgs(args, 1, 1, "isDir");
        std::error_code ec;
        return Value::boolean(fs::is_directory(argString(args, 0, "isDir"), ec));
    }
    if (name == "getSize") {
        checkArgs(args, 1, 1, "getSize");
        std::error_code ec;
        auto n = fs::file_size(argString(args, 0, "getSize"), ec);
        if (ec) runtimeError("nao consegui obter o tamanho de '" +
                             argString(args, 0, "getSize") + "'");
        return Value::integer(static_cast<std::int64_t>(n));
    }
    if (name == "readText" || name == "std.file.read") {
        checkArgs(args, 1, 1, "readText");
        std::string path = argString(args, 0, "readText");
        if (g_djaviSafe) {
            std::error_code ec;
            auto n = fs::file_size(path, ec);
            if (!ec) safeNativeLimit(n, 50 * 1024 * 1024, "readText() arquivo");
        }
        std::string text = readWholeFile(path);
        safeNativeLimit(text.size(), 50 * 1024 * 1024, "readText() retorno");
        return Value::string(std::move(text));
    }
    if (name == "writeText" || name == "std.file.write") {
        checkArgs(args, 2, 2, "writeText");
        writeWholeFile(argString(args, 0, "writeText"),
                       argString(args, 1, "writeText"), false);
        return Value::null();
    }
    if (name == "appendText") {
        checkArgs(args, 2, 2, "appendText");
        writeWholeFile(argString(args, 0, "appendText"),
                       argString(args, 1, "appendText"), true);
        return Value::null();
    }
    if (name == "remove") {
        checkArgs(args, 1, 1, "remove");
        std::error_code ec;
        return Value::boolean(fs::remove(argString(args, 0, "remove"), ec));
    }
    if (name == "rename") {
        checkArgs(args, 2, 2, "rename");
        std::error_code ec;
        fs::rename(argString(args, 0, "rename"), argString(args, 1, "rename"), ec);
        return Value::boolean(!ec);
    }
    if (name == "copy") {
        checkArgs(args, 2, 2, "copy");
        std::error_code ec;
        fs::copy_file(argString(args, 0, "copy"), argString(args, 1, "copy"),
                      fs::copy_options::overwrite_existing, ec);
        return Value::boolean(!ec);
    }
    if (name == "mkdir") {
        checkArgs(args, 1, 1, "mkdir");
        std::error_code ec;
        return Value::boolean(fs::create_directory(argString(args, 0, "mkdir"), ec));
    }
    if (name == "mkdirRecurse") {
        checkArgs(args, 1, 1, "mkdirRecurse");
        std::error_code ec;
        return Value::boolean(fs::create_directories(
            argString(args, 0, "mkdirRecurse"), ec) || !ec);
    }
    if (name == "rmdir") {
        checkArgs(args, 1, 1, "rmdir");
        std::error_code ec;
        return Value::boolean(fs::remove(argString(args, 0, "rmdir"), ec));
    }
    if (name == "rmdirRecurse") {
        checkArgs(args, 1, 1, "rmdirRecurse");
        std::error_code ec;
        return Value::boolean(fs::remove_all(argString(args, 0, "rmdirRecurse"), ec) > 0);
    }
    if (name == "getcwd") {
        checkArgs(args, 0, 0, "getcwd");
        std::error_code ec;
        auto p = fs::current_path(ec);
        if (ec) runtimeError("nao consegui obter a pasta atual");
        return Value::string(p.string());
    }
    if (name == "chdir") {
        checkArgs(args, 1, 1, "chdir");
        std::error_code ec;
        fs::current_path(argString(args, 0, "chdir"), ec);
        return Value::boolean(!ec);
    }
    if (name == "tempDir") {
        checkArgs(args, 0, 0, "tempDir");
        std::error_code ec;
        auto p = fs::temp_directory_path(ec);
        return Value::string(ec ? std::string("/tmp") : p.string());
    }
    if (name == "baseName") {
        checkArgs(args, 1, 1, "baseName");
        return Value::string(fs::path(argString(args, 0, "baseName")).filename().string());
    }
    if (name == "dirName") {
        checkArgs(args, 1, 1, "dirName");
        return Value::string(fs::path(argString(args, 0, "dirName")).parent_path().string());
    }
    if (name == "extension") {
        checkArgs(args, 1, 1, "extension");
        return Value::string(fs::path(argString(args, 0, "extension")).extension().string());
    }
    if (name == "absolutePath") {
        checkArgs(args, 1, 1, "absolutePath");
        std::error_code ec;
        auto p = fs::absolute(argString(args, 0, "absolutePath"), ec);
        return Value::string(ec ? argString(args, 0, "absolutePath") : p.string());
    }
    if (name == "isAbsolute") {
        checkArgs(args, 1, 1, "isAbsolute");
        return Value::boolean(fs::path(argString(args, 0, "isAbsolute")).is_absolute());
    }

    runtimeError("funcao nativa desconhecida: " + name);
}

class VM {
public:
    Value makeObject(const std::string& name, const std::vector<Value>& args);
    Value invokeObject(const Value& receiver, const std::string& method, const std::vector<Value>& args);
    const djavi::bc::ClassInfo* findClassInfo(const std::string& name) const;

    int run(const djavi::bc::Program& program, int argc, char** argv) {
        program_ = &program;
        classIndex_.clear();
        for (std::size_t i = 0; i < program.classes.size(); ++i)
            classIndex_[program.classes[i].name] = i;
        globals_.clear();
        globals_.reserve(program.globals.size());
        for (std::size_t i = 0; i < program.globals.size(); ++i)
            globals_.push_back(makeCell(Value::null()));
        joinFinishedThreads();

        std::vector<Value> none;
        (void)callRoot(0, none);

        std::vector<Value> mainArgs;
        if (program.entryPassArgs) {
            const auto& mainFn = program.functions[program.entry];
            if (mainFn.isSafe) {
                if (argc > 50)
                    runtimeError("Modo @safe: args excedeu o limite de 50 elementos (recebido: " +
                                 std::to_string(argc) + ").");
                for (int i = 0; i < argc; ++i) {
                    std::string s = argv[i] ? argv[i] : "";
                    if (s.size() > 400)
                        runtimeError("Modo @safe: args[" + std::to_string(i) +
                                     "] excedeu o limite de 400 bytes (recebido: " +
                                     std::to_string(s.size()) + " bytes).");
                }
            }
            auto arr = std::make_shared<Array>();
            for (int i = 0; i < argc; ++i)
                arr->items.push_back(makeCell(Value::string(argv[i] ? argv[i] : "")));
            mainArgs.push_back(Value::array(std::move(arr)));
        }

        Value result = callRoot(program.entry, mainArgs);
        {
            std::vector<std::shared_ptr<ThreadInfo>> toJoin;
            {
                std::lock_guard<std::mutex> lock(threadsMutex_);
                for (auto& t : threads_) {
                    if (t) { t->stop = true; if (t->th.joinable()) toJoin.push_back(t); }
                }
            }
            for (auto& t : toJoin) {
                if (t->th.joinable()) t->th.join();
                t->done = true;
            }
        }
        joinFinishedThreads();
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
        std::string className;
        std::string methodName;
        bool safe = false;
    };

    struct Handler {
        std::size_t frameIndex = 0;
        std::size_t stackBase = 0;
        std::size_t catchPc = 0;
    };

    struct ThreadInfo {
        std::thread th;
        std::atomic<bool> stop{false};
        std::atomic<bool> done{false};
    };

    const djavi::bc::Program* program_ = nullptr;
    std::vector<Cell> globals_;
    std::vector<Value> stack_;
    std::vector<Frame> frames_;
    std::vector<Handler> handlers_;
    std::mutex threadsMutex_;
    std::vector<std::shared_ptr<ThreadInfo>> threads_;
    std::unordered_map<std::string, std::size_t> classIndex_;

    void joinFinishedThreads() {
        std::vector<std::shared_ptr<ThreadInfo>> toJoin;
        {
            std::lock_guard<std::mutex> lock(threadsMutex_);
            for (auto& t : threads_) {
                if (t && t->done && t->th.joinable()) toJoin.push_back(t);
            }
        }
        for (auto& t : toJoin) {
            if (t->th.joinable()) t->th.join();
        }
    }

    std::int64_t startThread(std::uint32_t funcId, std::vector<Value> args) {
        if (funcId >= program_->functions.size())
            runtimeError("funcao invalida para thread");
        auto info = std::make_shared<ThreadInfo>();
        std::weak_ptr<ThreadInfo> weak = info;
        const djavi::bc::Program* prog = program_;
        auto globals = globals_;
        info->th = std::thread([weak, prog, globals, funcId, args]() mutable {
            try {
                VM vm;
                vm.runThread(*prog, globals, funcId, args, weak);
            } catch (...) {
            }
            if (auto p = weak.lock()) p->done = true;
        });
        std::lock_guard<std::mutex> lock(threadsMutex_);
        for (std::size_t i = 0; i < threads_.size(); ++i) {
            if (!threads_[i] || (threads_[i]->done && !threads_[i]->th.joinable())) {
                threads_[i] = info;
                return static_cast<std::int64_t>(i);
            }
        }
        threads_.push_back(info);
        return static_cast<std::int64_t>(threads_.size() - 1);
    }

    void stopThread(std::int64_t id) {
        std::shared_ptr<ThreadInfo> t;
        {
            std::lock_guard<std::mutex> lock(threadsMutex_);
            if (id < 0 || static_cast<std::size_t>(id) >= threads_.size() || !threads_[static_cast<std::size_t>(id)])
                runtimeError("handler de thread invalido: " + std::to_string(id));
            t = threads_[static_cast<std::size_t>(id)];
        }
        t->stop = true;
        if (t->th.joinable()) t->th.join();
        t->done = true;
        joinFinishedThreads();
    }

    void runThread(const djavi::bc::Program& program, std::vector<Cell> globals,
                   std::uint32_t funcId, const std::vector<Value>& args,
                   std::weak_ptr<ThreadInfo> control) {
        program_ = &program;
        classIndex_.clear();
        for (std::size_t i = 0; i < program.classes.size(); ++i)
            classIndex_[program.classes[i].name] = i;
        globals_ = std::move(globals);
        threadControl_ = control;
        threaded_ = true;
        (void)callRoot(funcId, args);
    }

    void checkThreadStop() {
        if (!threaded_) return;
        if (auto p = threadControl_.lock()) {
            if (p->stop) throw VmException("__thread_stop__");
        } else {
            throw VmException("__thread_stop__");
        }
    }

    std::weak_ptr<ThreadInfo> threadControl_;
    bool threaded_ = false;

    Value pop() {
        if (stack_.empty()) runtimeError("pilha vazia");
        Value v = stack_.back();
        stack_.pop_back();
        return v;
    }

    void push(Value v) {
        if (!frames_.empty() && frames_.back().safe && v.kind == Value::Kind::String)
            safeLimit(v.s.size(), 4024, "string");
        stack_.push_back(std::move(v));
    }

    bool inSafe() const { return !frames_.empty() && frames_.back().safe; }

    void safeLimit(std::size_t got, std::size_t maxBytes, const std::string& what) {
        if (inSafe() && got > maxBytes)
            runtimeError("Modo @safe: " + what + " excedeu o limite de " +
                         std::to_string(maxBytes) + " bytes (recebido: " +
                         std::to_string(got) + " bytes).");
    }

    void safeLimitAlways(std::size_t got, std::size_t maxBytes, const std::string& what) {
        if (got > maxBytes)
            runtimeError("Modo @safe: " + what + " excedeu o limite de " +
                         std::to_string(maxBytes) + " bytes (recebido: " +
                         std::to_string(got) + " bytes).");
    }

    void safeString(const std::string& s, const std::string& what = "string") {
        safeLimit(s.size(), 4024, what);
    }

    void pushStringSafe(std::string s, std::size_t maxBytes, const std::string& what) {
        safeLimit(s.size(), maxBytes, what);
        push(Value::string(std::move(s)));
    }

    void pushFrame(std::uint32_t id, const std::vector<Value>& args) {
        if (id >= program_->functions.size())
            runtimeError("funcao invalida no bytecode");
        const auto& fn = program_->functions[id];
        if (args.size() > fn.paramCount)
            runtimeError("argumentos demais para a funcao '" + fn.name + "'");
        if (frames_.size() >= 4096)
            runtimeError("estouro de pilha: ha chamadas demais em andamento");

        Frame fr;
        fr.funcIndex = id;
        fr.argc = args.size();
        fr.stackBase = stack_.size();
        fr.safe = fn.isSafe;
        // detect method frame name Class.method#arity
        {
            const std::string& nm = fn.name;
            std::size_t hash = nm.rfind('#');
            std::size_t dot = nm.rfind('.', hash == std::string::npos ? nm.size() : hash);
            if (dot != std::string::npos) {
                std::string cls = nm.substr(0, dot);
                if (classIndex_.count(cls)) {
                    fr.className = cls;
                    std::string m = nm.substr(dot + 1);
                    if (hash != std::string::npos && hash > dot) m = nm.substr(dot + 1, hash - dot - 1);
                    fr.methodName = m;
                }
            }
        }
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
        if (!frames_.empty()) {
            std::size_t current = frames_.size() - 1;
            while (!handlers_.empty() &&
                   handlers_.back().frameIndex >= current)
                handlers_.pop_back();
        }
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
        while (frames_.size() > depth) {
            try {
                checkThreadStop();
                dispatch();
            } catch (const VmException& e) {
                if (threaded_ && e.message == "__thread_stop__") return Value::null();
                recover(e.message);
            }
        }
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

    static constexpr const char* PTR_ERR =
        "Amiguinho(a), você fez merda com um ponteiro! Evite usar isso, você não está em 1980!";

    Value& pointerCell(const Value& v) {
        const Value& r = deref(v);
        if (r.kind != Value::Kind::Pointer || !r.ref) runtimeError(PTR_ERR);
        if (r.ref->kind == Value::Kind::Deleted) runtimeError(PTR_ERR);
        return *r.ref;
    }

    void recover(const std::string& message) {
        if (handlers_.empty()) throw VmException(message);
        Handler h = handlers_.back();
        handlers_.pop_back();
        while (!handlers_.empty() &&
               handlers_.back().frameIndex > h.frameIndex)
            handlers_.pop_back();
        if (h.frameIndex >= frames_.size()) throw VmException(message);
        frames_.resize(h.frameIndex + 1);
        if (stack_.size() > h.stackBase) stack_.resize(h.stackBase);
        Frame& f = frames_.back();
        f.pc = h.catchPc;
        push(Value::object(makeException(message)));
    }

    void step() {
        try {
            dispatch();
        } catch (const VmException& e) {
            recover(e.message);
        } catch (const std::bad_alloc&) {
            recover("memoria insuficiente");
        } catch (const std::exception& e) {
            recover(e.what());
        }
    }

    void dispatch() {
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
        case Op::MakeAssoc: {
            std::uint32_t n = readU32(code, f.pc);
            auto aa = std::make_shared<AssocArray>();
            std::vector<std::pair<std::string, Value>> tmp(n);
            for (std::uint32_t i = 0; i < n; ++i) {
                std::uint32_t pos = n - 1 - i;
                Value val = normalize(pop());
                Value key = pop();
                tmp[pos] = {assocKeyString(key), std::move(val)};
            }
            for (auto& kv : tmp) {
                if (aa->items.find(kv.first) == aa->items.end()) aa->order.push_back(kv.first);
                aa->items[kv.first] = makeCell(std::move(kv.second));
            }
            push(Value::assoc(std::move(aa)));
            break;
        }
        case Op::IndexGet: {
            Value idx = pop();
            Value base = pop();
            const Value& b = deref(base);
            if (b.kind == Value::Kind::AssocArray) {
                std::string k = assocKeyString(idx);
                auto it = b.aarr->items.find(k);
                if (it == b.aarr->items.end())
                    runtimeError("Ei cara, você gerou um ArrayIndexOutOfBoundsException, aprenda mexer em arrays!");
                push(derefCopy(*it->second));
            } else {
                int i = requireIndex(idx);
                if (b.kind == Value::Kind::Array) {
                    if (i < 0 || static_cast<std::size_t>(i) >= b.arr->items.size())
                        runtimeError("Ei cara, você gerou um ArrayIndexOutOfBoundsException, aprenda mexer em arrays!");
                    push(derefCopy(*b.arr->items[static_cast<std::size_t>(i)]));
                } else if (b.kind == Value::Kind::String) {
                    if (i < 0 || static_cast<std::size_t>(i) >= b.s.size())
                        runtimeError("Ei cara, você gerou um ArrayIndexOutOfBoundsException, aprenda mexer em arrays!");
                    push(Value::character(
                        static_cast<unsigned char>(b.s[static_cast<std::size_t>(i)])));
                } else {
                    runtimeError("so posso indexar vetores, textos ou arrays associativos");
                }
            }
            break;
        }
        case Op::IndexRef: {
            Value idx = pop();
            Value base = pop();
            if (base.kind == Value::Kind::Ref) {
                const Value& arrValue = deref(*base.ref);
                if (arrValue.kind == Value::Kind::AssocArray) {
                    std::string k = assocKeyString(idx);
                    auto& aa = *arrValue.aarr;
                    auto it = aa.items.find(k);
                    if (it == aa.items.end()) {
                        aa.order.push_back(k);
                        auto cell = makeCell(Value::null());
                        aa.items[k] = cell;
                        push(Value::reference(cell));
                    } else {
                        push(Value::reference(it->second));
                    }
                    break;
                }
            } else {
                Value normalized = normalize(base);
                if (normalized.kind == Value::Kind::AssocArray)
                    runtimeError("nao consegui alterar este array associativo");
            }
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
                runtimeError("so posso alterar elementos de vetores ou arrays associativos");
            int i = requireIndex(idx);
            if (i < 0 || static_cast<std::size_t>(i) >= arrValue->arr->items.size())
                runtimeError("Ei cara, você gerou um ArrayIndexOutOfBoundsException, aprenda mexer em arrays!");
            cell = arrValue->arr->items[static_cast<std::size_t>(i)];
            push(Value::reference(cell));
            break;
        }
        case Op::IndexHas: {
            // pilha: base, key (key empilhada por ultimo)
            Value key = pop();
            Value base = pop();
            const Value& b = deref(base);
            if (b.kind == Value::Kind::AssocArray) {
                std::string k = assocKeyString(key);
                push(Value::boolean(b.aarr->items.find(k) != b.aarr->items.end()));
            } else if (b.kind == Value::Kind::Array) {
                int i = requireIndex(key);
                push(Value::boolean(i >= 0 && static_cast<std::size_t>(i) < b.arr->items.size()));
            } else {
                push(Value::boolean(false));
            }
            break;
        }
        case Op::IndexDel: {
            Value key = pop();
            Value base = pop();
            const Value& b = deref(base);
            if (b.kind == Value::Kind::AssocArray) {
                std::string k = assocKeyString(key);
                auto it = b.aarr->items.find(k);
                if (it != b.aarr->items.end()) {
                    b.aarr->items.erase(it);
                    b.aarr->order.erase(std::remove(b.aarr->order.begin(), b.aarr->order.end(), k), b.aarr->order.end());
                    push(Value::boolean(true));
                } else {
                    push(Value::boolean(false));
                }
            } else {
                runtimeError("'remove' so funciona em arrays associativos");
            }
            break;
        }
        case Op::Len: {
            Value v = pop();
            const Value& r = deref(v);
            if (r.kind == Value::Kind::Array)
                push(Value::integer(static_cast<std::int64_t>(r.arr->items.size())));
            else if (r.kind == Value::Kind::AssocArray)
                push(Value::integer(static_cast<std::int64_t>(r.aarr->items.size())));
            else if (r.kind == Value::Kind::String)
                push(Value::integer(static_cast<std::int64_t>(r.s.size())));
            else
                runtimeError("length so funciona em vetores, arrays associativos e textos");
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
            if (inSafe() && n.kind == Value::Kind::String) safeString(n.s, "string");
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
            Value* r = (v.kind == Value::Kind::Ref && v.ref) ? v.ref.get() : &v;
            if (r->kind == Value::Kind::Quantic) {
                // observacao por leitura/conversao textual
                int st = quanticObserve(*r);
                push(Value::string(quanticName(static_cast<std::int8_t>(st))));
            } else {
                // fifo: conversao nao consome (consome apenas impressao/retorno)
                if (r->kind == Value::Kind::Fifo)
                    push(Value::string(r->fifo ? r->fifo->data : ""));
                else
                    push(Value::string(toString(v)));
            }
            break;
        }
        case Op::ToStringNum: {
            Value v = pop();
            if (!isNumericValue(v))
                runtimeError("o sufixo '.to!string' so pode ser usado em valores numericos");
            push(Value::string(toString(v)));
            break;
        }
        case Op::ToBool: {
            Value v = pop();
            push(Value::boolean(truthy(v)));
            break;
        }
        case Op::QuanticAll: {
            push(Value::quantic(2));
            break;
        }
        case Op::ToFifo: {
            Value v = pop();
            Value* r = (v.kind == Value::Kind::Ref && v.ref) ? v.ref.get() : &v;
            std::string data;
            if (r->kind == Value::Kind::Fifo) {
                data = r->fifo ? r->fifo->data : "";
            } else if (r->kind == Value::Kind::Quantic) {
                data = quanticName(static_cast<std::int8_t>(quanticCurrent(*r)));
            } else {
                data = toString(*r);
            }
            if (data.size() > 1024)
                runtimeError(FIFO_OVERFLOW);
            push(Value::makeFifo(data));
            break;
        }
        case Op::ToQuantic: {
            Value v = pop();
            const Value& r = deref(v);
            if (r.kind == Value::Kind::Quantic) {
                push(derefCopy(r));
            } else if (r.kind == Value::Kind::Bool) {
                push(Value::quantic(r.b ? 1 : 0));
            } else if (r.kind == Value::Kind::Int || r.kind == Value::Kind::Char) {
                push(Value::quantic(asInt(r) != 0 ? 1 : 0));
            } else if (r.kind == Value::Kind::String) {
                std::string s = lowerCopy(stripCopy(r.s));
                if (s == "true") push(Value::quantic(1));
                else if (s == "false") push(Value::quantic(0));
                else if (s == "all") push(Value::quantic(2));
                else runtimeError("valor invalido para quantic: '" + r.s + "'");
            } else if (r.kind == Value::Kind::Null) {
                push(Value::quantic(0));
            } else {
                runtimeError("nao consegui converter esse valor para quantic");
            }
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
        case Op::Return: {
            if (!stack_.empty()) {
                Value& top = stack_.back();
                Value* rv = (top.kind == Value::Kind::Ref && top.ref) ? top.ref.get() : &top;
                if (rv->kind == Value::Kind::Fifo) {
                    std::string out = rv->fifo ? rv->fifo->data : std::string();
                    if (rv->fifo) rv->fifo->data.clear();
                    stack_.back() = Value::makeFifo(out);
                } else if (rv->kind == Value::Kind::Quantic) {
                    quanticObserve(*rv);
                }
            }
            doReturn();
            break;
        }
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
            auto consumePrint = [&](Value& v) -> std::string {
                Value* r = &v;
                if (r->kind == Value::Kind::Ref && r->ref) r = r->ref.get();
                if (r->kind == Value::Kind::Fifo) {
                    std::string out = r->fifo ? r->fifo->data : std::string();
                    if (r->fifo) r->fifo->data.clear();
                    return out;
                }
                if (r->kind == Value::Kind::Quantic) {
                    int st = quanticObserve(*r);
                    return quanticName(static_cast<std::int8_t>(st));
                }
                return toString(*r);
            };
            if (inWebMode()) {
                for (auto& v : vals) g_web->output += consumePrint(v);
                if (newline) g_web->output += '\n';
            } else {
                for (auto& v : vals) std::cout << consumePrint(v);
                if (newline) std::cout << '\n';
            }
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
                if (inWebMode())
                    runtimeError("Falha de verificacao (assert) em " + file +
                                 ":" + std::to_string(line));
                std::cerr << "Falha de verificacao (assert) em " << file << ":"
                          << line << "\n";
                std::abort();
            }
            break;
        }
        case Op::BuiltinTime: push(Value::string(nowString())); break;
        case Op::BuiltinOs: push(Value::string(osName())); break;
        case Op::BuiltinCpu: push(Value::string(cpuName())); break;
        case Op::BuiltinMe: push(Value::string(g_selfPath)); break;
        case Op::JsonGet: {
            Value path = pop();
            Value url = pop();
            Value jv;
            {
                SafeFlagGuard guard(inSafe());
                jv = getJsonValue(toString(url), toString(path), inSafe());
            }
            if (inSafe() && jv.kind == Value::Kind::String && jv.s.size() > 2024)
                runtimeError("Modo @safe: getJson() retorno excedeu o limite de 2024 bytes (recebido: " +
                             std::to_string(jv.s.size()) + " bytes).");
            push(std::move(jv));
            break;
        }
        case Op::JsonPut: {
            Value body = pop();
            Value url = pop();
            Value statusRef = pop();
            if (statusRef.kind != Value::Kind::Ref || !statusRef.ref)
                runtimeError("putJson: o argumento 'status' precisa ser uma variavel (global/ref)");
            Value jv;
            {
                SafeFlagGuard guard(inSafe());
                jv = putJsonValue(toString(url), toString(body), inSafe());
            }
            *statusRef.ref = Value::integer(static_cast<std::int64_t>(jv.status));
            if (inSafe() && jv.kind == Value::Kind::String && jv.s.size() > 2024)
                runtimeError("Modo @safe: putJson() retorno excedeu o limite de 2024 bytes (recebido: " +
                             std::to_string(jv.s.size()) + " bytes).");
            push(std::move(jv));
            break;
        }
        case Op::JsonGetLocal: {
            Value path = pop();
            Value jsonText = pop();
            Value jv;
            {
                SafeFlagGuard guard(inSafe());
                jv = getJsonLocalValue(toString(jsonText), toString(path), inSafe());
            }
            if (inSafe() && jv.kind == Value::Kind::String && jv.s.size() > 2024)
                runtimeError("Modo @safe: getJsonLocal() retorno excedeu o limite de 2024 bytes (recebido: " +
                             std::to_string(jv.s.size()) + " bytes).");
            push(std::move(jv));
            break;
        }
        case Op::JsonStatus: {
            Value v = pop();
            push(Value::integer(deref(v).status));
            break;
        }
        case Op::System: {
            Value command = pop();
            push(Value::string(runCommand(toString(command))));
            break;
        }
        case Op::ReadLine: {
            if (inWebMode())
                runtimeError("Ops! Para a entrada no modo web apenas use funções que recebam GET e POST!");
            std::string line;
            if (std::getline(std::cin, line)) line += '\n';
            if (inSafe() && line.size() > 1024)
                runtimeError("Modo @safe: readln() excedeu o limite de 1024 bytes (recebido: " +
                             std::to_string(line.size()) + " bytes).");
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
        case Op::StringIndexOf: {
            Value needle = pop();
            Value hay = pop();
            std::string hs = toString(hay);
            std::string ns = toString(needle);
            std::string::size_type pos = hs.find(ns);
            if (pos == std::string::npos)
                push(Value::integer(-1));
            else
                push(Value::integer(static_cast<std::int64_t>(pos)));
            break;
        }
        case Op::StringCanFind: {
            Value needle = pop();
            Value hay = pop();
            std::string hs = toString(hay);
            std::string ns = toString(needle);
            push(Value::boolean(hs.find(ns) != std::string::npos));
            break;
        }
        case Op::StringLastIndexOf: {
            Value needle = pop();
            Value hay = pop();
            std::string hs = toString(hay);
            std::string ns = toString(needle);
            std::string::size_type pos = hs.rfind(ns);
            if (pos == std::string::npos)
                push(Value::integer(-1));
            else
                push(Value::integer(static_cast<std::int64_t>(pos)));
            break;
        }
        case Op::StringSplit: {
            Value delim = pop();
            Value base = pop();
            std::string text = toString(base);
            std::string sep = toString(delim);
            auto arr = std::make_shared<Array>();
            if (sep.empty()) {
                if (!text.empty())
                    arr->items.push_back(makeCell(Value::string(text)));
            } else {
                std::size_t start = 0;
                while (true) {
                    std::size_t pos = text.find(sep, start);
                    if (pos == std::string::npos) {
                        arr->items.push_back(makeCell(
                            Value::string(text.substr(start))));
                        break;
                    }
                    arr->items.push_back(makeCell(
                        Value::string(text.substr(start, pos - start))));
                    start = pos + sep.size();
                }
            }
            push(Value::array(std::move(arr)));
            break;
        }
        case Op::StringReplace: {
            Value repl = pop();
            Value needle = pop();
            Value hay = pop();
            std::string s = toString(hay);
            std::string from = toString(needle);
            std::string to = toString(repl);
            if (from.empty()) {
                push(Value::string(s));
                break;
            }
            std::string out;
            out.reserve(s.size());
            std::string::size_type start = 0;
            while (true) {
                std::string::size_type pos = s.find(from, start);
                if (pos == std::string::npos) {
                    out.append(s, start, std::string::npos);
                    break;
                }
                out.append(s, start, pos - start);
                out.append(to);
                start = pos + from.size();
            }
            push(Value::string(out));
            break;
        }
        case Op::StringSubstring: {
            Value endV = pop();
            Value startV = pop();
            Value base = pop();
            push(Value::string(djSubstring(toString(base), asInt(startV), asInt(endV))));
            break;
        }
        case Op::StringCount: {
            Value needle = pop();
            Value base = pop();
            push(Value::integer(djCount(toString(base), toString(needle))));
            break;
        }
        case Op::Exit: {
            Value codev = pop();
            std::exit(static_cast<int>(asInt(codev)));
            break;
        }
        case Op::NewObject: {
            std::uint32_t nameIdx = readU32(code, f.pc);
            std::uint32_t argc = readU32(code, f.pc);
            if (nameIdx >= program_->strings.size())
                runtimeError("classe invalida no bytecode");
            std::vector<Value> args(argc);
            for (std::uint32_t i = 0; i < argc; ++i)
                args[argc - 1 - i] = pop();
            push(makeObject(program_->strings[nameIdx], args));
            break;
        }
        case Op::Invoke: {
            std::uint32_t nameIdx = readU32(code, f.pc);
            std::uint32_t argc = readU32(code, f.pc);
            if (nameIdx >= program_->strings.size())
                runtimeError("metodo invalido no bytecode");
            std::vector<Value> args(argc);
            for (std::uint32_t i = 0; i < argc; ++i)
                args[argc - 1 - i] = pop();
            Value receiver = pop();
            push(invokeObject(receiver, program_->strings[nameIdx], args));
            break;
        }
        case Op::SuperInit: {
            std::uint32_t argc = readU32(code, f.pc);
            std::vector<Value> args(argc);
            for (std::uint32_t i = 0; i < argc; ++i) args[argc - 1 - i] = pop();
            Value receiver = pop();
            // find base class of current frame's class
            const Frame& cf = frames_.back();
            const auto* ci = findClassInfo(cf.className);
            if (!ci || ci->base.empty()) runtimeError("super(...) usado sem classe base");
            const auto* base = findClassInfo(ci->base);
            if (!base) runtimeError("classe base nao encontrada");
            bool found = false;
            for (const auto& ctor : base->ctors) {
                if (ctor.arity == args.size()) {
                    std::vector<Value> cargs; cargs.push_back(receiver); cargs.insert(cargs.end(), args.begin(), args.end());
                    (void)callRoot(ctor.funcId, cargs); found = true; break;
                }
            }
            if (!found && !args.empty()) runtimeError("construtor da classe base '" + base->name + "' com " + std::to_string(args.size()) + " argumento(s) nao foi encontrado");
            push(Value::null());
            break;
        }
        case Op::SuperInvoke: {
            std::uint32_t nameIdx = readU32(code, f.pc);
            std::uint32_t argc = readU32(code, f.pc);
            if (nameIdx >= program_->strings.size()) runtimeError("metodo invalido no bytecode");
            std::string mname = program_->strings[nameIdx];
            std::vector<Value> args(argc);
            for (std::uint32_t i = 0; i < argc; ++i) args[argc - 1 - i] = pop();
            Value receiver = pop();
            const Frame& cf = frames_.back();
            const auto* ci = findClassInfo(cf.className);
            if (!ci || ci->base.empty()) runtimeError("super." + mname + "() usado sem classe base");
            const auto* base = findClassInfo(ci->base);
            if (!base) runtimeError("classe base nao encontrada");
            bool found = false;
            for (const auto& m : base->methods) {
                if (m.name == mname && m.arity == args.size()) {
                    std::vector<Value> cargs; cargs.push_back(receiver); cargs.insert(cargs.end(), args.begin(), args.end());
                    push(callRoot(m.funcId, cargs)); found = true; break;
                }
            }
            if (!found) runtimeError("o metodo '." + mname + "()' nao existe na classe base " + base->name);
            break;
        }
        case Op::ObjectField: {
            std::uint32_t nameIdx = readU32(code, f.pc);
            if (nameIdx >= program_->strings.size())
                runtimeError("campo invalido no bytecode");
            Value receiver = pop();
            push(objectField(receiver, program_->strings[nameIdx]));
            break;
        }
        case Op::ObjectFieldRef: {
            std::uint32_t nameIdx = readU32(code, f.pc);
            if (nameIdx >= program_->strings.size())
                runtimeError("campo invalido no bytecode");
            Value receiver = pop();
            push(objectFieldRef(receiver, program_->strings[nameIdx]));
            break;
        }
        case Op::NativeCall: {
            std::uint32_t nameIdx = readU32(code, f.pc);
            std::uint32_t argc = readU32(code, f.pc);
            if (nameIdx >= program_->strings.size())
                runtimeError("funcao nativa invalida no bytecode");
            std::vector<Value> args(argc);
            for (std::uint32_t i = 0; i < argc; ++i)
                args[argc - 1 - i] = pop();
            Value nv;
            {
                SafeFlagGuard guard(inSafe());
                nv = nativeCall(program_->strings[nameIdx], args);
            }
            push(std::move(nv));
            break;
        }
        case Op::ThreadSleep: {
            Value v = pop();
            std::int64_t ms = asInt(v);
            if (ms < 0) ms = 0;
            if (threaded_) {
                auto start = std::chrono::steady_clock::now();
                while (true) {
                    checkThreadStop();
                    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - start).count();
                    std::int64_t remain = ms - elapsed;
                    if (remain <= 0) break;
                    std::this_thread::sleep_for(std::chrono::milliseconds(remain > 20 ? 20 : remain));
                }
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(ms));
            }
            break;
        }
        case Op::ThreadStart: {
            std::uint32_t fnId = readU32(code, f.pc);
            std::uint32_t argc = readU32(code, f.pc);
            std::vector<Value> args(argc);
            for (std::uint32_t i = 0; i < argc; ++i)
                args[argc - 1 - i] = pop();
            push(Value::integer(startThread(fnId, std::move(args))));
            break;
        }
        case Op::ThreadStop: {
            Value v = pop();
            stopThread(asInt(v));
            break;
        }
        case Op::AddrOf: {
            Value v = pop();
            if (v.kind != Value::Kind::Ref || !v.ref)
                runtimeError(PTR_ERR);
            push(Value::pointer(v.ref));
            break;
        }
        case Op::Deref: {
            Value v = pop();
            const Value& r = deref(v);
            if (r.kind == Value::Kind::Pointer) {
                Value& cell = pointerCell(r); (void)cell;
                push(Value::reference(r.ref));
            } else {
                runtimeError(PTR_ERR);
            }
            break;
        }
        case Op::DeleteRef: {
            Value v = pop();
            auto closeIfLibrary = [](Value& cell){
                if (cell.kind == Value::Kind::Object && cell.obj && cell.obj->type == "Library" && cell.obj->nativeHandle) {
#ifdef _WIN32
                    FreeLibrary(static_cast<HMODULE>(cell.obj->nativeHandle));
#else
                    dlclose(cell.obj->nativeHandle);
#endif
                    cell.obj->nativeHandle = nullptr;
                    cell.obj->closed = true;
                }
            };
            if (v.kind == Value::Kind::Ref && v.ref) {
                closeIfLibrary(*v.ref);
                *v.ref = Value::deleted();
            } else {
                const Value& r = v; // don't deref-deleted
                if (r.kind == Value::Kind::Pointer && r.ref) {
                    if (r.ref->kind != Value::Kind::Deleted) closeIfLibrary(*r.ref);
                    *r.ref = Value::deleted();
                } else if (r.kind == Value::Kind::Ref && r.ref) {
                    closeIfLibrary(*r.ref);
                    *r.ref = Value::deleted();
                } else {
                    runtimeError(PTR_ERR);
                }
            }
            break;
        }
        case Op::LoadLibrary: {
            Value name = pop();
            ObjectPtr obj = std::make_shared<Object>();
            obj->type = "Library";
            obj->path = toString(name);
            obj->closed = false;
            obj->nativeHandle = openNativeLibrary(obj->path);
            push(Value::object(obj));
            break;
        }
        case Op::ForeignCall: {
            std::uint32_t nameIdx = readU32(code, f.pc);
            std::uint32_t argc = readU32(code, f.pc);
            if (nameIdx >= program_->strings.size())
                runtimeError("metodo externo invalido no bytecode");
            std::vector<Value> args(argc);
            for (std::uint32_t i = 0; i < argc; ++i)
                args[argc - 1 - i] = pop();
            Value base = pop();
            push(foreignCall(base, program_->strings[nameIdx], args));
            break;
        }
        case Op::TryBegin: {
            std::int32_t target = readI32(code, f.pc);
            if (target < 0 || static_cast<std::size_t>(target) > code.size())
                runtimeError("alvo de catch invalido no bytecode");
            Handler h;
            h.frameIndex = frames_.size() - 1;
            h.stackBase = stack_.size();
            h.catchPc = static_cast<std::size_t>(target);
            handlers_.push_back(h);
            break;
        }
        case Op::TryEnd:
            if (!handlers_.empty()) handlers_.pop_back();
            break;
        case Op::Throw: {
            Value v = pop();
            const Value& r = deref(v);
            if (r.kind == Value::Kind::Object && r.obj &&
                r.obj->type == "Exception")
                throw VmException(r.obj->message);
            runtimeError("'throw' espera um objeto Exception");
        }
        }
    }
};

const djavi::bc::ClassInfo* VM::findClassInfo(const std::string& name) const {
    auto it = classIndex_.find(name);
    if (it == classIndex_.end()) return nullptr;
    return &program_->classes[it->second];
}

const char* DJAVI_PROP_ERROR =
    "Erro ao tentar ler ou escrever valor e sessão de proriedade em arquivos de propriedades, evite sinais estranhos e tente de novo!";

std::string trimPropSpaces(const std::string& s) {
    std::size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

void validatePropText(const std::string& s, std::size_t maxLen, bool minOne) {
    if ((minOne && s.empty()) || s.size() > maxLen ||
        s.find('\'') != std::string::npos ||
        s.find('"') != std::string::npos ||
        s.find('=') != std::string::npos)
        runtimeError(DJAVI_PROP_ERROR);
}

void loadPropLines(Object& obj, const std::string& path) {
    std::ifstream in(path, std::ios::in);
    if (!in)
        runtimeError("nao consegui abrir o arquivo de propriedades '" + path +
                     "' para leitura");
    obj.propLines.clear();
    std::string line;
    std::string currentSection;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string trimmed = trimPropSpaces(line);
        if (trimmed.empty() || trimmed[0] == '#' || trimmed[0] == ';') {
            Object::PropLine pl;
            pl.kind = Object::PropLine::Kind::Other;
            pl.raw = line;
            obj.propLines.push_back(std::move(pl));
            continue;
        }
        if (trimmed[0] == '[') {
            std::size_t close = trimmed.find(']', 1);
            if (close == std::string::npos) runtimeError(DJAVI_PROP_ERROR);
            std::string section = trimPropSpaces(trimmed.substr(1, close - 1));
            validatePropText(section, 64, true);
            Object::PropLine pl;
            pl.kind = Object::PropLine::Kind::Section;
            pl.section = std::move(section);
            obj.propLines.push_back(std::move(pl));
            currentSection = obj.propLines.back().section;
            continue;
        }
        std::size_t eq = trimmed.find('=');
        if (eq == std::string::npos) {
            Object::PropLine pl;
            pl.kind = Object::PropLine::Kind::Other;
            pl.raw = line;
            obj.propLines.push_back(std::move(pl));
            continue;
        }
        std::string key = trimPropSpaces(trimmed.substr(0, eq));
        std::string value = trimPropSpaces(trimmed.substr(eq + 1));
        validatePropText(currentSection, 64, true);
        validatePropText(key, 32, true);
        validatePropText(value, 512, false);
        Object::PropLine pl;
        pl.kind = Object::PropLine::Kind::Property;
        pl.section = currentSection;
        pl.key = std::move(key);
        pl.value = std::move(value);
        obj.propLines.push_back(std::move(pl));
    }
    if (in.bad())
        runtimeError("falha ao ler o arquivo de propriedades '" + path + "'");
}

void savePropLines(Object& obj, const std::string& path) {
    std::ofstream out(path, std::ios::out | std::ios::trunc);
    if (!out)
        runtimeError("nao consegui abrir o arquivo de propriedades '" + path +
                     "' para escrita");
    for (const auto& pl : obj.propLines) {
        if (pl.kind == Object::PropLine::Kind::Section)
            out << "[" << pl.section << "]\n";
        else if (pl.kind == Object::PropLine::Kind::Property)
            out << pl.key << " = " << pl.value << "\n";
        else
            out << pl.raw << "\n";
        if (!out)
            runtimeError("nao consegui escrever no arquivo de propriedades '" +
                         path + "'");
    }
    out.flush();
    if (!out)
        runtimeError("nao consegui escrever no arquivo de propriedades '" +
                     path + "'");
}

std::pair<std::string, std::string> parsePropKey(const std::string& key) {
    auto readPart = [&](std::size_t& i) -> std::string {
        if (i < key.size() && key[i] == '\'') {
            ++i;
            std::size_t start = i;
            while (i < key.size() && key[i] != '\'') ++i;
            if (i >= key.size()) runtimeError(DJAVI_PROP_ERROR);
            std::string part = key.substr(start, i - start);
            ++i;
            return part;
        }
        std::size_t start = i;
        while (i < key.size() && key[i] != '.') ++i;
        return key.substr(start, i - start);
    };
    std::size_t i = 0;
    std::string section = readPart(i);
    if (i >= key.size() || key[i] != '.')
        runtimeError("chave de propriedade invalida: use 'sessao.propriedade'");
    ++i;
    std::string prop = readPart(i);
    if (i != key.size()) runtimeError(DJAVI_PROP_ERROR);
    validatePropText(section, 64, true);
    validatePropText(prop, 32, true);
    return {section, prop};
}

Value VM::invokeObject(const Value& receiver, const std::string& method,
                   const std::vector<Value>& args) {
    Object& obj = requireObject(receiver, "objeto");

    if (!obj.className.empty()) {
        const auto* ci = findClassInfo(obj.className);
        if (!ci) runtimeError("classe '" + obj.className + "' nao encontrada");
        // find method by name+arity (most-derived already in ci.methods)
        for (const auto& m : ci->methods) {
            if (m.name == method && m.arity == args.size()) {
                std::vector<Value> cargs;
                cargs.reserve(args.size() + 1);
                cargs.push_back(receiver);
                cargs.insert(cargs.end(), args.begin(), args.end());
                return callRoot(m.funcId, cargs);
            }
        }
        runtimeError("o metodo '." + method + "()' nao existe em " + obj.className);
    }

    if (obj.type == "File") {
        ensureOpenStream(obj);
        if (method == "writeln" || method == "write") {
            for (const auto& a : args) *obj.stream << toString(a);
            if (method == "writeln") *obj.stream << '\n';
            if (!*obj.stream)
                runtimeError("falha ao escrever no arquivo '" + obj.path + "'");
            obj.stream->flush();
            return Value::null();
        }
        if (method == "close") {
            closeObject(obj);
            return Value::null();
        }
        if (method == "flush") {
            obj.stream->flush();
            return Value::null();
        }
        if (method == "readln") {
            std::string line;
            if (std::getline(*obj.stream, line)) line += '\n';
            if (inSafe() && line.size() > 2024)
                runtimeError("Modo @safe: File.readln() excedeu o limite de 2024 bytes (recebido: " +
                             std::to_string(line.size()) + " bytes).");
            return Value::string(std::move(line));
        }
        if (method == "readText" || method == "read") {
            if (inSafe()) {
                std::error_code ec;
                auto n = fs::file_size(obj.path, ec);
                if (!ec) safeLimit(n, 50 * 1024 * 1024, "File.readText() arquivo");
            }
            std::ostringstream ss;
            ss << obj.stream->rdbuf();
            std::string text = ss.str();
            if (inSafe() && text.size() > 50 * 1024 * 1024)
                runtimeError("Modo @safe: File.readText() excedeu o limite de 50 megabytes (recebido: " +
                             std::to_string(text.size()) + " bytes).");
            return Value::string(std::move(text));
        }
        if (method == "eof")
            return Value::boolean(obj.stream->eof());
        if (method == "tell")
            return Value::integer(static_cast<std::int64_t>(obj.stream->tellg()));
        if (method == "seek") {
            checkArgs(args, 1, 1, "seek");
            obj.stream->clear();
            obj.stream->seekg(static_cast<std::streamoff>(argInt(args, 0, "seek")));
            return Value::null();
        }
        if (method == "isOpen" || method == "is_open")
            return Value::boolean(obj.stream->is_open());
        runtimeError("Erro de interpolação quântica: Você tentou chamar um método ou objeto quântico, algo que não existe mas existe ao mesmo tempo em sua mente e não na hora em que eu fui medir ou usar!");
    }

    if (obj.type == "TcpSocket") {
        if (method == "connect") {
            connectObject(obj);
            return Value::null();
        }
        if (method == "send") {
            checkArgs(args, 1, 1, "send");
            sendText(obj, argString(args, 0, "send"));
            return Value::null();
        }
        if (method == "sendLine") {
            checkArgs(args, 1, 1, "sendLine");
            sendText(obj, argString(args, 0, "sendLine") + "\n");
            return Value::null();
        }
        if (method == "receive") {
            std::string out = receiveText(obj, false, inSafe() ? 2024 : 0);
            return Value::string(std::move(out));
        }
        if (method == "receiveLine") {
            std::string out = receiveText(obj, true, inSafe() ? 2024 : 0);
            return Value::string(std::move(out));
        }
        if (method == "close") {
            closeObject(obj);
            return Value::null();
        }
        runtimeError("Erro de interpolação quântica: Você tentou chamar um método ou objeto quântico, algo que não existe mas existe ao mesmo tempo em sua mente e não na hora em que eu fui medir ou usar!");
    }

    if (obj.type == "Exception")
        runtimeError("Erro de interpolação quântica: Você tentou chamar um método ou objeto quântico, algo que não existe mas existe ao mesmo tempo em sua mente e não na hora em que eu fui medir ou usar!");
    if (obj.type == "Library") {
        if (method == "close") {
            if (obj.nativeHandle) {
#ifdef _WIN32
                FreeLibrary(static_cast<HMODULE>(obj.nativeHandle));
#else
                dlclose(obj.nativeHandle);
#endif
                obj.nativeHandle = nullptr;
            }
            obj.closed = true;
            return Value::null();
        }
        runtimeError("Erro de interpolação quântica: Você tentou chamar um método ou objeto quântico, algo que não existe mas existe ao mesmo tempo em sua mente e não na hora em que eu fui medir ou usar!");
    }

    if (obj.type == "MySQL") {
        if (method == "close") {
            obj.closed = true;
            obj.mysqlConnected = false;
            obj.mysqlQueried = false;
            obj.mysqlRows.clear();
            obj.mysqlCols.clear();
            obj.mysqlCursor = 0;
            obj.mysqlAffected = 0;
            return Value::null();
        }
        if (method == "query") {
            mysqlEnsureConnected(obj);
            checkArgs(args, 1, 1, "query");
            std::string sql = argString(args, 0, "query");
            obj.mysqlRows.clear();
            obj.mysqlCols.clear();
            obj.mysqlCursor = 0;
            obj.mysqlAffected = 0;
            obj.mysqlQueried = true;

            if (obj.host == "__mock__") {
                // Mock simples para testes locais/deterministicos.
                auto up = sql;
                for (auto& c : up) c = (char)std::toupper((unsigned char)c);
                auto has = [&](const std::string& s){ return up.find(s) != std::string::npos; };
                if (has("SINTAXE_ERRADA") || has("SELEC ")) {
                    runtimeError("Ops! Clausula para MySQL tem erro e não segue o padrão SQL, formule melhor!");
                }
                if (has("SELECT") && has("MODELO") && has("CARROS")) {
                    if (has("WHERE") && has("BILL GATES")) {
                        obj.mysqlCols = {"modelo"};
                        // suporta dois modelos se tabela mock "dois" estiver indicada
                        if (obj.dbName == "Automoveis2") {
                            obj.mysqlRows.push_back({{"modelo","Tesla Model S"}});
                            obj.mysqlRows.push_back({{"modelo","Porsche Taycan"}});
                        } else {
                            obj.mysqlRows.push_back({{"modelo","Tesla Model S"}});
                        }
                    } else {
                        obj.mysqlCols = {"modelo"};
                    }
                } else if (has("SELECT") && has("NOME") && has("USUARIOS")) {
                    obj.mysqlCols = {"nome","idade"};
                    obj.mysqlRows.push_back({{"nome","Ana"},{"idade","20"}});
                    obj.mysqlRows.push_back({{"nome","Beto"},{"idade","30"}});
                } else if (has("SELECT")) {
                    // SELECT generico: sem linhas
                    obj.mysqlCols = {"valor"};
                } else if (has("INSERT") || has("UPDATE") || has("DELETE") || has("CREATE") || has("DROP")) {
                    obj.mysqlAffected = 0;
                } else {
                    // comando desconhecido no mock
                    obj.mysqlAffected = 0;
                }
                if (!obj.mysqlRows.empty()) obj.mysqlAffected = (std::int64_t)obj.mysqlRows.size();
                return Value::null();
            }

            MysqlRunResult r = runMysqlCommand(obj, sql, true);
            if (r.exitCode != 0) {
                std::string out = r.out;
                if (out.find("ERROR") != std::string::npos || out.find("error") != std::string::npos) {
                    runtimeError("Ops! Clausula para MySQL tem erro e não segue o padrão SQL, formule melhor!");
                }
                runtimeError("Ops! Clausula para MySQL tem erro e não segue o padrão SQL, formule melhor!");
            }
            std::string out = r.out;
            if (inSafe() && out.size() > 8 * 1024 * 1024)
                runtimeError("Modo @safe: MySQL query() excedeu o limite de 8 megabytes (recebido: " +
                             std::to_string(out.size()) + " bytes).");
            std::size_t avail = approxMemAvailable();
            if (avail != static_cast<std::size_t>(-1) && out.size() > avail) {
                runtimeError("Ops! Você não tem tanta memória para suportar o resultado requerido do banco, banco gordo demais!");
            }
            if (out.empty()) {
                // comando sem resultado (INSERT/UPDATE/DELETE): tenta ROW_COUNT()
                MysqlRunResult rc = runMysqlCommand(obj, "SELECT ROW_COUNT()", true);
                if (rc.exitCode == 0 && !rc.out.empty()) {
                    // formato: header ROW_COUNT() \n valor
                    std::vector<std::string> l2; std::string c2;
                    for (size_t i=0;i<rc.out.size();++i){ if(rc.out[i]=='\n'){l2.push_back(c2); c2.clear();} else if(rc.out[i]!='\r') c2.push_back(rc.out[i]); }
                    l2.push_back(c2);
                    if (l2.size() >= 2) {
                        try { obj.mysqlAffected = std::stoll(l2.back()); } catch (...) { obj.mysqlAffected = 0; }
                    }
                }
                return Value::null();
            }
            std::vector<std::string> lines;
            std::string cur;
            for (std::size_t i = 0; i < out.size(); ++i) {
                if (out[i] == '\n') { lines.push_back(cur); cur.clear(); }
                else if (out[i] == '\r') { }
                else cur.push_back(out[i]);
            }
            lines.push_back(cur);
            if (!lines.empty() && lines.back().empty()) lines.pop_back();
            if (lines.empty()) { obj.mysqlAffected = 0; return Value::null(); }
            auto splitTabs = [](const std::string& line){
                std::vector<std::string> cols;
                std::string c;
                for (size_t i=0;i<line.size();++i){ if(line[i]=='\t'){cols.push_back(c); c.clear();} else c.push_back(line[i]); }
                cols.push_back(c);
                return cols;
            };
            obj.mysqlCols = splitTabs(lines[0]);
            bool looksTable = obj.mysqlCols.size() > 1 || (lines.size() > 1);
            if (!looksTable) {
                // pode ser resultado escalar de comando; trata como sem linhas
                obj.mysqlAffected = 0; obj.mysqlCols.clear(); return Value::null();
            }
            for (std::size_t i = 1; i < lines.size(); ++i) {
                if (lines[i].empty() && i + 1 == lines.size()) continue;
                std::vector<std::string> vals = splitTabs(lines[i]);
                std::vector<std::pair<std::string,std::string>> row;
                for (std::size_t c = 0; c < obj.mysqlCols.size(); ++c) {
                    std::string v = (c < vals.size()) ? vals[c] : "NULL";
                    if (v == "NULL") v = "";
                    row.push_back({obj.mysqlCols[c], v});
                }
                obj.mysqlRows.push_back(std::move(row));
            }
            obj.mysqlAffected = static_cast<std::int64_t>(obj.mysqlRows.size());
            return Value::null();
        }
        if (method == "lines") {
            if (!obj.mysqlConnected || obj.closed) return Value::integer(-9);
            mysqlEnsureQueried(obj);
            return Value::integer(obj.mysqlAffected);
        }
        if (method == "ready") {
            mysqlEnsureQueried(obj);
            return Value::boolean(obj.mysqlCursor < obj.mysqlRows.size());
        }
        if (method == "mysql_fetch_array") {
            mysqlEnsureQueried(obj);
            if (obj.mysqlCursor >= obj.mysqlRows.size()) {
                // retorna array associativo vazio
                return Value::assoc(std::make_shared<AssocArray>());
            }
            auto row = obj.mysqlRows[obj.mysqlCursor++];
            auto aa = std::make_shared<AssocArray>();
            for (auto& kv : row) {
                if (aa->items.find(kv.first) == aa->items.end()) aa->order.push_back(kv.first);
                aa->items[kv.first] = makeCell(Value::string(kv.second));
            }
            return Value::assoc(std::move(aa));
        }
        runtimeError("Erro de interpolação quântica: Você tentou chamar um método ou objeto quântico, algo que não existe mas existe ao mesmo tempo em sua mente e não na hora em que eu fui medir ou usar!");
    }

    if (obj.type == "Samba") {
        auto norm = [](std::string p)->std::string {
            for (auto& c: p) if (c=='\\') c='/';
            while (p.size() > 1 && p.back()=='/') p.pop_back();
            if (p.empty()) p = "/";
            if (p[0] != '/') p = "/" + p;
            return p;
        };
        auto baseName = [&](const std::string& p)->std::string {
            std::size_t q = p.find_last_of("/\\");
            return q==std::string::npos ? p : p.substr(q+1);
        };
        auto joinPath = [&](const std::string& a, const std::string& b)->std::string {
            if (a.empty() || a=="/") return "/" + (b.size() && b[0]=='/'?b.substr(1):b);
            if (b.empty()) return a;
            if (a.back()=='/') return a + (b[0]=='/'?b.substr(1):b);
            return a + "/" + (b[0]=='/'?b.substr(1):b);
        };
        if (method == "close") {
            obj.closed = true;
            obj.smbConnected = false;
            return Value::null();
        }
        if (method == "list") {
            smbEnsureConnected(obj);
            checkArgs(args, 1, 1, "list");
            std::string path = norm(argString(args, 0, "list"));
            std::vector<std::string> parts = splitSmbPath(path);
            auto arr = std::make_shared<Array>();

            if (obj.host == "__mock__") {
                if (parts.empty()) {
                    arr->items.push_back(makeCell(Value::string("/C$")));
                    arr->items.push_back(makeCell(Value::string("/Public")));
                } else if (parts.size() == 1 && parts[0] == "C$") {
                    arr->items.push_back(makeCell(Value::string("/C$/Windows")));
                    arr->items.push_back(makeCell(Value::string("/C$/bootmgr.bcd")));
                } else {
                    std::string prefix = "/";
                    for (size_t i=0;i<parts.size();++i){ if(i) prefix += "/"; prefix += parts[i]; }
                    if (prefix == "/C$/Windows/System32/Drivers/etc") {
                        arr->items.push_back(makeCell(Value::string(prefix + "/host")));
                    }
                }
                return Value::array(std::move(arr));
            }

            if (parts.empty()) {
                SmbRunResult r = runSmbListShares(obj);
                std::string e2 = smbCheckError(r.out);
                if (r.exitCode!=0 && !e2.empty()) runtimeError("Nao consegui listar o servidor Samba: " + e2);
                if (r.exitCode!=0) runtimeError("Nao consegui listar o servidor Samba em " + obj.host);
                std::string line;
                for (size_t i=0;i<=r.out.size();++i) {
                    if (i==r.out.size() || r.out[i]=='\n') {
                        if (line.rfind("Disk|",0)==0) {
                            size_t a = 5;
                            size_t b = line.find('|', a);
                            std::string name = (b==std::string::npos)? line.substr(a) : line.substr(a,b-a);
                            name = trimSmb(name);
                            if (!name.empty() && name != "IPC$") {
                                arr->items.push_back(makeCell(Value::string("/" + name)));
                            }
                        }
                        line.clear();
                    } else if (r.out[i]!='\r') line.push_back(r.out[i]);
                }
                return Value::array(std::move(arr));
            }

            std::string share = parts[0];
            std::string subdir;
            for (size_t i=1;i<parts.size();++i) { if (!subdir.empty()) subdir += "/"; subdir += parts[i]; }
            std::string cmd = "cd " + shellQuote(subdir.empty()?"/":subdir) + "; ls";
            SmbRunResult r = runSmbShareCommand(obj, share, cmd);
            std::string err = smbCheckError(r.out);
            if (r.exitCode!=0 && !err.empty()) runtimeError("Nao consegui listar '" + path + "' no servidor Samba: " + err);
            if (r.exitCode!=0) runtimeError("Nao consegui listar '" + path + "' no servidor Samba");

            std::string line;
            std::string prefix = "/" + share;
            if (!subdir.empty()) prefix += "/" + subdir;
            for (size_t i=0;i<=r.out.size();++i) {
                if (i==r.out.size() || r.out[i]=='\n') {
                    std::string t = line;
                    if (t.find("NT_STATUS_")!=std::string::npos || t.find("Domain=")!=std::string::npos ||
                        t.find("OS=")!=std::string::npos || t.find("Server=")!=std::string::npos ||
                        t.find("smb:")!=std::string::npos || t.find("blocks of size")!=std::string::npos ||
                        t.find("blocks available")!=std::string::npos || t.find("tree connect")!=std::string::npos) { line.clear(); continue; }
                    std::string raw = t;
                    size_t s0=0; while(s0<raw.size() && (raw[s0]==' '||raw[s0]=='\t')) s0++;
                    if (s0>=raw.size()) { line.clear(); continue; }
                    std::vector<std::string> cols;
                    std::string curc; int sp=0;
                    for (size_t k=s0;k<raw.size();++k){
                        if (raw[k]==' '||raw[k]=='\t'){ sp++; if (sp>=2 && !curc.empty()){ cols.push_back(curc); curc.clear(); sp=0; } else if (sp==1 && !curc.empty()){ curc.push_back(' ');} }
                        else { if (sp==1 && !curc.empty()) { curc.push_back(' '); sp=0; } sp=0; curc.push_back(raw[k]); }
                    }
                    if (!curc.empty()) { while(!curc.empty() && curc.back()==' ') curc.pop_back(); if(!curc.empty()) cols.push_back(curc); }
                    if (cols.empty()) { line.clear(); continue; }
                    std::string name = cols[0];
                    while(!name.empty() && name.back()==' ') name.pop_back();
                    if (name.empty() || name=="." || name==".." || name.find("blocks")!=std::string::npos) { line.clear(); continue; }
                    arr->items.push_back(makeCell(Value::string(joinPath(prefix, name))));
                    line.clear();
                } else if (r.out[i]!='\r') line.push_back(r.out[i]);
            }
            return Value::array(std::move(arr));
        }
        if (method == "get") {
            smbEnsureConnected(obj);
            checkArgs(args, 1, 1, "get");
            std::string path = norm(argString(args, 0, "get"));
            std::vector<std::string> parts = splitSmbPath(path);
            if (parts.size() < 2) runtimeError("Nao consegui baixar '" + path + "': informe o compartilhamento e o arquivo (ex.: /C$/pasta/arquivo.txt)");
            std::string local = baseName(parts.back());
            if (local.empty()) runtimeError("Nao consegui baixar '" + path + "': caminho invalido");

            if (obj.host == "__mock__") {
                std::ofstream out(local, std::ios::binary);
                if (!out) runtimeError("Nao consegui baixar '" + path + "': falha ao criar arquivo local");
                out << "conteudo-mock:" << path;
                return Value::null();
            }

            std::string share = parts[0];
            std::string remote;
            for (size_t i=1;i<parts.size();++i){ if(!remote.empty()) remote += "\\\\"; remote += parts[i]; }
            std::string cmd = "get " + shellQuote(remote) + " " + shellQuote(local);
            SmbRunResult r = runSmbShareCommand(obj, share, cmd);
            std::string err = smbCheckError(r.out);
            if (err.empty() && r.out.find("getting file") == std::string::npos && r.exitCode != 0) err = "falha ao copiar arquivo";
            if (err.empty() && r.out.find("NT_STATUS_") != std::string::npos) err = smbCheckError(r.out);
            if (!err.empty()) runtimeError("Nao consegui baixar '" + path + "' do servidor Samba: " + err);
            if (r.out.find("getting file") == std::string::npos && r.exitCode != 0) {
                runtimeError("Nao consegui baixar '" + path + "' do servidor Samba");
            }
            return Value::null();
        }
        if (method == "copy") {
            smbEnsureConnected(obj);
            checkArgs(args, 2, 2, "copy");
            std::string localPath = argString(args, 0, "copy");
            std::string remotePath = norm(argString(args, 1, "copy"));
            std::vector<std::string> parts = splitSmbPath(remotePath);
            if (parts.empty()) runtimeError("Nao consegui copiar para '" + remotePath + "': caminho remoto invalido");
            std::error_code ecf; if (!fs::exists(localPath, ecf)) runtimeError("Nao consegui copiar '" + localPath + "': arquivo local nao encontrado");

            if (obj.host == "__mock__") {
                return Value::null();
            }

            std::string rawRemote = argString(args, 1, "copy");
            bool toDir = !rawRemote.empty() && (rawRemote.back()=='/' || rawRemote.back()=='\\');
            std::string share = parts[0];
            std::string remote;
            if (parts.size() == 1) {
                remote = baseName(localPath);
            } else {
                for (size_t i=1;i<parts.size();++i){ if(!remote.empty()) remote += "\\\\"; remote += parts[i]; }
                if (toDir) remote = remote + "\\\\" + baseName(localPath);
            }
            if (remote.empty()) remote = baseName(localPath);
            std::string cmd = "put " + shellQuote(localPath) + " " + shellQuote(remote);
            SmbRunResult r = runSmbShareCommand(obj, share, cmd);
            std::string err = smbCheckError(r.out);
            if (!err.empty()) runtimeError("Nao consegui copiar '" + localPath + "' para '" + remotePath + "' no servidor Samba: " + err);
            if (r.out.find("putting file") == std::string::npos && r.exitCode != 0) {
                runtimeError("Nao consegui copiar '" + localPath + "' para '" + remotePath + "' no servidor Samba");
            }
            return Value::null();
        }
        if (method == "delete") {
            smbEnsureConnected(obj);
            checkArgs(args, 1, 1, "delete");
            std::string path = norm(argString(args, 0, "delete"));
            std::vector<std::string> parts = splitSmbPath(path);
            if (parts.size() < 2) runtimeError("Nao consegui deletar '" + path + "': informe o compartilhamento e o arquivo");

            if (obj.host == "__mock__") {
                return Value::null();
            }

            std::string share = parts[0];
            std::string remote;
            for (size_t i=1;i<parts.size();++i){ if(!remote.empty()) remote += "\\\\"; remote += parts[i]; }
            std::string cmd = "del " + shellQuote(remote);
            SmbRunResult r = runSmbShareCommand(obj, share, cmd);
            std::string err = smbCheckError(r.out);
            if (!err.empty()) runtimeError("Nao consegui deletar '" + path + "' no servidor Samba: " + err);
            if (r.exitCode != 0) runtimeError("Nao consegui deletar '" + path + "' no servidor Samba");
            return Value::null();
        }
        runtimeError("Erro de interpolação quântica: Você tentou chamar um método ou objeto quântico, algo que não existe mas existe ao mesmo tempo em sua mente e não na hora em que eu fui medir ou usar!");
    }

    if (obj.type == "Properties") {
        if (obj.closed)
            runtimeError("o objeto Properties '" + obj.path + "' ja esta fechado");
        if (method == "close") {
            checkArgs(args, 0, 0, "close");
            obj.closed = true;
            obj.propLines.clear();
            return Value::null();
        }
        if (method == "getProperty") {
            checkArgs(args, 1, 1, "getProperty");
            auto key = parsePropKey(argString(args, 0, "getProperty"));
            for (const auto& pl : obj.propLines) {
                if (pl.kind == Object::PropLine::Kind::Property &&
                    pl.section == key.first && pl.key == key.second)
                    return Value::string(pl.value);
            }
            return Value::string("");
        }
        if (method == "setProperty") {
            checkArgs(args, 2, 2, "setProperty");
            auto key = parsePropKey(argString(args, 0, "setProperty"));
            std::string value = argString(args, 1, "setProperty");
            validatePropText(value, 512, false);
            bool sectionFound = false;
            bool propFound = false;
            for (auto& pl : obj.propLines) {
                if (pl.kind == Object::PropLine::Kind::Section &&
                    pl.section == key.first)
                    sectionFound = true;
                if (pl.kind == Object::PropLine::Kind::Property &&
                    pl.section == key.first && pl.key == key.second) {
                    pl.value = value;
                    propFound = true;
                    break;
                }
            }
            if (!propFound) {
                if (!sectionFound) {
                    Object::PropLine sec;
                    sec.kind = Object::PropLine::Kind::Section;
                    sec.section = key.first;
                    obj.propLines.push_back(std::move(sec));
                }
                Object::PropLine pl;
                pl.kind = Object::PropLine::Kind::Property;
                pl.section = key.first;
                pl.key = key.second;
                pl.value = value;
                obj.propLines.push_back(std::move(pl));
            }
            savePropLines(obj, obj.path);
            return Value::null();
        }
        runtimeError("o metodo '." + method + "()' nao existe em Properties");
    }
    runtimeError("Erro de interpolação quântica: Você tentou chamar um método ou objeto quântico, algo que não existe mas existe ao mesmo tempo em sua mente e não na hora em que eu fui medir ou usar!");
}


Value VM::makeObject(const std::string& name, const std::vector<Value>& args) {
    // user-defined class?
    {
        std::string q = name;
        auto itc = classIndex_.find(q);
        if (itc == classIndex_.end()) {
            // try simple name match
            for (const auto& kv : classIndex_) {
                if (kv.first == name || (kv.first.size() > name.size() && kv.first.rfind("." + name) == kv.first.size() - name.size() - 1)) { q = kv.first; itc = classIndex_.find(q); break; }
            }
        }
        if (itc != classIndex_.end()) {
            const auto& ci = program_->classes[itc->second];
            auto obj = std::make_shared<Object>();
            obj->type = ci.name;
            obj->className = ci.name;
            for (const auto& f : ci.fields) obj->fields[f] = makeCell(Value::null());
            Value self = Value::object(obj);
            // call ctor matching arity
            bool found = false;
            for (const auto& ctor : ci.ctors) {
                if (ctor.arity == args.size()) {
                    std::vector<Value> cargs;
                    cargs.reserve(args.size() + 1);
                    cargs.push_back(self);
                    cargs.insert(cargs.end(), args.begin(), args.end());
                    (void)callRoot(ctor.funcId, cargs);
                    found = true;
                    break;
                }
            }
            if (!found && !args.empty()) {
                runtimeError("construtor da classe '" + ci.name + "' com " + std::to_string(args.size()) + " argumento(s) nao foi encontrado");
            }
            return self;
        }
    }

    auto obj = std::make_shared<Object>();
    obj->type = name;

    if (name == "Exception") {
        if (!args.empty()) obj->message = toString(args[0]);
        return Value::object(std::move(obj));
    }

    if (name == "Properties") {
        checkArgs(args, 1, 1, "Properties");
        obj->path = argString(args, 0, "Properties");
        std::error_code ec;
        if (!fs::is_regular_file(obj->path, ec))
            runtimeError("nao consegui abrir o arquivo de propriedades '" +
                         obj->path + "' para leitura");
        if (inSafe()) {
            auto n = fs::file_size(obj->path, ec);
            if (!ec) safeLimit(n, 50 * 1024 * 1024, "Properties arquivo");
        }
        loadPropLines(*obj, obj->path);
        obj->closed = false;
        return Value::object(std::move(obj));
    }

    if (name == "File") {
        checkArgs(args, 1, 2, "File");
        obj->path = argString(args, 0, "File");
        obj->mode = args.size() >= 2 ? argString(args, 1, "File") : "r";
        if (obj->mode.empty()) obj->mode = "r";

        std::ios::openmode mode = std::ios::in;
        char first = obj->mode[0];
        if (first == 'w') mode = std::ios::out | std::ios::trunc;
        else if (first == 'a') mode = std::ios::out | std::ios::app;
        else mode = std::ios::in;
        if (obj->mode.find('+') != std::string::npos)
            mode |= std::ios::in | std::ios::out;
        if (obj->mode.find('b') != std::string::npos)
            mode |= std::ios::binary;

        obj->stream = std::make_shared<std::fstream>(obj->path, mode);
        if (!obj->stream->is_open())
            runtimeError("nao consegui abrir o arquivo '" + obj->path +
                         "' no modo '" + obj->mode + "'");
        obj->closed = false;
        return Value::object(std::move(obj));
    }

    if (name == "TcpSocket") {
        checkArgs(args, 2, 2, "TcpSocket");
        obj->host = argString(args, 0, "TcpSocket");
        obj->port = argInt(args, 1, "TcpSocket");
        if (obj->port < 1 || obj->port > 65535)
            runtimeError("porta TCP invalida: " + std::to_string(obj->port));
        return Value::object(std::move(obj));
    }

    if (name == "Samba") {
        checkArgs(args, 3, 3, "Samba");
        obj->host = argString(args, 0, "Samba");
        obj->smbUser = argString(args, 1, "Samba");
        obj->smbPass = argString(args, 2, "Samba");
        obj->closed = false;
        if (obj->host == "__mock__") {
            obj->smbConnected = true;
            return Value::object(std::move(obj));
        }
        std::string bin = findSmbclientBin();
        if (bin.empty()) runtimeError("nao consegui encontrar o cliente 'smbclient' no sistema");
        // Testa conexao listando compartilhamentos.
        SmbRunResult r = runSmbListShares(*obj);
        std::string err = smbCheckError(r.out);
        if (r.exitCode != 0 && err.empty()) err = "nao consegui conectar ao servidor Samba em " + obj->host;
        if (!err.empty() && r.exitCode != 0) runtimeError("nao consegui conectar ao servidor Samba: " + err);
        obj->smbConnected = true;
        return Value::object(std::move(obj));
    }

    runtimeError("a classe '" + name + "' ainda nao foi implementada");
}


#ifndef DJAVI_VM_NO_MAIN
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
#endif // DJAVI_VM_NO_MAIN

} // namespace

// Executa bytecode Djavi com um contexto web (usado pelo servidor embutido
// no compilador, comando "djavi --web <porta>"). Tambem compilado dentro do
// executavel djavi (-DDJAVI_VM_NO_MAIN), por isso fica fora do main abaixo.
int djavi::runBytecodeWeb(const std::vector<std::uint8_t>& bytecode,
                          const std::string& programName,
                          djavi::WebRequest& req) {
    djavi::WebRequest* prev = g_web;
    std::string prevSelf = g_selfPath;
    g_selfPath = programName;
    req.active = true;
    req.output.clear();
    req.error.clear();
    g_web = &req;

    int rc = 0;
    try {
        auto program = djavi::bc::deserialize(bytecode.data(), bytecode.size());
        VM vm;
        std::vector<char> arg0(programName.begin(), programName.end());
        arg0.push_back('\0');
        char* argv[1] = {arg0.data()};
        (void)vm.run(program, 1, argv);
    } catch (const VmException& e) {
        req.error = e.message;
        rc = 1;
    } catch (const std::exception& e) {
        req.error = e.what();
        rc = 1;
    }

    req.active = false;
    g_web = prev;
    g_selfPath = prevSelf;
    return rc;
}

#ifndef DJAVI_VM_NO_MAIN
int main(int argc, char** argv) {
    std::string self = selfPath(argc > 0 ? argv[0] : nullptr);
    g_selfPath = self;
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
    } catch (const VmException& e) {
        std::cerr << "Erro em tempo de execucao: " << e.message << "\n";
        return 1;
    } catch (const std::exception& e) {
        std::cerr << "Erro: " << e.what() << "\n";
        return 1;
    }
}
#endif // DJAVI_VM_NO_MAIN
