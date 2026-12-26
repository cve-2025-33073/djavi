// ============================================================================
//  Djavi - implementacao do gerador de bytecode
//  Autor: JavaNunes Rosenberg <javanunes@gmail.com> - 05/12/2026 - GPLv2
// ============================================================================
#include "bytegen.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <limits>
#include <sstream>
#include <unordered_map>

namespace djavi {

namespace {

std::string stripNumberDecorations(const std::string& s) {
    std::string r;
    r.reserve(s.size());
    for (char c : s)
        if (c != '_') r += c;

    bool hex = r.size() > 1 && r[0] == '0' && (r[1] == 'x' || r[1] == 'X');
    while (!r.empty()) {
        char c = r.back();
        bool suffix = (c == 'u' || c == 'U' || c == 'l' || c == 'L');
        if (!hex && (c == 'f' || c == 'F')) suffix = true;
        if (!suffix) break;
        r.pop_back();
    }
    return r;
}

std::int64_t parseIntLiteral(const std::string& text) {
    std::string s = stripNumberDecorations(text);
    int base = 10;
    std::size_t start = 0;
    if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        base = 16;
        start = 2;
    } else if (s.size() > 2 && s[0] == '0' && (s[1] == 'b' || s[1] == 'B')) {
        base = 2;
        start = 2;
    } else if (s.size() > 2 && s[0] == '0' && (s[1] == 'o' || s[1] == 'O')) {
        base = 8;
        start = 2;
    } else if (s.size() > 1 && s[0] == '0') {
        base = 8;
        start = 1;
    }
    std::int64_t v = 0;
    for (std::size_t i = start; i < s.size(); ++i) {
        char c = s[i];
        int d = -1;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        if (d < 0 || d >= base)
            throw std::runtime_error("numero inteiro invalido: " + text);
        v = v * base + d;
    }
    return v;
}

std::uint32_t decodeChar(const std::string& raw) {
    std::size_t i = 0;
    auto one = [&](std::size_t at) -> std::uint32_t {
        if (at >= raw.size()) return 0;
        return static_cast<unsigned char>(raw[at]);
    };
    std::uint32_t c = one(i++);
    if (c != '\\' || i >= raw.size()) return c;
    char e = raw[i++];
    switch (e) {
    case 'n': return '\n';
    case 't': return '\t';
    case 'r': return '\r';
    case '0': return 0;
    case 'a': return 7;
    case 'b': return 8;
    case 'f': return 12;
    case 'v': return 11;
    case '\\': return '\\';
    case '\'': return '\'';
    case '"': return '"';
    case 'x':
    case 'X': {
        std::uint32_t v = 0;
        int n = 0;
        while (i < raw.size() && n < 2) {
            char h = raw[i];
            int d = -1;
            if (h >= '0' && h <= '9') d = h - '0';
            else if (h >= 'a' && h <= 'f') d = h - 'a' + 10;
            else if (h >= 'A' && h <= 'F') d = h - 'A' + 10;
            if (d < 0) break;
            v = v * 16 + static_cast<std::uint32_t>(d);
            ++i;
            ++n;
        }
        return v;
    }
    default:
        if (e >= '0' && e <= '7') {
            std::uint32_t v = static_cast<std::uint32_t>(e - '0');
            int n = 1;
            while (i < raw.size() && n < 3 && raw[i] >= '0' && raw[i] <= '7') {
                v = v * 8 + static_cast<std::uint32_t>(raw[i] - '0');
                ++i;
                ++n;
            }
            return v;
        }
        return static_cast<unsigned char>(e);
    }
}

std::string simpleName(const std::string& qualified) {
    std::size_t p = qualified.rfind('.');
    return p == std::string::npos ? qualified : qualified.substr(p + 1);
}

bool flattenCalleeName(const Expr* e, std::string& out) {
    if (auto* id = dynamic_cast<const Ident*>(e)) {
        out = id->name;
        return true;
    }
    if (auto* m = dynamic_cast<const Member*>(e)) {
        if (!flattenCalleeName(m->base.get(), out)) return false;
        out += ".";
        out += m->name;
        return true;
    }
    return false;
}

std::string joinName(const std::string& prefix, const std::string& name) {
    if (prefix.empty()) return name;
    if (name.empty()) return prefix;
    return prefix + "." + name;
}

bool isBuiltinObjectName(const std::string& name) {
    return name == "File" || name == "TcpSocket" || name == "Exception" ||
           name == "Samba" || name == "Properties";
}

bool alwaysReturns(const Stmt& s) {
    if (dynamic_cast<const ReturnStmt*>(&s) ||
        dynamic_cast<const ThrowStmt*>(&s))
        return true;
    if (auto* b = dynamic_cast<const Block*>(&s)) {
        for (const auto& st : b->stmts)
            if (alwaysReturns(*st)) return true;
        return false;
    }
    if (auto* i = dynamic_cast<const IfStmt*>(&s))
        return i->elseS && alwaysReturns(*i->thenS) && alwaysReturns(*i->elseS);
    if (auto* sw = dynamic_cast<const SwitchStmt*>(&s)) {
        bool hasDefault = false;
        for (const auto& c : sw->cases) {
            if (!c.value) hasDefault = true;
            bool ret = false;
            for (const auto& st : c.stmts)
                if (alwaysReturns(*st)) { ret = true; break; }
            if (!ret) return false;
        }
        return hasDefault && !sw->cases.empty();
    }
    if (auto* t = dynamic_cast<const TryCatchStmt*>(&s)) {
        bool tryRet = alwaysReturns(*t->tryBody);
        bool catchRet = !t->catchBody || alwaysReturns(*t->catchBody);
        return tryRet && catchRet;
    }
    return false;
}

bool isComparisonOp(const std::string& op) {
    return op == "==" || op == "!=" || op == "<" || op == "<=" ||
           op == ">" || op == ">=" || op == "in";
}

bool isObjectFieldName(const std::string& name) {
    static const char* fields[] = {
        "message", "name", "path", "mode", "closed", "isOpen", "size",
        "host", "port", "connected", nullptr};
    for (int i = 0; fields[i]; ++i)
        if (name == fields[i]) return true;
    return false;
}

bool nativeCallName(const std::string& name, std::string& native) {
    static const char* fileFuncs[] = {
        "exists", "isFile", "isDir", "getSize", "readText", "writeText",
        "appendText", "remove", "rename", "copy", "mkdir", "mkdirRecurse",
        "rmdir", "rmdirRecurse", "getcwd", "chdir", "tempDir", "baseName",
        "dirName", "extension", "absolutePath", "isAbsolute", nullptr};

    std::string simple = name;
    std::string prefix;
    std::size_t dot = name.rfind('.');
    if (dot != std::string::npos) {
        simple = name.substr(dot + 1);
        prefix = name.substr(0, dot);
    }

    bool qualifiedFile = prefix == "std.file" || prefix == "file";
    bool bare = prefix.empty();
    for (int i = 0; fileFuncs[i]; ++i) {
        if ((bare || qualifiedFile) && simple == fileFuncs[i]) {
            native = simple;
            return true;
        }
    }

    if (name == "environment.get" || name == "getenv") {
        native = "environment.get";
        return true;
    }
    if (name == "environment.has" || name == "hasenv") {
        native = "environment.has";
        return true;
    }
    if (name == "environment.set" || name == "setenv") {
        native = "environment.set";
        return true;
    }
    if (name == "environment.remove" || name == "unsetenv") {
        native = "environment.remove";
        return true;
    }
    if (name == "mysql_connect") {
        native = "mysql_connect";
        return true;
    }
    if (name == "uniform" || name == "std.random.uniform" ||
        name == "random.uniform") {
        native = "uniform";
        return true;
    }
    if (name == "encrypt") {
        native = "encrypt";
        return true;
    }
    if (name == "decrypt") {
        native = "decrypt";
        return true;
    }
    if (name == "md5") {
        native = "md5";
        return true;
    }
    if (name == "setCookie") {
        native = "setCookie";
        return true;
    }
    if (name == "getCookie") {
        native = "getCookie";
        return true;
    }
    if (name == "webGet") {
        native = "webGet";
        return true;
    }
    if (name == "webGetFile") {
        native = "webGetFile";
        return true;
    }

    if (name == "std.file.read" || name == "file.read") {
        native = "std.file.read";
        return true;
    }
    if (name == "std.file.write" || name == "file.write") {
        native = "std.file.write";
        return true;
    }
    return false;
}

} // namespace

class FnCompiler {
public:
    FnCompiler(BytecodeGenerator& g, const BytecodeGenerator::FuncSym* sym,
               std::string prefix)
        : g_(g), sym_(sym), prefix_(std::move(prefix)) {}

    void compileInit();
    void compileFunction();
    bc::FunctionInfo info() const;

private:
    BytecodeGenerator& g_;
    const BytecodeGenerator::FuncSym* sym_;
    std::string prefix_;

    std::vector<std::uint8_t> code_;
    std::uint32_t nextSlot_ = 0;
    std::uint32_t paramCount_ = 0;
    std::vector<std::uint8_t> byRef_;
    bool hasBody_ = false;
    bool mustReturnValue_ = false;

    struct LocalInfo { std::uint32_t slot=0; Type type; };
    std::vector<std::unordered_map<std::string, LocalInfo>> scopes_;
    std::vector<std::uint32_t> breakTargets_;
    std::vector<std::uint32_t> continueTargets_;
    std::vector<std::size_t> breakHandlerDepths_;
    std::vector<std::size_t> continueHandlerDepths_;

    struct ActiveHandler {
        enum class Kind { Catch, Finally };
        Kind kind = Kind::Catch;
        const Stmt* finallyBody = nullptr;
        std::size_t scopeDepth = 0;
    };
    std::vector<ActiveHandler> activeHandlers_;

    struct Patch {
        std::size_t pos;
        std::uint32_t label;
    };
    std::vector<std::size_t> labels_;
    std::vector<Patch> patches_;

    void emit(bc::Op op) { code_.push_back(static_cast<std::uint8_t>(op)); }
    void emitU8(std::uint8_t v) { bc::putU8(code_, v); }
    void emitU32(std::uint32_t v) { bc::putU32(code_, v); }
    void emitI64(std::int64_t v) { bc::putI64(code_, v); }
    void emitF64(double v) { bc::putF64(code_, v); }

    std::uint32_t newLabel() {
        labels_.push_back(std::numeric_limits<std::size_t>::max());
        return static_cast<std::uint32_t>(labels_.size() - 1);
    }

    void bindLabel(std::uint32_t l) { labels_[l] = code_.size(); }

    void jump(bc::Op op, std::uint32_t l) {
        emit(op);
        std::size_t pos = code_.size();
        bc::putI32(code_, 0);
        patches_.push_back({pos, l});
    }

    void patchJumps() {
        for (const auto& p : patches_) {
            std::size_t target = labels_[p.label];
            std::int32_t v = static_cast<std::int32_t>(target);
            for (int i = 0; i < 4; ++i)
                code_[p.pos + static_cast<std::size_t>(i)] =
                    static_cast<std::uint8_t>((v >> (i * 8)) & 0xFF);
        }
    }

    std::uint32_t allocSlot() { return nextSlot_++; }

    void pushScope() { scopes_.push_back({}); }
    void popScope() { scopes_.pop_back(); }

    void declareLocal(const std::string& name, const Type& t = Type()) {
        std::uint32_t slot = allocSlot();
        scopes_.back()[name] = LocalInfo{slot, t};
    }

    static bool isFifoType(const Type& t) { return !t.isAuto && t.arrayDepth==0 && !t.isAssoc() && t.pointerDepth==0 && t.base=="fifo"; }
    static bool isQuanticType(const Type& t) { return !t.isAuto && t.arrayDepth==0 && !t.isAssoc() && t.pointerDepth==0 && t.base=="quantic"; }
    bool localIsFifo(const std::string& name) const { LocalInfo li; return lookupLocalInfo(name, li) && isFifoType(g_.resolveType(li.type)); }
    bool localIsQuantic(const std::string& name) const { LocalInfo li; return lookupLocalInfo(name, li) && isQuanticType(g_.resolveType(li.type)); }
    const Type* localType(const std::string& name) const {
        for (auto it=scopes_.rbegin(); it!=scopes_.rend(); ++it){ auto f=it->find(name); if(f!=it->end()) return &f->second.type; }
        return nullptr;
    }

    bool lookupLocal(const std::string& name, std::uint32_t& slot) const {
        for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
            auto f = it->find(name);
            if (f != it->end()) {
                slot = f->second.slot;
                return true;
            }
        }
        return false;
    }

    bool lookupLocalInfo(const std::string& name, LocalInfo& out) const {
        for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
            auto f = it->find(name);
            if (f != it->end()) { out = f->second; return true; }
        }
        return false;
    }

    [[noreturn]] void error(const std::string& msg, int line, int col,
                            const std::string& hint = "") const {
        throw DjError(msg, line, col, hint);
    }

    std::uint32_t intern(const std::string& s) { return g_.intern(s); }

    void pushDefault(const Type& t);
    void pushStringConst(const std::string& s) {
        emit(bc::Op::PushStr);
        emitU32(intern(s));
    }

    void compileExpr(const Expr& e);
    void compileLValue(const Expr& e);
    void compileStmt(const Stmt& s);
    void compileBlock(const Block& b, bool newScope = true);
    void compileFinallyBody(const Stmt* body, std::size_t scopeDepth,
                            std::size_t handlerDepth);
    void unwindHandlersTo(std::size_t depth);
    void compileString(const StringLit& s);
    void compileCall(const Call& c);
    void compileBinaryOp(const Binary& b);
    void compileUnary(const Unary& u);
    void compileAssign(const Assign& a);
    bc::Op binaryEnum(const std::string& op, int line, int col) const;
};

void FnCompiler::compileInit() {
    paramCount_ = 0;
    nextSlot_ = 0;
    pushScope();

    for (const auto& gs : g_.globals_) {
        if (!gs.decl) continue;
        prefix_ = gs.prefix;
        if (gs.decl->init) {
            Type rt = g_.resolveType(gs.decl->type);
            if (auto* id = dynamic_cast<const Ident*>(gs.decl->init.get())) {
                if (id->name == "__quantic_all__" && !isQuanticType(rt))
                    error("o valor 'all' so pode ser atribuido a variaveis do tipo quantic", gs.decl->line, gs.decl->col);
            }
            compileExpr(*gs.decl->init);
            if (isFifoType(rt)) emit(bc::Op::ToFifo);
            else if (isQuanticType(rt)) emit(bc::Op::ToQuantic);
        } else {
            pushDefault(gs.decl->type);
        }
        emit(bc::Op::StoreGlobal);
        emitU32(gs.id);
    }

    emit(bc::Op::PushNull);
    emit(bc::Op::Return);
    patchJumps();
}

void FnCompiler::compileFunction() {
    const FuncDecl& f = *sym_->decl;
    prefix_ = sym_->prefix;
    const bool isMethod = f.isMethod;
    Type retType = g_.resolveType(f.ret);
    mustReturnValue_ = !f.isConstructor && !retType.empty() && !retType.isAuto &&
                       retType.base != "auto" && retType.base != "void";
    paramCount_ = static_cast<std::uint32_t>(f.params.size()) + (isMethod ? 1 : 0);
    nextSlot_ = paramCount_;
    byRef_.assign(paramCount_, 0);
    hasBody_ = f.body && !f.prototype;

    pushScope();
    std::uint32_t offset = isMethod ? 1 : 0;
    if (isMethod) {
        scopes_.back()["this"] = LocalInfo{0, Type()};
        byRef_[0] = 0;
    }
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(f.params.size()); ++i) {
        const Param& p = f.params[i];
        byRef_[offset + i] = p.byRef ? 1 : 0;
        if (!p.name.empty()) scopes_.back()[p.name] = LocalInfo{offset + i, p.type};
    }

    if (!hasBody_) {
        emit(bc::Op::PushNull);
        emit(bc::Op::Return);
        patchJumps();
        return;
    }

    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(f.params.size()); ++i) {
        const Param& p = f.params[i];
        if (!p.def) continue;
        std::uint32_t skip = newLabel();
        emit(bc::Op::ArgCount);
        emit(bc::Op::PushInt);
        emitI64(static_cast<std::int64_t>(offset + i));
        emit(bc::Op::Le);
        jump(bc::Op::JumpIfFalse, skip);
        compileExpr(*p.def);
        emit(bc::Op::StoreLocal);
        emitU32(offset + i);
        bindLabel(skip);
    }

    if (mustReturnValue_ && !alwaysReturns(*f.body))
        error("O método específico foi projetado para retornar alguma coisa e você não o fez retornar!",
              f.line, f.col);

    if (auto* b = dynamic_cast<const Block*>(f.body.get()))
        compileBlock(*b, true);
    else
        compileStmt(*f.body);

    emit(bc::Op::PushNull);
    emit(bc::Op::Return);
    patchJumps();
}

bc::FunctionInfo FnCompiler::info() const {
    bc::FunctionInfo f;
    f.name = sym_ ? sym_->qualified : "<init>";
    f.paramCount = paramCount_;
    f.localCount = nextSlot_;
    f.byRef = byRef_;
    f.hasBody = hasBody_;
    f.isSafe = sym_ && sym_->decl && sym_->decl->isSafe;
    f.code = code_;
    return f;
}

void FnCompiler::pushDefault(const Type& type) {
    Type t = g_.resolveType(type);
    if (t.isAssoc()) {
        emit(bc::Op::MakeAssoc);
        emitU32(0);
        return;
    }
    if (t.arrayDepth > 0) {
        emit(bc::Op::MakeArray);
        emitU32(0);
        return;
    }
    if (t.isAuto || t.base == "auto" || t.base == "void") {
        emit(bc::Op::PushNull);
    } else if (t.base == "bool") {
        emit(bc::Op::PushBool);
        emitU8(0);
    } else if (t.base == "char") {
        emit(bc::Op::PushChar);
        emitU32(0);
    } else if (t.base == "float" || t.base == "double" || t.base == "real" ||
               t.base == "float32" || t.base == "float64") {
        emit(bc::Op::PushFloat);
        emitF64(0.0);
    } else if (t.base == "string" || t.base == "json") {
        pushStringConst("");
    } else if (t.base == "fifo") {
        pushStringConst("");
        emit(bc::Op::ToFifo);
    } else if (t.base == "quantic") {
        emit(bc::Op::PushBool);
        emitU8(0);
        emit(bc::Op::ToQuantic);
    } else {
        emit(bc::Op::PushInt);
        emitI64(0);
    }
}

void FnCompiler::compileString(const StringLit& s) {
    if (s.parts.empty()) {
        pushStringConst("");
        return;
    }
    for (std::size_t i = 0; i < s.parts.size(); ++i) {
        const auto& p = s.parts[i];
        if (p.isExpr) {
            compileExpr(*p.expr);
            emit(bc::Op::ToString);
        } else {
            pushStringConst(p.text);
        }
        if (i > 0) emit(bc::Op::Concat);
    }
}

bc::Op FnCompiler::binaryEnum(const std::string& op, int line, int col) const {
    if (op == "+") return bc::Op::Add;
    if (op == "-") return bc::Op::Sub;
    if (op == "*") return bc::Op::Mul;
    if (op == "/") return bc::Op::Div;
    if (op == "%") return bc::Op::Mod;
    if (op == "&") return bc::Op::BitAnd;
    if (op == "|") return bc::Op::BitOr;
    if (op == "^") return bc::Op::BitXor;
    if (op == "<<") return bc::Op::Shl;
    if (op == ">>") return bc::Op::Shr;
    if (op == "~") return bc::Op::Concat;
    if (op == "==") return bc::Op::Eq;
    if (op == "!=") return bc::Op::Ne;
    if (op == "<") return bc::Op::Lt;
    if (op == "<=") return bc::Op::Le;
    if (op == ">") return bc::Op::Gt;
    if (op == ">=") return bc::Op::Ge;
    if (op == "in") return bc::Op::IndexHas;
    error("operador '" + op + "' nao e suportado pelo backend Djavi", line, col);
}

void FnCompiler::compileBinaryOp(const Binary& b) {
    if (b.op == "&&") {
        std::uint32_t falseL = newLabel();
        std::uint32_t endL = newLabel();
        compileExpr(*b.lhs);
        emit(bc::Op::ToBool);
        jump(bc::Op::JumpIfFalse, falseL);
        compileExpr(*b.rhs);
        emit(bc::Op::ToBool);
        jump(bc::Op::Jump, endL);
        bindLabel(falseL);
        emit(bc::Op::PushBool);
        emitU8(0);
        bindLabel(endL);
        return;
    }
    if (b.op == "||") {
        std::uint32_t trueL = newLabel();
        std::uint32_t endL = newLabel();
        compileExpr(*b.lhs);
        emit(bc::Op::ToBool);
        jump(bc::Op::JumpIfTrue, trueL);
        compileExpr(*b.rhs);
        emit(bc::Op::ToBool);
        jump(bc::Op::Jump, endL);
        bindLabel(trueL);
        emit(bc::Op::PushBool);
        emitU8(1);
        bindLabel(endL);
        return;
    }
    compileExpr(*b.lhs);
    compileExpr(*b.rhs);
    emit(binaryEnum(b.op, b.line, b.col));
}

void FnCompiler::compileUnary(const Unary& u) {
    if (u.op == "++" || u.op == "--") {
        bc::Op arith = (u.op == "++") ? bc::Op::Add : bc::Op::Sub;
        if (u.prefix) {
            compileLValue(*u.operand);
            emit(bc::Op::Dup);
            emit(bc::Op::LoadRef);
            emit(bc::Op::PushInt);
            emitI64(1);
            emit(arith);
            emit(bc::Op::Assign);
            return;
        }
        std::uint32_t tmp = allocSlot();
        compileLValue(*u.operand);
        emit(bc::Op::Dup);
        emit(bc::Op::LoadRef);
        emit(bc::Op::StoreLocal);
        emitU32(tmp);
        emit(bc::Op::LoadLocal);
        emitU32(tmp);
        emit(bc::Op::PushInt);
        emitI64(1);
        emit(arith);
        emit(bc::Op::Assign);
        emit(bc::Op::Pop);
        emit(bc::Op::LoadLocal);
        emitU32(tmp);
        return;
    }

    if (u.op == "&") {
        compileLValue(*u.operand);
        emit(bc::Op::AddrOf);
        return;
    }
    if (u.op == "*") {
        compileExpr(*u.operand);
        emit(bc::Op::Deref);
        return;
    }
    compileExpr(*u.operand);
    if (u.op == "!") {
        emit(bc::Op::Not);
    } else if (u.op == "-") {
        emit(bc::Op::Neg);
    } else if (u.op == "~") {
        emit(bc::Op::BitNot);
    } else if (u.op == "+") {
        // nada a fazer
    } else {
        error("operador unario '" + u.op + "' nao e suportado", u.line, u.col);
    }
}

void FnCompiler::compileAssign(const Assign& a) {
    if (a.op == "=") {
        // cast implicito para fifo/quantic em atribuicao a var local tipada
        // valida all -> apenas quantic
        if (auto* rid = dynamic_cast<const Ident*>(a.rhs.get())) {
            if (rid->name == "__quantic_all__") {
                bool ok = false;
                bool known = false;
                if (auto* lid = dynamic_cast<const Ident*>(a.lhs.get())) {
                    LocalInfo li;
                    if (lookupLocalInfo(lid->name, li)) {
                        known = true;
                        Type rt = g_.resolveType(li.type);
                        ok = isQuanticType(rt) || rt.isAuto || rt.base == "auto";
                    } else {
                        std::string q = g_.resolveGlobal(prefix_, lid->name);
                        auto it = g_.globalIndex_.find(q);
                        if (!q.empty() && it != g_.globalIndex_.end()) {
                            known = true;
                            Type rt = g_.resolveType(g_.globals_[it->second].decl->type);
                            ok = isQuanticType(rt) || rt.isAuto || rt.base == "auto";
                        }
                    }
                }
                if (known && !ok)
                    error("o valor 'all' so pode ser atribuido a variaveis do tipo quantic", a.line, a.col);
            }
        }
        compileLValue(*a.lhs);
        compileExpr(*a.rhs);
        if (auto* id = dynamic_cast<const Ident*>(a.lhs.get())) {
            LocalInfo li;
            if (lookupLocalInfo(id->name, li)) {
                Type rt = g_.resolveType(li.type);
                if (isFifoType(rt)) emit(bc::Op::ToFifo);
                else if (isQuanticType(rt)) emit(bc::Op::ToQuantic);
            } else {
                std::string q = g_.resolveGlobal(prefix_, id->name);
                auto it = g_.globalIndex_.find(q);
                if (!q.empty() && it != g_.globalIndex_.end()) {
                    Type rt = g_.resolveType(g_.globals_[it->second].decl->type);
                    if (isFifoType(rt)) emit(bc::Op::ToFifo);
                    else if (isQuanticType(rt)) emit(bc::Op::ToQuantic);
                }
            }
        }
        emit(bc::Op::Assign);
        return;
    }
    std::string base = a.op.substr(0, a.op.size() - 1);
    compileLValue(*a.lhs);
    emit(bc::Op::Dup);
    emit(bc::Op::LoadRef);
    compileExpr(*a.rhs);
    emit(binaryEnum(base, a.line, a.col));
    emit(bc::Op::Assign);
}

void FnCompiler::compileCall(const Call& c) {
    if (dynamic_cast<const SuperExpr*>(c.callee.get())) {
        std::uint32_t slot=0;
        if (!lookupLocal("this", slot)) error("'super(...)' so pode ser usado dentro de um metodo ou construtor", c.line, c.col);
        emit(bc::Op::LoadLocal); emitU32(slot);
        for (const auto& a : c.args) compileExpr(*a);
        emit(bc::Op::SuperInit);
        emitU32(static_cast<std::uint32_t>(c.args.size()));
        return;
    }
    if (auto* m = dynamic_cast<const Member*>(c.callee.get())) {
        if (dynamic_cast<const SuperExpr*>(m->base.get())) {
            std::uint32_t slot=0;
            if (!lookupLocal("this", slot)) error("'super' so pode ser usado dentro de um metodo ou construtor", c.line, c.col);
            emit(bc::Op::LoadLocal); emitU32(slot);
            for (const auto& a : c.args) compileExpr(*a);
            emit(bc::Op::SuperInvoke);
            emitU32(intern(m->name));
            emitU32(static_cast<std::uint32_t>(c.args.size()));
            return;
        }
    }
    auto* id = dynamic_cast<const Ident*>(c.callee.get());

    if (id) {
        const std::string& name = id->name;
        if (name == "write" || name == "print" || name == "writeln" ||
            name == "println") {
            for (const auto& a : c.args) compileExpr(*a);
            emit(bc::Op::Write);
            emitU32(static_cast<std::uint32_t>(c.args.size()));
            emitU8((name == "writeln" || name == "println") ? 1 : 0);
            emit(bc::Op::PushNull);
            return;
        }
        if (name == "assert") {
            if (c.args.size() != 1)
                error("assert espera exatamente uma condicao", c.line, c.col);
            compileExpr(*c.args[0]);
            emit(bc::Op::Assert);
            emitU32(intern(g_.sourceFile_));
            emitU32(static_cast<std::uint32_t>(c.line));
            emit(bc::Op::PushNull);
            return;
        }
        if (name == "system") {
            if (c.args.size() != 1)
                error("system espera exatamente um comando de texto", c.line,
                      c.col, "Exemplo: string saida = system(\"ls -la\");");
            compileExpr(*c.args[0]);
            emit(bc::Op::System);
            return;
        }
        if (name == "getJson") {
            if (c.args.size() != 2)
                error("getJson espera exatamente 2 argumentos (host/URL e "
                      "caminho)",
                      c.line, c.col,
                      "Exemplo: string v = getJson(\"https://servidor/json\", "
                      "\"root.nome\");");
            compileExpr(*c.args[0]);
            compileExpr(*c.args[1]);
            emit(bc::Op::JsonGet);
            return;
        }
        if (name == "putJson") {
            if (c.args.size() != 3)
                error("putJson espera exatamente 3 argumentos (URL, json e status)",
                      c.line, c.col,
                      "Exemplo: string r = putJson(\"https://servidor/api\", corpo, codigo);");
            compileLValue(*c.args[2]);
            compileExpr(*c.args[0]);
            compileExpr(*c.args[1]);
            emit(bc::Op::JsonPut);
            return;
        }
        if (name == "getJsonLocal") {
            if (c.args.size() != 2)
                error("getJsonLocal espera exatamente 2 argumentos (json e caminho)",
                      c.line, c.col,
                      "Exemplo: string v = getJsonLocal(codigo, \"root.nome\");");
            compileExpr(*c.args[0]);
            compileExpr(*c.args[1]);
            emit(bc::Op::JsonGetLocal);
            return;
        }
        if (name == "readln") {
            if (!c.args.empty())
                error("readln nao espera argumentos", c.line, c.col);
            emit(bc::Op::ReadLine);
            return;
        }
        if (name == "hardware") {
            if (c.args.size() < 2 || c.args.size() > 3)
                error("hardware espera 2 ou 3 argumentos (valor, registrador[, interrupcao])", c.line, c.col);
            for (const auto& a : c.args) compileExpr(*a);
            if (c.args.size() == 2) { emit(bc::Op::PushNull); }
            emit(bc::Op::NativeCall);
            emitU32(intern("hardware"));
            emitU32(3);
            return;
        }
        if (name == "LoadLibraryA" || name == "LoadLibrary") {
            if (c.args.size() != 1)
                error("LoadLibraryA espera exatamente 1 argumento (nome da biblioteca)", c.line, c.col);
            compileExpr(*c.args[0]);
            emit(bc::Op::LoadLibrary);
            return;
        }
        if (name == "strip" || name == "stripLeft" || name == "stripRight" ||
            name == "toLower" || name == "toUpper" || name == "chomp") {
            if (c.args.size() != 1)
                error("a funcao '" + name + "' espera exatamente um texto",
                      c.line, c.col);
            compileExpr(*c.args[0]);
            bc::Op op = bc::Op::StringStrip;
            if (name == "stripLeft") op = bc::Op::StringStripLeft;
            else if (name == "stripRight") op = bc::Op::StringStripRight;
            else if (name == "toLower") op = bc::Op::StringToLower;
            else if (name == "toUpper") op = bc::Op::StringToUpper;
            else if (name == "chomp") op = bc::Op::StringChomp;
            emit(op);
            return;
        }
        if (name == "indexOf" || name == "canFind") {
            if (c.args.size() != 2)
                error("a funcao '" + name + "' espera exatamente 2 argumentos",
                      c.line, c.col);
            compileExpr(*c.args[0]);
            compileExpr(*c.args[1]);
            emit(name == "indexOf" ? bc::Op::StringIndexOf
                                   : bc::Op::StringCanFind);
            return;
        }
        if (name == "lastIndexOf") {
            if (c.args.size() != 2)
                error("a funcao 'lastIndexOf' espera exatamente 2 argumentos "
                      "(texto e busca)",
                      c.line, c.col);
            compileExpr(*c.args[0]);
            compileExpr(*c.args[1]);
            emit(bc::Op::StringLastIndexOf);
            return;
        }
        if (name == "split") {
            if (c.args.size() != 2)
                error("a funcao 'split' espera exatamente 2 argumentos (texto "
                      "e delimitador)",
                      c.line, c.col);
            compileExpr(*c.args[0]);
            compileExpr(*c.args[1]);
            emit(bc::Op::StringSplit);
            return;
        }
        if (name == "replace") {
            if (c.args.size() != 3)
                error("a funcao 'replace' espera exatamente 3 argumentos",
                      c.line, c.col);
            compileExpr(*c.args[0]);
            compileExpr(*c.args[1]);
            compileExpr(*c.args[2]);
            emit(bc::Op::StringReplace);
            return;
        }
        if (name == "count") {
            if (c.args.size() != 2)
                error("a funcao 'count' espera exatamente 2 argumentos (texto e busca)",
                      c.line, c.col);
            compileExpr(*c.args[0]);
            compileExpr(*c.args[1]);
            emit(bc::Op::StringCount);
            return;
        }
        if (name == "exit") {
            if (c.args.size() != 1)
                error("exit espera exatamente 1 argumento (codigo de saida)", c.line, c.col);
            compileExpr(*c.args[0]);
            emit(bc::Op::Exit);
            emit(bc::Op::PushNull);
            return;
        }
        if (isBuiltinObjectName(name)) {
            for (const auto& a : c.args) compileExpr(*a);
            emit(bc::Op::NewObject);
            emitU32(intern(name));
            emitU32(static_cast<std::uint32_t>(c.args.size()));
            return;
        }
        std::string native;
        if (nativeCallName(name, native)) {
            for (const auto& a : c.args) compileExpr(*a);
            emit(bc::Op::NativeCall);
            emitU32(intern(native));
            emitU32(static_cast<std::uint32_t>(c.args.size()));
            return;
        }
    }

    if (auto* m = dynamic_cast<const Member*>(c.callee.get())) {
        if (m->name == "status") {
            if (!c.args.empty())
                error("o metodo '.status()' nao espera argumentos", c.line,
                      c.col,
                      "Use: int codigo = getJson(url, caminho).status();");
            compileExpr(*m->base);
            emit(bc::Op::JsonStatus);
            return;
        }
        std::string fullName;
        if (flattenCalleeName(c.callee.get(), fullName)) {
            // Nao confundir environment.remove/remove nativo com remove() de array associativo.
            std::string nativeCheck;
            if (m->name == "remove" && nativeCallName(fullName, nativeCheck)) {
                // cai no tratamento de native call abaixo
            } else if (m->name == "remove") {
                if (c.args.size() != 1)
                    error("remove espera exatamente 1 argumento (a chave)", c.line, c.col);
                compileExpr(*m->base);
                compileExpr(*c.args[0]);
                emit(bc::Op::IndexDel);
                return;
            }
            if (fullName == "Thread.sleep" || fullName == "std.concurrency.Thread.sleep") {
                if (c.args.size() != 1)
                    error("Thread.sleep espera exatamente 1 argumento (milessegundos)", c.line, c.col);
                compileExpr(*c.args[0]);
                emit(bc::Op::ThreadSleep);
                emit(bc::Op::PushNull);
                return;
            }
            if (fullName == "Thread.stop" || fullName == "std.concurrency.Thread.stop") {
                if (c.args.size() != 1)
                    error("Thread.stop espera exatamente 1 argumento (handler)", c.line, c.col);
                compileExpr(*c.args[0]);
                emit(bc::Op::ThreadStop);
                emit(bc::Op::PushNull);
                return;
            }
            if (fullName == "Thread.start" || fullName == "std.concurrency.Thread.start") {
                if (c.args.size() != 1)
                    error("Thread.start espera exatamente 1 argumento (chamada de funcao)", c.line, c.col);
                auto* inner = dynamic_cast<const Call*>(c.args[0].get());
                if (!inner)
                    error("Thread.start espera uma chamada de funcao, por exemplo: Thread.start(tarefa())", c.line, c.col);
                std::string callee;
                auto* iid = dynamic_cast<const Ident*>(inner->callee.get());
                if (iid) callee = iid->name;
                else if (!flattenCalleeName(inner->callee.get(), callee))
                    error("Thread.start espera uma chamada de funcao pelo nome", c.line, c.col);
                std::string qn = g_.resolveFunc(prefix_, callee);
                auto fit = g_.funcIndex_.find(qn);
                if (qn.empty() || fit == g_.funcIndex_.end())
                    error("nao encontrei a funcao '" + callee + "' para iniciar na thread", c.line, c.col);
                const auto& fs = g_.funcs_[fit->second];
                const FuncDecl& fdecl = *fs.decl;
                if (!fdecl.body || fdecl.prototype)
                    error("a funcao '" + callee + "' nao tem corpo", c.line, c.col);
                if (inner->args.size() > fdecl.params.size())
                    error("argumentos demais para '" + callee + "'", c.line, c.col);
                for (std::size_t i = 0; i < inner->args.size(); ++i) {
                    if (fdecl.params[i].byRef)
                        error("Thread.start nao suporta argumentos por referencia (global)", c.line, c.col);
                    compileExpr(*inner->args[i]);
                }
                emit(bc::Op::ThreadStart);
                emitU32(fs.id);
                emitU32(static_cast<std::uint32_t>(inner->args.size()));
                return;
            }
            std::string native;
            if (nativeCallName(fullName, native)) {
                for (const auto& a : c.args) compileExpr(*a);
                emit(bc::Op::NativeCall);
                emitU32(intern(native));
                emitU32(static_cast<std::uint32_t>(c.args.size()));
                return;
            }
        }

        bc::Op op = bc::Op::Nop;
        bool known = true;
        if (m->name == "strip") op = bc::Op::StringStrip;
        else if (m->name == "stripLeft") op = bc::Op::StringStripLeft;
        else if (m->name == "stripRight") op = bc::Op::StringStripRight;
        else if (m->name == "toLower") op = bc::Op::StringToLower;
        else if (m->name == "toUpper") op = bc::Op::StringToUpper;
        else if (m->name == "chomp") op = bc::Op::StringChomp;
        else known = false;

        if (known) {
            if (!c.args.empty())
                error("o metodo '." + m->name +
                          "()' nao espera argumentos",
                      c.line, c.col);
            compileExpr(*m->base);
            emit(op);
            return;
        }

        if (m->name == "indexOf" || m->name == "canFind") {
            if (c.args.size() != 1)
                error("o metodo '." + m->name +
                          "()' espera exatamente 1 argumento",
                      c.line, c.col);
            compileExpr(*m->base);
            compileExpr(*c.args[0]);
            emit(m->name == "indexOf" ? bc::Op::StringIndexOf
                                      : bc::Op::StringCanFind);
            return;
        }
        if (m->name == "lastIndexOf") {
            if (c.args.size() != 1)
                error("o metodo '.lastIndexOf()' espera exatamente 1 argumento "
                      "(caractere ou texto)",
                      c.line, c.col);
            compileExpr(*m->base);
            compileExpr(*c.args[0]);
            emit(bc::Op::StringLastIndexOf);
            return;
        }
        if (m->name == "split") {
            if (c.args.size() != 1)
                error("o metodo '.split()' espera exatamente 1 argumento "
                      "(delimitador)",
                      c.line, c.col);
            compileExpr(*m->base);
            compileExpr(*c.args[0]);
            emit(bc::Op::StringSplit);
            return;
        }
        if (m->name == "replace") {
            if (c.args.size() != 2)
                error("o metodo '.replace()' espera exatamente 2 argumentos",
                      c.line, c.col);
            compileExpr(*m->base);
            compileExpr(*c.args[0]);
            compileExpr(*c.args[1]);
            emit(bc::Op::StringReplace);
            return;
        }
        if (m->name == "substring") {
            if (c.args.size() != 2)
                error("o metodo '.substring()' espera exatamente 2 argumentos (inicio, fim)",
                      c.line, c.col);
            compileExpr(*m->base);
            compileExpr(*c.args[0]);
            compileExpr(*c.args[1]);
            emit(bc::Op::StringSubstring);
            return;
        }
        if (m->name == "to!string") {
            if (!c.args.empty())
                error("o sufixo '.to!string' nao espera argumentos", c.line, c.col);
            compileExpr(*m->base);
            emit(bc::Op::ToStringNum);
            return;
        }
    }

    std::string calleeName;
    if (id)
        calleeName = id->name;
    else if (!flattenCalleeName(c.callee.get(), calleeName))
        error("so e possivel chamar funcoes pelo nome, por exemplo: soma(2, 3)",
              c.line, c.col);

    std::string q = g_.resolveFunc(prefix_, calleeName);
    auto it = g_.funcIndex_.find(q);
    if (q.empty() || it == g_.funcIndex_.end()) {
        auto* member = dynamic_cast<const Member*>(c.callee.get());
        if (member) {
            compileExpr(*member->base);
            for (const auto& a : c.args) compileExpr(*a);
            emit(bc::Op::Invoke);
            emitU32(intern(member->name));
            emitU32(static_cast<std::uint32_t>(c.args.size()));
            return;
        }
        error("nao encontrei a funcao '" + calleeName + "'", c.line, c.col,
              "Confira o nome e veja se a funcao foi declarada antes de ser "
              "usada.");
    }

    const auto& fs = g_.funcs_[it->second];
    const FuncDecl& f = *fs.decl;
    if (!f.body || f.prototype)
        error("a funcao '" + calleeName + "' foi declarada mas nao tem corpo",
              c.line, c.col);

    if (c.args.size() > f.params.size())
        error("a funcao '" + calleeName + "' espera no maximo " +
                  std::to_string(f.params.size()) + " argumento(s), mas " +
                  std::to_string(c.args.size()) + " foram passados",
              c.line, c.col);

    std::size_t required = 0;
    for (const auto& p : f.params)
        if (!p.def) ++required;
    if (c.args.size() < required)
        error("a funcao '" + calleeName + "' espera pelo menos " +
                  std::to_string(required) + " argumento(s), mas " +
                  std::to_string(c.args.size()) + " foram passados",
              c.line, c.col);

    for (std::size_t i = 0; i < c.args.size(); ++i) {
        if (f.params[i].byRef)
            compileLValue(*c.args[i]);
        else
            compileExpr(*c.args[i]);
    }

    emit(bc::Op::Call);
    emitU32(fs.id);
    emitU32(static_cast<std::uint32_t>(c.args.size()));
}

void FnCompiler::compileExpr(const Expr& e) {
    if (auto* x = dynamic_cast<const IntLit*>(&e)) {
        emit(bc::Op::PushInt);
        emitI64(parseIntLiteral(x->text));
        return;
    }
    if (auto* x = dynamic_cast<const FloatLit*>(&e)) {
        std::string s = stripNumberDecorations(x->text);
        emit(bc::Op::PushFloat);
        emitF64(std::strtod(s.c_str(), nullptr));
        return;
    }
    if (auto* x = dynamic_cast<const CharLit*>(&e)) {
        emit(bc::Op::PushChar);
        emitU32(decodeChar(x->raw));
        return;
    }
    if (auto* x = dynamic_cast<const StringLit*>(&e)) {
        compileString(*x);
        return;
    }
    if (auto* x = dynamic_cast<const BoolLit*>(&e)) {
        emit(bc::Op::PushBool);
        emitU8(x->value ? 1 : 0);
        return;
    }
    if (dynamic_cast<const NullLit*>(&e)) {
        emit(bc::Op::PushNull);
        return;
    }
    if (auto* x = dynamic_cast<const NewExpr*>(&e)) {
        for (const auto& a : x->args) compileExpr(*a);
        std::string tname = g_.resolveTypeName(x->typeName);
        emit(bc::Op::NewObject);
        emitU32(intern(tname));
        emitU32(static_cast<std::uint32_t>(x->args.size()));
        return;
    }
    if (auto* x = dynamic_cast<const Ident*>(&e)) {
        if (x->name == "__quantic_all__") {
            emit(bc::Op::QuanticAll);
            return;
        }
        std::uint32_t slot = 0;
        if (lookupLocal(x->name, slot)) {
            emit(bc::Op::LoadLocal);
            emitU32(slot);
            return;
        }
        std::string q = g_.resolveGlobal(prefix_, x->name);
        auto it = g_.globalIndex_.find(q);
        if (q.empty() || it == g_.globalIndex_.end())
            error("nao encontrei a variavel '" + x->name + "'", x->line, x->col,
                  "Declare a variavel antes de usa-la: int " + x->name + " = 0;");
        emit(bc::Op::LoadGlobal);
        emitU32(g_.globals_[it->second].id);
        return;
    }
    if (auto* x = dynamic_cast<const Builtin*>(&e)) {
        switch (x->kind) {
        case Builtin::Time: emit(bc::Op::BuiltinTime); break;
        case Builtin::Os: emit(bc::Op::BuiltinOs); break;
        case Builtin::Cpu: emit(bc::Op::BuiltinCpu); break;
        case Builtin::File: pushStringConst(g_.sourceFile_); break;
        case Builtin::Line:
            emit(bc::Op::PushInt);
            emitI64(x->line);
            break;
        case Builtin::Me: emit(bc::Op::BuiltinMe); break;
        }
        return;
    }
    if (auto* x = dynamic_cast<const Unary*>(&e)) {
        compileUnary(*x);
        return;
    }
    if (auto* x = dynamic_cast<const ForeignCall*>(&e)) {
        compileExpr(*x->base);
        for (const auto& a : x->args) compileExpr(*a);
        emit(bc::Op::ForeignCall);
        emitU32(intern(x->name));
        emitU32(static_cast<std::uint32_t>(x->args.size()));
        return;
    }
    if (auto* x = dynamic_cast<const Binary*>(&e)) {
        if (x->op == "in") {
            // "chave in aa" => aa contem chave?
            compileExpr(*x->rhs);
            compileExpr(*x->lhs);
            emit(bc::Op::IndexHas);
            return;
        }
        compileBinaryOp(*x);
        return;
    }
    if (auto* x = dynamic_cast<const Assign*>(&e)) {
        compileAssign(*x);
        return;
    }
    if (auto* x = dynamic_cast<const Call*>(&e)) {
        compileCall(*x);
        return;
    }
    if (auto* x = dynamic_cast<const Index*>(&e)) {
        compileExpr(*x->base);
        compileExpr(*x->index);
        emit(bc::Op::IndexGet);
        return;
    }
    if (auto* x = dynamic_cast<const Member*>(&e)) {
        if (x->name == "length") {
            compileExpr(*x->base);
            emit(bc::Op::Len);
            return;
        }
        if (x->name == "dup") {
            compileExpr(*x->base);
            emit(bc::Op::Copy);
            return;
        }
        if (x->name == "toUpper") {
            compileExpr(*x->base);
            emit(bc::Op::StringToUpper);
            return;
        }
        if (x->name == "toLower") {
            compileExpr(*x->base);
            emit(bc::Op::StringToLower);
            return;
        }
        if (x->name == "to!string") {
            compileExpr(*x->base);
            emit(bc::Op::ToStringNum);
            return;
        }
        std::string qname;
        if (flattenCalleeName(x, qname)) {
            std::string q = g_.resolveGlobal(prefix_, qname);
            auto it = g_.globalIndex_.find(q);
            if (!q.empty() && it != g_.globalIndex_.end()) {
                emit(bc::Op::LoadGlobal);
                emitU32(g_.globals_[it->second].id);
                return;
            }
        }
        // acesso de campo de objeto (builtin ou classe do usuario)
        compileExpr(*x->base);
        emit(bc::Op::ObjectField);
        emitU32(intern(x->name));
        return;
    }
    if (auto* x = dynamic_cast<const Ternary*>(&e)) {
        std::uint32_t elseL = newLabel();
        std::uint32_t endL = newLabel();
        compileExpr(*x->cond);
        jump(bc::Op::JumpIfFalse, elseL);
        compileExpr(*x->a);
        jump(bc::Op::Jump, endL);
        bindLabel(elseL);
        compileExpr(*x->b);
        bindLabel(endL);
        return;
    }
    if (auto* x = dynamic_cast<const ArrayLit*>(&e)) {
        for (const auto& elem : x->elems) compileExpr(*elem);
        emit(bc::Op::MakeArray);
        emitU32(static_cast<std::uint32_t>(x->elems.size()));
        return;
    }
    if (auto* x = dynamic_cast<const AssocArrayLit*>(&e)) {
        for (const auto& kv : x->elems) {
            compileExpr(*kv.first);
            compileExpr(*kv.second);
        }
        emit(bc::Op::MakeAssoc);
        emitU32(static_cast<std::uint32_t>(x->elems.size()));
        return;
    }
    error("expressao nao suportada pelo backend Djavi", e.line, e.col);
}

void FnCompiler::compileLValue(const Expr& e) {
    if (auto* x = dynamic_cast<const Ident*>(&e)) {
        std::uint32_t slot = 0;
        if (lookupLocal(x->name, slot)) {
            emit(bc::Op::LoadLocalRef);
            emitU32(slot);
            return;
        }
        std::string q = g_.resolveGlobal(prefix_, x->name);
        auto it = g_.globalIndex_.find(q);
        if (q.empty() || it == g_.globalIndex_.end())
            error("nao encontrei a variavel '" + x->name + "'", x->line, x->col);
        emit(bc::Op::LoadGlobalRef);
        emitU32(g_.globals_[it->second].id);
        return;
    }
    if (auto* x = dynamic_cast<const Index*>(&e)) {
        compileLValue(*x->base);
        compileExpr(*x->index);
        emit(bc::Op::IndexRef);
        return;
    }
    if (auto* x = dynamic_cast<const Unary*>(&e)) {
        if (x->op == "*" && x->prefix) {
            compileExpr(*x->operand);
            emit(bc::Op::Deref);
            return;
        }
    }
    if (auto* x = dynamic_cast<const Member*>(&e)) {
        std::string qname;
        if (flattenCalleeName(x, qname)) {
            std::string q = g_.resolveGlobal(prefix_, qname);
            auto it = g_.globalIndex_.find(q);
            if (!q.empty() && it != g_.globalIndex_.end()) {
                emit(bc::Op::LoadGlobalRef);
                emitU32(g_.globals_[it->second].id);
                return;
            }
        }
        compileExpr(*x->base);
        emit(bc::Op::ObjectFieldRef);
        emitU32(intern(x->name));
        return;
    }
    error("o lado esquerdo da atribuicao precisa ser uma variavel ou um "
          "elemento de vetor",
          e.line, e.col);
}

void FnCompiler::compileBlock(const Block& b, bool newScope) {
    if (newScope) pushScope();
    for (const auto& s : b.stmts) compileStmt(*s);
    if (newScope) popScope();
}

void FnCompiler::compileFinallyBody(const Stmt* body, std::size_t scopeDepth,
                                    std::size_t handlerDepth) {
    if (!body) return;

    auto savedScopes = scopes_;
    auto savedHandlers = activeHandlers_;

    if (scopes_.size() > scopeDepth) scopes_.resize(scopeDepth);
    if (activeHandlers_.size() > handlerDepth)
        activeHandlers_.resize(handlerDepth);

    if (auto* b = dynamic_cast<const Block*>(body))
        compileBlock(*b, true);
    else
        compileStmt(*body);

    activeHandlers_ = std::move(savedHandlers);
    scopes_ = std::move(savedScopes);
}

void FnCompiler::unwindHandlersTo(std::size_t depth) {
    for (std::size_t i = activeHandlers_.size(); i > depth; --i) {
        ActiveHandler h = activeHandlers_[i - 1];
        emit(bc::Op::TryEnd);
        if (h.kind == ActiveHandler::Kind::Finally)
            compileFinallyBody(h.finallyBody, h.scopeDepth, i - 1);
    }
}

void FnCompiler::compileStmt(const Stmt& s) {
    if (auto* b = dynamic_cast<const Block*>(&s)) {
        compileBlock(*b, true);
        return;
    }
    if (auto* v = dynamic_cast<const VarDecl*>(&s)) {
        std::uint32_t slot = allocSlot();
        if (v->init) {
            Type rt = g_.resolveType(v->type);
            // all so pode ser atribuido a quantic
            if (auto* id = dynamic_cast<const Ident*>(v->init.get())) {
                if (id->name == "__quantic_all__" && !isQuanticType(rt) && !(rt.isAuto || rt.base == "auto" || rt.empty()))
                    error("o valor 'all' so pode ser atribuido a variaveis do tipo quantic", v->line, v->col);
            }
            compileExpr(*v->init);
            if (isFifoType(rt)) { emit(bc::Op::ToFifo); }
            else if (isQuanticType(rt)) { emit(bc::Op::ToQuantic); }
        } else {
            pushDefault(v->type);
        }
        emit(bc::Op::StoreLocal);
        emitU32(slot);
        scopes_.back()[v->name] = LocalInfo{slot, v->type};
        return;
    }
    if (auto* e = dynamic_cast<const ExprStmt*>(&s)) {
        if (auto* b = dynamic_cast<const Binary*>(e->expr.get())) {
            if (isComparisonOp(b->op))
                error("o operador '" + b->op +
                          "' compara valores e nao atribui; use '=' para atribuir",
                      b->line, b->col);
        }
        compileExpr(*e->expr);
        emit(bc::Op::Pop);
        return;
    }
    if (auto* i = dynamic_cast<const IfStmt*>(&s)) {
        std::uint32_t elseL = newLabel();
        std::uint32_t endL = newLabel();
        compileExpr(*i->cond);
        jump(bc::Op::JumpIfFalse, elseL);
        compileStmt(*i->thenS);
        jump(bc::Op::Jump, endL);
        bindLabel(elseL);
        if (i->elseS) compileStmt(*i->elseS);
        bindLabel(endL);
        return;
    }
    if (auto* w = dynamic_cast<const WhileStmt*>(&s)) {
        std::uint32_t startL = newLabel();
        std::uint32_t endL = newLabel();
        bindLabel(startL);
        compileExpr(*w->cond);
        jump(bc::Op::JumpIfFalse, endL);
        breakTargets_.push_back(endL);
        continueTargets_.push_back(startL);
        breakHandlerDepths_.push_back(activeHandlers_.size());
        continueHandlerDepths_.push_back(activeHandlers_.size());
        compileStmt(*w->body);
        continueHandlerDepths_.pop_back();
        breakHandlerDepths_.pop_back();
        continueTargets_.pop_back();
        breakTargets_.pop_back();
        jump(bc::Op::Jump, startL);
        bindLabel(endL);
        return;
    }
    if (auto* f = dynamic_cast<const ForStmt*>(&s)) {
        pushScope();
        if (f->init) compileStmt(*f->init);
        std::uint32_t condL = newLabel();
        std::uint32_t stepL = newLabel();
        std::uint32_t endL = newLabel();
        bindLabel(condL);
        if (f->cond) {
            compileExpr(*f->cond);
            jump(bc::Op::JumpIfFalse, endL);
        }
        breakTargets_.push_back(endL);
        continueTargets_.push_back(stepL);
        breakHandlerDepths_.push_back(activeHandlers_.size());
        continueHandlerDepths_.push_back(activeHandlers_.size());
        compileStmt(*f->body);
        continueHandlerDepths_.pop_back();
        breakHandlerDepths_.pop_back();
        continueTargets_.pop_back();
        breakTargets_.pop_back();
        bindLabel(stepL);
        if (f->step) {
            compileExpr(*f->step);
            emit(bc::Op::Pop);
        }
        jump(bc::Op::Jump, condL);
        bindLabel(endL);
        popScope();
        return;
    }
    if (auto* f = dynamic_cast<const ForeachStmt*>(&s)) {
        pushScope();
        std::uint32_t iterSlot = allocSlot();
        std::uint32_t idxSlot = allocSlot();
        std::uint32_t startL = newLabel();
        std::uint32_t incL = newLabel();
        std::uint32_t endL = newLabel();

        compileExpr(*f->iterable);
        emit(bc::Op::StoreLocal);
        emitU32(iterSlot);
        emit(bc::Op::PushInt);
        emitI64(0);
        emit(bc::Op::StoreLocal);
        emitU32(idxSlot);

        bindLabel(startL);
        emit(bc::Op::LoadLocal);
        emitU32(idxSlot);
        emit(bc::Op::LoadLocal);
        emitU32(iterSlot);
        emit(bc::Op::Len);
        emit(bc::Op::Lt);
        jump(bc::Op::JumpIfFalse, endL);

        std::uint32_t varSlot = allocSlot();
        if (f->byRef) {
            emit(bc::Op::LoadLocal);
            emitU32(iterSlot);
            emit(bc::Op::LoadLocal);
            emitU32(idxSlot);
            emit(bc::Op::IndexRef);
            emit(bc::Op::BindLocalRef);
            emitU32(varSlot);
        } else {
            emit(bc::Op::LoadLocal);
            emitU32(iterSlot);
            emit(bc::Op::LoadLocal);
            emitU32(idxSlot);
            emit(bc::Op::IndexGet);
            emit(bc::Op::StoreLocal);
            emitU32(varSlot);
        }

        scopes_.back()[f->name] = LocalInfo{varSlot, f->hasType ? f->type : Type()};
        breakTargets_.push_back(endL);
        continueTargets_.push_back(incL);
        breakHandlerDepths_.push_back(activeHandlers_.size());
        continueHandlerDepths_.push_back(activeHandlers_.size());
        compileStmt(*f->body);
        continueHandlerDepths_.pop_back();
        breakHandlerDepths_.pop_back();
        continueTargets_.pop_back();
        breakTargets_.pop_back();

        bindLabel(incL);
        emit(bc::Op::LoadLocal);
        emitU32(idxSlot);
        emit(bc::Op::PushInt);
        emitI64(1);
        emit(bc::Op::Add);
        emit(bc::Op::StoreLocal);
        emitU32(idxSlot);
        jump(bc::Op::Jump, startL);
        bindLabel(endL);
        popScope();
        return;
    }
    if (auto* d = dynamic_cast<const DoWhileStmt*>(&s)) {
        std::uint32_t startL = newLabel();
        std::uint32_t condL = newLabel();
        std::uint32_t endL = newLabel();
        bindLabel(startL);
        breakTargets_.push_back(endL);
        continueTargets_.push_back(condL);
        breakHandlerDepths_.push_back(activeHandlers_.size());
        continueHandlerDepths_.push_back(activeHandlers_.size());
        compileStmt(*d->body);
        continueHandlerDepths_.pop_back();
        breakHandlerDepths_.pop_back();
        continueTargets_.pop_back();
        breakTargets_.pop_back();
        bindLabel(condL);
        compileExpr(*d->cond);
        jump(bc::Op::JumpIfTrue, startL);
        bindLabel(endL);
        return;
    }
    if (auto* sw = dynamic_cast<const SwitchStmt*>(&s)) {
        std::uint32_t condSlot = allocSlot();
        std::uint32_t endL = newLabel();
        std::vector<std::uint32_t> bodyLabels;
        bodyLabels.reserve(sw->cases.size());
        for (std::size_t i = 0; i < sw->cases.size(); ++i)
            bodyLabels.push_back(newLabel());

        compileExpr(*sw->cond);
        emit(bc::Op::StoreLocal);
        emitU32(condSlot);

        std::uint32_t defaultL = std::numeric_limits<std::uint32_t>::max();
        for (std::size_t i = 0; i < sw->cases.size(); ++i) {
            const auto& c = sw->cases[i];
            if (!c.value) {
                defaultL = bodyLabels[i];
                continue;
            }
            emit(bc::Op::LoadLocal);
            emitU32(condSlot);
            compileExpr(*c.value);
            emit(bc::Op::Eq);
            jump(bc::Op::JumpIfTrue, bodyLabels[i]);
        }
        if (defaultL != std::numeric_limits<std::uint32_t>::max())
            jump(bc::Op::Jump, defaultL);
        else
            jump(bc::Op::Jump, endL);

        breakTargets_.push_back(endL);
        breakHandlerDepths_.push_back(activeHandlers_.size());
        for (std::size_t i = 0; i < sw->cases.size(); ++i) {
            bindLabel(bodyLabels[i]);
            for (const auto& st : sw->cases[i].stmts) compileStmt(*st);
        }
        breakHandlerDepths_.pop_back();
        breakTargets_.pop_back();
        bindLabel(endL);
        return;
    }
    if (auto* t = dynamic_cast<const TryCatchStmt*>(&s)) {
        const bool hasCatch = t->catchBody != nullptr;
        const bool hasFinally = t->finallyBody != nullptr;

        if (hasFinally) {
            std::size_t finallyScopeDepth = scopes_.size();
            std::uint32_t finallyL = newLabel();
            std::uint32_t endL = newLabel();

            activeHandlers_.push_back(
                {ActiveHandler::Kind::Finally, t->finallyBody.get(),
                 finallyScopeDepth});
            jump(bc::Op::TryBegin, finallyL);

            if (hasCatch) {
                std::uint32_t catchL = newLabel();
                std::uint32_t afterCatchL = newLabel();

                activeHandlers_.push_back(
                    {ActiveHandler::Kind::Catch, nullptr, scopes_.size()});
                jump(bc::Op::TryBegin, catchL);
                compileStmt(*t->tryBody);
                emit(bc::Op::TryEnd);
                activeHandlers_.pop_back();
                jump(bc::Op::Jump, afterCatchL);

                bindLabel(catchL);
                pushScope();
                std::uint32_t errSlot = allocSlot();
                scopes_.back()[t->errorName] = LocalInfo{errSlot, Type()};
                emit(bc::Op::StoreLocal);
                emitU32(errSlot);
                compileStmt(*t->catchBody);
                popScope();
                bindLabel(afterCatchL);
            } else {
                compileStmt(*t->tryBody);
            }

            emit(bc::Op::TryEnd);
            activeHandlers_.pop_back();
            std::size_t finallyHandlerDepth = activeHandlers_.size();

            compileFinallyBody(t->finallyBody.get(), finallyScopeDepth,
                               finallyHandlerDepth);
            jump(bc::Op::Jump, endL);

            bindLabel(finallyL);
            std::uint32_t pendingSlot = allocSlot();
            emit(bc::Op::StoreLocal);
            emitU32(pendingSlot);
            compileFinallyBody(t->finallyBody.get(), finallyScopeDepth,
                               finallyHandlerDepth);
            emit(bc::Op::LoadLocal);
            emitU32(pendingSlot);
            emit(bc::Op::Throw);
            bindLabel(endL);
            return;
        }

        std::uint32_t catchL = newLabel();
        std::uint32_t endL = newLabel();
        activeHandlers_.push_back(
            {ActiveHandler::Kind::Catch, nullptr, scopes_.size()});
        jump(bc::Op::TryBegin, catchL);
        compileStmt(*t->tryBody);
        emit(bc::Op::TryEnd);
        activeHandlers_.pop_back();
        jump(bc::Op::Jump, endL);

        if (hasCatch) {
            bindLabel(catchL);
            pushScope();
            std::uint32_t errSlot = allocSlot();
            scopes_.back()[t->errorName] = LocalInfo{errSlot, Type()};
            emit(bc::Op::StoreLocal);
            emitU32(errSlot);
            compileStmt(*t->catchBody);
            popScope();
        }
        bindLabel(endL);
        return;
    }
    if (auto* x = dynamic_cast<const ThrowStmt*>(&s)) {
        compileExpr(*x->value);
        emit(bc::Op::Throw);
        return;
    }
    if (auto* d = dynamic_cast<const DeleteStmt*>(&s)) {
        auto* id = dynamic_cast<const Ident*>(d->target.get());
        if (id) {
            std::uint32_t slot = 0;
            if (lookupLocal(id->name, slot)) {
                emit(bc::Op::LoadLocalRef);
                emitU32(slot);
                emit(bc::Op::DeleteRef);
                return;
            }
            std::string q = g_.resolveGlobal(prefix_, id->name);
            auto it = g_.globalIndex_.find(q);
            if (!q.empty() && it != g_.globalIndex_.end()) {
                emit(bc::Op::LoadGlobalRef);
                emitU32(g_.globals_[it->second].id);
                emit(bc::Op::DeleteRef);
                return;
            }
        }
        compileExpr(*d->target);
        emit(bc::Op::DeleteRef);
        return;
    }
    if (auto* r = dynamic_cast<const ReturnStmt*>(&s)) {
        if (!r->value && mustReturnValue_)
            error("O método específico foi projetado para retornar alguma coisa e você não o fez retornar!",
                  s.line, s.col);
        if (!activeHandlers_.empty()) {
            if (r->value)
                compileExpr(*r->value);
            else
                emit(bc::Op::PushNull);
            std::uint32_t retSlot = allocSlot();
            emit(bc::Op::StoreLocal);
            emitU32(retSlot);
            unwindHandlersTo(0);
            emit(bc::Op::LoadLocal);
            emitU32(retSlot);
            emit(bc::Op::Return);
            return;
        }
        if (r->value)
            compileExpr(*r->value);
        else
            emit(bc::Op::PushNull);
        emit(bc::Op::Return);
        return;
    }
    if (dynamic_cast<const BreakStmt*>(&s)) {
        if (breakTargets_.empty())
            error("'break' so pode ser usado dentro de um laco ou switch",
                  s.line, s.col);
        unwindHandlersTo(breakHandlerDepths_.back());
        jump(bc::Op::Jump, breakTargets_.back());
        return;
    }
    if (dynamic_cast<const ContinueStmt*>(&s)) {
        if (continueTargets_.empty())
            error("'continue' so pode ser usado dentro de um laco", s.line,
                  s.col);
        unwindHandlersTo(continueHandlerDepths_.back());
        jump(bc::Op::Jump, continueTargets_.back());
        return;
    }
    if (dynamic_cast<const NopsStmt*>(&s)) {
        emit(bc::Op::Nop);
        return;
    }
    if (dynamic_cast<const EmptyStmt*>(&s)) {
        emit(bc::Op::Nop);
        return;
    }
}

BytecodeGenerator::BytecodeGenerator(std::string sourceFile)
    : sourceFile_(std::move(sourceFile)) {}

std::uint32_t BytecodeGenerator::intern(const std::string& s) {
    auto it = stringIndex_.find(s);
    if (it != stringIndex_.end()) return it->second;
    std::uint32_t id = static_cast<std::uint32_t>(program_.strings.size());
    program_.strings.push_back(s);
    stringIndex_[s] = id;
    return id;
}

void BytecodeGenerator::collect(const std::vector<DeclPtr>& decls,
                                const std::string& prefix) {
    for (const auto& d : decls) collectOne(*d, prefix);
}

static std::string methodSig(const std::string& name, std::size_t arity) {
    return name + "#" + std::to_string(arity);
}

void BytecodeGenerator::collectOne(const Decl& d, const std::string& prefix) {
    if (auto* im = dynamic_cast<const ImportDecl*>(&d)) {
        for (const auto& module : im->resolvedModules) {
            std::string scoped = joinName(rootPrefix_, module);
            if (std::find(importScopes_.begin(), importScopes_.end(), scoped) ==
                importScopes_.end())
                importScopes_.push_back(scoped);

            std::string last = simpleName(scoped);
            importAliases_[last] = scoped;
            if (!im->alias.empty()) importAliases_[im->alias] = scoped;
        }
        return;
    }
    if (auto* a = dynamic_cast<const AliasDecl*>(&d)) {
        std::string q = joinName(prefix, a->name);
        if (typeAliases_.find(q) != typeAliases_.end())
            throw DjError("o alias '" + q + "' foi declarado mais de uma vez",
                          a->line, a->col);
        typeAliases_[q] = a->type;
        return;
    }
    if (auto* itf = dynamic_cast<const InterfaceDecl*>(&d)) {
        std::string q = joinName(prefix, itf->name);
        if (interfaces_.count(q) || classes_.count(q))
            throw DjError("o tipo '" + q + "' foi declarado mais de uma vez", itf->line, itf->col);
        InterfaceSym is;
        is.decl = itf;
        is.qualified = q;
        for (const auto& m : itf->methods)
            is.required.push_back(methodSig(m->name, m->params.size()));
        interfaces_[q] = is;
        return;
    }
    if (auto* cd = dynamic_cast<const ClassDecl*>(&d)) {
        std::string q = joinName(prefix, cd->name);
        if (interfaces_.count(q) || classes_.count(q))
            throw DjError("o tipo '" + q + "' foi declarado mais de uma vez", cd->line, cd->col);
        ClassSym cs;
        cs.decl = cd;
        cs.qualified = q;
        cs.base = cd->baseName;
        cs.interfaces = cd->interfaces;
        for (const auto& f : cd->fields) {
            cs.fieldNames.push_back(f.name);
            cs.fieldTypes[f.name] = f.type;
        }
        for (const auto& m : cd->methods) {
            std::string mq = q + "." + m->name + "#" + std::to_string(m->params.size());
            FuncSym fs;
            fs.decl = m.get();
            fs.qualified = mq;
            fs.prefix = q; // method scope
            funcs_.push_back(fs);
            funcIndex_[mq] = funcs_.size() - 1;
            if (m->isConstructor) {
                cs.methodSigs[methodSig("this", m->params.size())] = mq;
            } else {
                cs.methodSigs[methodSig(m->name, m->params.size())] = mq;
            }
        }
        classes_[q] = cs;
        return;
    }
    if (auto* f = dynamic_cast<const FuncDecl*>(&d)) {
        std::string q = joinName(prefix, f->name);
        auto it = funcIndex_.find(q);
        if (it == funcIndex_.end()) {
            FuncSym fs;
            fs.decl = f;
            fs.qualified = q;
            fs.prefix = prefix;
            funcs_.push_back(fs);
            funcIndex_[q] = funcs_.size() - 1;
            return;
        }
        FuncSym& old = funcs_[it->second];
        bool oldBody = old.decl && old.decl->body && !old.decl->prototype;
        bool newBody = f->body && !f->prototype;
        if (oldBody && newBody)
            throw DjError("a funcao '" + q + "' foi definida mais de uma vez",
                          f->line, f->col);
        if (newBody) {
            old.decl = f;
            old.prefix = prefix;
        }
        return;
    }
    if (auto* v = dynamic_cast<const GlobalVarDecl*>(&d)) {
        std::string q = joinName(prefix, v->name);
        if (globalIndex_.find(q) != globalIndex_.end())
            throw DjError("a variavel global '" + q + "' foi declarada mais de "
                          "uma vez",
                          v->line, v->col);
        GlobalSym gs;
        gs.decl = v;
        gs.qualified = q;
        gs.prefix = prefix;
        globals_.push_back(gs);
        globalIndex_[q] = globals_.size() - 1;
        return;
    }
    if (auto* g = dynamic_cast<const GroupDecl*>(&d)) {
        collect(g->decls, joinName(prefix, g->name));
        return;
    }
}


std::string BytecodeGenerator::resolveTypeName(const std::string& name) const {
    if (classes_.count(name) || interfaces_.count(name)) return name;
    for (const auto& kv : classes_) {
        if (simpleName(kv.first) == name) return kv.first;
    }
    for (const auto& kv : interfaces_) {
        if (simpleName(kv.first) == name) return kv.first;
    }
    return name;
}

const BytecodeGenerator::ClassSym* BytecodeGenerator::findClass(const std::string& name) const {
    std::string q = resolveTypeName(name);
    auto it = classes_.find(q);
    if (it != classes_.end()) return &it->second;
    return nullptr;
}

const BytecodeGenerator::InterfaceSym* BytecodeGenerator::findInterface(const std::string& name) const {
    std::string q = resolveTypeName(name);
    auto it = interfaces_.find(q);
    if (it != interfaces_.end()) return &it->second;
    return nullptr;
}
Type BytecodeGenerator::resolveType(const Type& t) const {
    Type out = t;
    // Resolve cadeias de alias (alias A = int; alias B = A;).
    for (std::size_t guard = 0; guard < 32; ++guard) {
        const Type* alias = nullptr;
        auto it = typeAliases_.find(out.base);
        if (it != typeAliases_.end()) {
            alias = &it->second;
        } else {
            for (const auto& kv : typeAliases_) {
                if (simpleName(kv.first) == out.base) {
                    alias = &kv.second;
                    break;
                }
            }
        }
        if (!alias || alias->base == out.base) break;
        Type merged = *alias;
        merged.arrayDepth += out.arrayDepth;
        merged.pointerDepth += out.pointerDepth;
        if (out.assocKey) merged.assocKey = out.assocKey;
        out = merged;
    }
    return out;
}

std::string BytecodeGenerator::resolveFunc(const std::string& prefix,
                                           const std::string& name) const {
    auto lookup = [&](const std::string& n) -> std::string {
        std::string p = prefix;
        for (;;) {
            std::string q = joinName(p, n);
            if (funcIndex_.find(q) != funcIndex_.end()) return q;
            if (p.empty()) break;
            std::size_t dot = p.rfind('.');
            p = (dot == std::string::npos) ? "" : p.substr(0, dot);
        }
        for (const auto& scope : importScopes_) {
            std::string q = joinName(scope, n);
            if (funcIndex_.find(q) != funcIndex_.end()) return q;
        }
        return "";
    };

    std::string found = lookup(name);
    if (!found.empty()) return found;

    std::size_t dot = name.find('.');
    std::string first = dot == std::string::npos ? name : name.substr(0, dot);
    auto alias = importAliases_.find(first);
    if (alias != importAliases_.end()) {
        std::string expanded = alias->second;
        if (dot != std::string::npos) expanded += name.substr(dot);
        found = lookup(expanded);
        if (!found.empty()) return found;
    }
    return "";
}

std::string BytecodeGenerator::resolveGlobal(const std::string& prefix,
                                             const std::string& name) const {
    auto lookup = [&](const std::string& n) -> std::string {
        std::string p = prefix;
        for (;;) {
            std::string q = joinName(p, n);
            if (globalIndex_.find(q) != globalIndex_.end()) return q;
            if (p.empty()) break;
            std::size_t dot = p.rfind('.');
            p = (dot == std::string::npos) ? "" : p.substr(0, dot);
        }
        for (const auto& scope : importScopes_) {
            std::string q = joinName(scope, n);
            if (globalIndex_.find(q) != globalIndex_.end()) return q;
        }
        return "";
    };

    std::string found = lookup(name);
    if (!found.empty()) return found;

    std::size_t dot = name.find('.');
    std::string first = dot == std::string::npos ? name : name.substr(0, dot);
    auto alias = importAliases_.find(first);
    if (alias != importAliases_.end()) {
        std::string expanded = alias->second;
        if (dot != std::string::npos) expanded += name.substr(dot);
        found = lookup(expanded);
        if (!found.empty()) return found;
    }
    return "";
}

void BytecodeGenerator::build() {
    auto initIt = funcIndex_.find("__djavi_init__");
    // init is function 0 slot (not in funcs_ list by id? we reserve slot 0 manually)
    // find main
    auto mainIt = funcIndex_.find("main");
    if (mainIt == funcIndex_.end()) {
        // try simple name
        for (auto& kv : funcIndex_) {
            if (simpleName(kv.first) == "main") { mainIt = funcIndex_.find(kv.first); break; }
        }
    }
    if (mainIt == funcIndex_.end())
        throw DjError("nao encontrei a funcao 'main'", 1, 1,
                      "Todo programa Djavi precisa de uma funcao main(). "
                      "Exemplo:\n  void main() {\n      writeln(\"Oi!\");\n  }");

    const FuncSym& mainSym = funcs_[mainIt->second];
    const FuncDecl& mainDecl = *mainSym.decl;
    Type mainParam = mainDecl.params.empty() ? Type() : resolveType(mainDecl.params[0].type);
    program_.entry = mainSym.id;
    program_.entryPassArgs = (mainDecl.params.size() == 1 && mainParam.base == "string" && mainParam.arrayDepth >= 1);

    for (std::size_t i = 0; i < globals_.size(); ++i)
        program_.globals[i].name = globals_[i].qualified;
    for (std::size_t i = 0; i < funcs_.size(); ++i) {
        program_.functions[i + 0].name = funcs_[i].qualified; // functions[0] is init, funcs ids start at 1
        const FuncDecl& f = *funcs_[i].decl;
        std::uint32_t pc = static_cast<std::uint32_t>(f.params.size());
        if (f.isMethod) pc += 1;
        // store in slot by id
        // but we assigned sequentially above; easier set by index+1
    }
    // fix: set by id
    for (std::size_t i = 0; i < funcs_.size(); ++i) {
        auto& fi = program_.functions[funcs_[i].id];
        fi.name = funcs_[i].qualified;
        const FuncDecl& f = *funcs_[i].decl;
        std::uint32_t pc = static_cast<std::uint32_t>(f.params.size());
        if (f.isMethod) pc += 1;
        fi.paramCount = pc;
    }
    (void)initIt;
}

void BytecodeGenerator::buildClasses() {
    // normalize names
    for (auto& kv : classes_) {
        auto& c = kv.second;
        if (!c.base.empty()) c.base = resolveTypeName(c.base);
        for (auto& iname : c.interfaces) iname = resolveTypeName(iname);
        if (!c.base.empty() && interfaces_.count(c.base) && c.interfaces.empty()) {
            c.interfaces.push_back(c.base);
            c.base.clear();
        }
    }
    // validate
    for (auto& kv : classes_) {
        auto& c = kv.second;
        std::string cur = c.base;
        for (int guard=0; guard<256 && !cur.empty(); ++guard) {
            if (cur == c.qualified)
                throw DjError("heranca circular na classe '" + c.qualified + "'", c.decl->line, c.decl->col);
            auto* b = findClass(cur);
            if (!b) throw DjError("classe base '" + cur + "' nao encontrada para '" + c.qualified + "'", c.decl->line, c.decl->col);
            cur = b->base;
        }
        for (const auto& iname : c.interfaces) {
            if (!findInterface(iname))
                throw DjError("interface '" + iname + "' nao encontrada para a classe '" + c.qualified + "'", c.decl->line, c.decl->col);
        }
    }

    std::unordered_map<std::string, bc::ClassInfo> built;
    std::function<const bc::ClassInfo&(const std::string&)> buildOne;
    buildOne = [&](const std::string& q) -> const bc::ClassInfo& {
        auto itb = built.find(q);
        if (itb != built.end()) return itb->second;
        auto& cs = classes_[q];
        bc::ClassInfo ci;
        ci.name = q;
        ci.base = cs.base;
        ci.interfaces = cs.interfaces;
        if (!cs.base.empty()) {
            const auto& bi = buildOne(cs.base);
            ci.fields = bi.fields;
            ci.methods = bi.methods;
        }
        for (const auto& f : cs.fieldNames) {
            if (std::find(ci.fields.begin(), ci.fields.end(), f) == ci.fields.end())
                ci.fields.push_back(f);
        }
        for (const auto& m : cs.decl->methods) {
            if (m->isConstructor) {
                bc::MethodInfo mi; mi.name = "this"; mi.arity = static_cast<std::uint32_t>(m->params.size());
                auto fit = funcIndex_.find(q + ".this#" + std::to_string(mi.arity));
                if (fit == funcIndex_.end()) continue;
                mi.funcId = funcs_[fit->second].id;
                ci.ctors.push_back(mi);
                continue;
            }
            bc::MethodInfo mi; mi.name = m->name; mi.arity = static_cast<std::uint32_t>(m->params.size());
            auto fit = funcIndex_.find(q + "." + m->name + "#" + std::to_string(mi.arity));
            if (fit == funcIndex_.end()) continue;
            mi.funcId = funcs_[fit->second].id;
            bool replaced = false;
            for (auto& ex : ci.methods) {
                if (ex.name == mi.name && ex.arity == mi.arity) { ex.funcId = mi.funcId; replaced = true; break; }
            }
            if (!replaced) ci.methods.push_back(mi);
            if (m->isOverride) {
                bool foundInBase = false;
                std::string cur = cs.base;
                while (!cur.empty() && !foundInBase) {
                    const auto* b = findClass(cur);
                    if (!b) break;
                    for (const auto& bm : b->decl->methods) {
                        if (!bm->isConstructor && bm->name == m->name && bm->params.size() == m->params.size()) { foundInBase = true; break; }
                    }
                    cur = b->base;
                }
                if (!foundInBase)
                    throw DjError("o metodo '" + m->name + "' usa 'override' mas nao existe metodo correspondente na classe base", m->line, m->col);
            }
        }
        for (const auto& iname : ci.interfaces) {
            const auto* is = findInterface(iname);
            if (!is) continue;
            for (const auto& req : is->required) {
                std::string rname = req.substr(0, req.find('#'));
                std::uint32_t rarity = static_cast<std::uint32_t>(std::stoul(req.substr(req.find('#') + 1)));
                bool ok = false;
                for (const auto& mm : ci.methods) if (mm.name == rname && mm.arity == rarity) { ok = true; break; }
                if (!ok)
                    throw DjError("Amigo! Você herdou uma interface mas não implementou os seus métodos!", cs.decl->line, cs.decl->col);
            }
        }
        built[q] = std::move(ci);
        return built[q];
    };

    std::vector<std::string> names;
    names.reserve(classes_.size());
    for (auto& kv : classes_) names.push_back(kv.first);
    std::sort(names.begin(), names.end());
    for (const auto& n : names) program_.classes.push_back(buildOne(n));
}

bc::Program BytecodeGenerator::generate(const Program& program) {
    rootPrefix_ = program.moduleName;
    collect(program.decls, program.moduleName);

    for (std::size_t i = 0; i < funcs_.size(); ++i)
        funcs_[i].id = static_cast<std::uint32_t>(i + 1);
    for (std::size_t i = 0; i < globals_.size(); ++i)
        globals_[i].id = static_cast<std::uint32_t>(i);

    program_.functions.assign(funcs_.size() + 1, bc::FunctionInfo{});
    program_.globals.clear();
    program_.globals.reserve(globals_.size());
    for (const auto& g : globals_) {
        bc::GlobalInfo gi;
        gi.name = g.qualified;
        program_.globals.push_back(std::move(gi));
    }

    build();

    buildClasses();

    FnCompiler init(*this, nullptr, "");
    init.compileInit();
    program_.functions[0] = init.info();

    for (const auto& fs : funcs_) {
        FnCompiler fc(*this, &fs, fs.prefix);
        fc.compileFunction();
        program_.functions[fs.id] = fc.info();
    }

    return program_;
}

} // namespace djavi
