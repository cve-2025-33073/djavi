// ============================================================================
//  Djavi - implementacao do analisador sintatico
//  Autor: JavaNunes Rosenberg <javanunes@gmail.com> - 05/12/2026 - GPLv2
// ============================================================================
#include "parser.hpp"
#include "keywords.hpp"
#include <cctype>
#include <utility>

namespace djavi {

Parser::Parser(std::vector<Token> tokens, std::string filename)
    : toks_(std::move(tokens)), filename_(std::move(filename)) {
    if (toks_.empty() || !toks_.back().is(TokKind::End)) {
        Token end;
        end.kind = TokKind::End;
        int l = toks_.empty() ? 1 : toks_.back().line;
        int c = toks_.empty() ? 1 : toks_.back().col;
        end.line = l;
        end.col = c;
        toks_.push_back(end);
    }
}

const Token& Parser::cur() const { return toks_[pos_ < toks_.size() ? pos_ : toks_.size() - 1]; }

const Token& Parser::peekAt(size_t off) const {
    size_t i = pos_ + off;
    if (i >= toks_.size()) return toks_.back();
    return toks_[i];
}

const Token& Parser::advance() {
    const Token& t = cur();
    if (pos_ + 1 < toks_.size()) ++pos_;
    return t;
}

bool Parser::atEnd() const { return cur().is(TokKind::End); }

bool Parser::check(const char* text) const {
    return cur().kind != TokKind::End && cur().text == text;
}

bool Parser::match(const char* text) {
    if (check(text)) {
        advance();
        return true;
    }
    return false;
}

void Parser::expect(const char* text, const std::string& friendlyMsg,
                    const std::string& hint) {
    if (!check(text)) fail(friendlyMsg, hint);
    advance();
}

std::string Parser::expectIdent(const std::string& friendlyMsg) {
    if (cur().kind != TokKind::Identifier) fail(friendlyMsg);
    return advance().text;
}

std::string Parser::parseAnnotation() {
    expect("@", "erro interno: esperava '@'");
    if (cur().kind != TokKind::Identifier || cur().text.empty())
        fail("esperava o nome da anotacao depois de '@'",
             "Use somente letras, como em @safe.");
    for (unsigned char c : cur().text) {
        if (!std::isalpha(c))
            fail("o nome da anotacao so pode conter letras",
                 "Use somente letras, como em @safe.");
    }
    return advance().text;
}

void Parser::fail(const std::string& msg, const std::string& hint) const {
    throw DjError(msg, cur().line, cur().col, hint);
}

// ---------------------------------------------------------------------------
// Tipos
// ---------------------------------------------------------------------------
bool Parser::isTypeKeyword(const std::string& s) {
    static const char* types[] = {
        "void", "bool", "byte", "ubyte", "short", "ushort",
        "int", "uint", "long", "ulong", "cent", "ucent",
        "float", "double", "real", "ifloat", "idouble", "ireal",
        "cfloat", "cdouble", "creal", "char", "wchar", "dchar",
        "string", "json", "size_t", "auto",
        "int8", "int16", "int32", "int64",
        "uint8", "uint16", "uint32", "uint64",
        "float32", "float64", "fifo", "quantic", nullptr};
    for (int i = 0; types[i]; ++i)
        if (s == types[i]) return true;
    return false;
}

Type Parser::parseType() {
    if (cur().kind != TokKind::Identifier)
        fail("eu esperava um tipo (como int, string ou double) aqui",
             "Um tipo sempre vem antes do nome: int idade = 10;");
    Type t;
    t.base = advance().text;
    t.isAuto = (t.base == "auto");
    while (check("*")) {
        advance();
        ++t.pointerDepth;
    }
    // Array associativo: valor[tipoChave] (ex.: string[string]).
    if (check("[")) {
        size_t save = pos_;
        advance(); // [
        if (cur().kind == TokKind::Identifier && isTypeKeyword(cur().text)) {
            Type key = parseType();
            if (check("]")) {
                advance(); // ]
                t.assocKey = std::make_shared<Type>(std::move(key));
                return t;
            }
        }
        pos_ = save;
    }
    while (check("[") && peekAt(1).is("]")) {
        advance();
        advance();
        ++t.arrayDepth;
    }
    return t;
}

// Tipo do lado direito de um "alias". Aceita a forma direta (int, double,
// ubyte[]) e as formas de Typedef usadas em D:
//   alias Metro = Typedef!double;
//   alias Segundo = Typedef!(double, 0.0, "segundo");
// Os metadados do Typedef (valor padrao e nome) sao aceitos e ignorados.
Type Parser::parseAliasType() {
    if (check("Typedef")) {
        advance();
        expect("!", "depois de 'Typedef' eu esperava '!'",
               "Exemplo: alias Metro = Typedef!double;");
        if (match("(")) {
            Type t = parseAliasType();
            while (match(",")) parseExpression();
            expect(")",
                   "esperava ')' para fechar Typedef!(...)");
            while (check("[") && peekAt(1).is("]")) {
                advance();
                advance();
                ++t.arrayDepth;
            }
            return t;
        }
        return parseAliasType();
    }
    return parseType();
}

std::string Parser::parseQualifiedName() {
    std::string n = expectIdent("eu esperava um nome depois de 'group'");
    while (match(".")) {
        n += ".";
        n += expectIdent("eu esperava um nome depois do '.'");
    }
    return n;
}

// Detecta se o proximo trecho parece "tipo nome" (declaracao de variavel).
bool Parser::looksLikeVarDecl() const {
    size_t i = pos_;
    if (i >= toks_.size() || toks_[i].kind != TokKind::Identifier) return false;
    const std::string& first = toks_[i].text;
    if (first == "if" || first == "else" || first == "while" ||
        first == "for" || first == "foreach" || first == "return" ||
        first == "break" || first == "continue" || first == "nops" ||
        first == "group" || first == "global" || first == "do" ||
        first == "switch" || first == "case" || first == "default" ||
        first == "import" || first == "module" || first == "new" ||
        first == "try" || first == "catch" || first == "finally" ||
        first == "throw")
        return false;

    ++i;
    while (i < toks_.size() && toks_[i].is("*")) ++i;
    // array associativo: tipo[tipoChave]
    if (i + 2 < toks_.size() && toks_[i].is("[") &&
        toks_[i + 1].kind == TokKind::Identifier &&
        isTypeKeyword(toks_[i + 1].text)) {
        size_t j = i + 2;
        while (j < toks_.size() && toks_[j].is("*")) ++j;
        while (j + 1 < toks_.size() && toks_[j].is("[") && toks_[j + 1].is("]"))
            j += 2;
        if (j < toks_.size() && toks_[j].is("]"))
            i = j + 1;
    }
    while (i + 1 < toks_.size() && toks_[i].is("[") && toks_[i + 1].is("]"))
        i += 2;
    return i < toks_.size() && toks_[i].kind == TokKind::Identifier;
}

// ---------------------------------------------------------------------------
// Programa e declaracoes de nivel superior
// ---------------------------------------------------------------------------
Program Parser::parseProgram() {
    Program program;
    while (!atEnd()) {
        // Forma de arquivo: group nome;  (o grupo vale para o arquivo todo)
        // "module" tambem e aceito como apelido compativel com D.
        if (check("group") || check("module")) {
            int gl = cur().line, gc = cur().col;
            advance(); // consome "group"/"module"
            std::string name = parseQualifiedName();

            if (match(";")) {
                if (!program.moduleName.empty())
                    fail("este arquivo ja declarou um group ('" +
                         program.moduleName + "')");
                program.moduleName = name;
                continue;
            }

            if (check("{")) {
                auto g = std::make_unique<GroupDecl>();
                g->line = gl;
                g->col = gc;
                g->name = name;
                advance(); // {
                while (!atEnd() && !check("}")) {
                    if (check("group") || check("module")) {
                        // grupos aninhados sao permitidos
                        advance();
                        std::string sub = parseQualifiedName();
                        expect("{", "depois do nome de um group aninhado esperava '{'");
                        auto ng = std::make_unique<GroupDecl>();
                        ng->name = sub;
                        ng->line = gl;
                        ng->col = gc;
                        while (!atEnd() && !check("}"))
                            ng->decls.push_back(parseTopDecl());
                        expect("}", "faltou fechar o group '" + sub + "' com '}'");
                        g->decls.push_back(std::move(ng));
                    } else {
                        g->decls.push_back(parseTopDecl());
                    }
                }
                expect("}", "faltou fechar o group '" + name + "' com '}'");
                program.decls.push_back(std::move(g));
                continue;
            }

            fail("depois do nome do group/module eu esperava ';' ou '{'",
                 "Exemplos: group meuGrupo;   ou   module meuGrupo;");
        }

        program.decls.push_back(parseTopDecl());
    }
    return program;
}

DeclPtr Parser::parseTopDecl() {
    bool safeAnnotation = false;
    if (check("@")) {
        std::string ann = parseAnnotation();
        if (ann != "safe")
            fail("anotacao '@" + ann + "' nao e suportada", "No momento a anotacao suportada e @safe.");
        safeAnnotation = true;
    }

    if (check("import")) {
        if (safeAnnotation) fail("@safe so pode ser usada antes de uma funcao ou metodo");
        return parseImport();
    }
    if (check("alias")) {
        if (safeAnnotation) fail("@safe so pode ser usada antes de uma funcao ou metodo");
        return parseAlias();
    }
    if (check("class")) {
        if (safeAnnotation) fail("@safe so pode ser usada antes de uma funcao ou metodo");
        return parseClass();
    }
    if (check("interface")) {
        if (safeAnnotation) fail("@safe so pode ser usada antes de uma funcao ou metodo");
        return parseInterface();
    }

    if (check("group") || check("module")) {
        if (safeAnnotation) fail("@safe so pode ser usada antes de uma funcao ou metodo");
        fail("um group dentro de outro grupo deve usar chaves: group nome { ... }");
    }

    if (cur().kind == TokKind::Identifier && isDKeyword(cur().text) &&
        !isTypeKeyword(cur().text)) {
        fail("a palavra reservada D '" + cur().text +
                 "' ainda nao foi implementada em Djavi",
             "Djavi implementa progressivamente a sintaxe de D. Use os recursos "
             "ja suportados ou abra uma solicitacao para este item.");
    }

    int line = cur().line, col = cur().col;
    Type ret = parseType();
    std::string name = expectIdent(
        "eu esperava o nome da funcao ou da variavel depois do tipo '" +
        ret.base + "'");

    if (check("(")) {
        FuncDecl* f = parseFunction(ret, name, line, col);
        f->isSafe = safeAnnotation;
        return DeclPtr(f);
    }
    if (safeAnnotation)
        fail("@safe so pode ser usada antes de uma funcao ou metodo");
    return parseGlobalVar(ret, name, line, col);
}

DeclPtr Parser::parseImport() {
    auto imp = std::make_unique<ImportDecl>();
    imp->line = cur().line;
    imp->col = cur().col;
    expect("import", "erro interno: esperava 'import'");

    // Estilo Java: import static java.lang.Math.*;
    match("static");

    // Estilo D: import io = std.stdio;
    if (cur().kind == TokKind::Identifier && peekAt(1).is("=")) {
        imp->alias = advance().text;
        expect("=", "erro interno: esperava '='");
    }

    imp->path = expectIdent("esperava o nome do modulo depois de 'import'");
    while (match(".")) {
        if (match("*")) {
            imp->wildcard = true;
            break;
        }
        imp->path += ".";
        imp->path += expectIdent("esperava um nome depois do '.' no import");
    }

    // Estilo D: import std.stdio : writeln, write;
    if (!imp->wildcard && match(":")) {
        for (;;) {
            std::string sym = expectIdent(
                "esperava o nome de um simbolo depois de ':' no import");
            if (match("="))
                expectIdent("esperava o novo nome depois de '=' no import");
            imp->symbols.push_back(std::move(sym));
            if (match(",")) continue;
            break;
        }
    }

    expect(";", "esperava ';' no final do import '" + imp->path + "'");
    return imp;
}

DeclPtr Parser::parseAlias() {
    auto a = std::make_unique<AliasDecl>();
    a->line = cur().line;
    a->col = cur().col;
    expect("alias", "erro interno: esperava 'alias'");
    a->name = expectIdent("esperava o nome do alias depois de 'alias'");
    expect("=", "esperava '=' depois do nome do alias '" + a->name + "'",
           "Exemplo: alias Idade = int;");
    a->type = parseAliasType();
    expect(";", "esperava ';' depois do alias '" + a->name + "'");
    return a;
}

FuncDecl* Parser::parseFunction(Type ret, const std::string& name, int line,
                                int col) {
    auto f = std::make_unique<FuncDecl>();
    f->ret = ret;
    f->name = name;
    f->line = line;
    f->col = col;

    expect("(", "esperava '(' depois do nome da funcao '" + name + "'");

    if (!check(")")) {
        for (;;) {
            Param p;
            if (match("global")) p.byRef = true;
            p.type = parseType();
            p.name = expectIdent("esperava o nome deste parametro");
            if (match("=")) p.def = parseExpression();
            f->params.push_back(std::move(p));
            if (match(",")) continue;
            break;
        }
    }

    expect(")", "esperava ')' para fechar os parametros de '" + name + "'");

    if (match(";")) {
        f->prototype = true;
    } else if (check("{")) {
        f->body = parseBlock();
    } else {
        fail("esperava '{' para comecar o corpo da funcao '" + name +
                 "' ou ';' para declarar so o prototipo",
             "Exemplo: int soma(int a, int b) { return a + b; }");
    }
    return f.release();
}

DeclPtr Parser::parseGlobalVar(Type type, const std::string& name, int line,
                               int col) {
    auto v = std::make_unique<GlobalVarDecl>();
    v->type = type;
    v->name = name;
    v->line = line;
    v->col = col;
    if (match("=")) v->init = parseExpression();
    expect(";", "esperava ';' depois da variavel global '" + name + "'");
    return v;
}

DeclPtr Parser::parseInterface() {
    auto d = std::make_unique<InterfaceDecl>();
    d->line = cur().line;
    d->col = cur().col;
    expect("interface", "erro interno: esperava 'interface'");
    d->name = expectIdent("esperava o nome da interface depois de 'interface'");
    expect("{", "esperava '{' para abrir a interface '" + d->name + "'");
    while (!atEnd() && !check("}")) {
        int line = cur().line, col = cur().col;
        Type ret = parseType();
        std::string name = expectIdent("esperava o nome do metodo na interface '" + d->name + "'");
        auto f = std::unique_ptr<FuncDecl>(parseFunction(ret, name, line, col));
        f->isMethod = true;
        if (f->body)
            fail("metodos de interface nao podem ter corpo; apenas a assinatura",
                 "Exemplo: void falar();");
        d->methods.push_back(std::move(f));
    }
    expect("}", "faltou fechar a interface '" + d->name + "' com '}'");
    return d;
}

DeclPtr Parser::parseClass() {
    auto d = std::make_unique<ClassDecl>();
    d->line = cur().line;
    d->col = cur().col;
    expect("class", "erro interno: esperava 'class'");
    d->name = expectIdent("esperava o nome da classe depois de 'class'");

    if (match(":")) {
        d->baseName = expectIdent("esperava o nome da classe ou interface herdada");
        while (match(",")) {
            d->interfaces.push_back(expectIdent("esperava o nome da interface herdada"));
        }
    }

    expect("{", "esperava '{' para abrir a classe '" + d->name + "'");
    while (!atEnd() && !check("}")) {
        bool isSafe = false;
        if (check("@")) {
            std::string ann = parseAnnotation();
            if (ann != "safe")
                fail("anotacao '@" + ann + "' nao e suportada", "No momento a anotacao suportada e @safe.");
            isSafe = true;
        }

        bool isOverride = false;
        if (check("override")) { isOverride = true; advance(); }

        if (check("this") && peekAt(1).is("(")) {
            Token tt = advance();
            auto f = std::make_unique<FuncDecl>();
            f->ret.base = "void";
            f->name = "this";
            f->line = tt.line;
            f->col = tt.col;
            f->isMethod = true;
            f->isConstructor = true;
            f->isSafe = isSafe;
            expect("(", "esperava '(' depois de 'this'");
            if (!check(")")) {
                for (;;) {
                    Param p;
                    if (match("global")) p.byRef = true;
                    p.type = parseType();
                    p.name = expectIdent("esperava o nome deste parametro");
                    if (match("=")) p.def = parseExpression();
                    f->params.push_back(std::move(p));
                    if (match(",")) continue;
                    break;
                }
            }
            expect(")", "esperava ')' para fechar os parametros do construtor");
            if (check("{")) f->body = parseBlock();
            else fail("esperava '{' para abrir o corpo do construtor");
            d->methods.push_back(std::move(f));
            continue;
        }

        int line = cur().line, col = cur().col;
        Type t = parseType();
        std::string name = expectIdent("esperava o nome da propriedade ou metodo na classe '" + d->name + "'");

        if (check("(")) {
            auto f = std::unique_ptr<FuncDecl>(parseFunction(t, name, line, col));
            f->isMethod = true;
            f->isOverride = isOverride;
            f->isSafe = isSafe;
            d->methods.push_back(std::move(f));
        } else {
            if (isSafe) fail("@safe so pode ser usada antes de uma funcao ou metodo");
            if (isOverride) fail("'override' so pode ser usado em metodos");
            FieldDecl fd;
            fd.type = t;
            fd.name = name;
            fd.line = line;
            fd.col = col;
            if (match("=")) fd.init = parseExpression();
            expect(";", "esperava ';' depois da propriedade '" + name + "'");
            d->fields.push_back(std::move(fd));
        }
    }
    expect("}", "faltou fechar a classe '" + d->name + "' com '}'");
    return d;
}


// ---------------------------------------------------------------------------
// Comandos
// ---------------------------------------------------------------------------
StmtPtr Parser::parseBlock() {
    auto b = std::make_unique<Block>();
    b->line = cur().line;
    b->col = cur().col;
    expect("{", "esperava '{' para comecar um bloco");
    while (!atEnd() && !check("}")) b->stmts.push_back(parseStatement());
    expect("}", "faltou fechar este bloco com '}'");
    return b;
}

StmtPtr Parser::parseVarDecl() {
    auto v = std::make_unique<VarDecl>();
    v->line = cur().line;
    v->col = cur().col;
    v->type = parseType();
    v->name = expectIdent("esperava o nome da variavel depois do tipo");
    if (match("=")) v->init = parseExpression();
    expect(";", "esperava ';' depois da variavel '" + v->name + "'",
           "Toda declaracao de variavel termina com ';'.");
    return v;
}

StmtPtr Parser::parseIf() {
    auto s = std::make_unique<IfStmt>();
    s->line = cur().line;
    s->col = cur().col;
    match("if");
    expect("(", "esperava '(' depois de 'if'");
    s->cond = parseExpression();
    expect(")", "esperava ')' depois da condicao do 'if'");
    s->thenS = parseStatement();
    if (match("else")) s->elseS = parseStatement();
    return s;
}

StmtPtr Parser::parseWhile() {
    auto s = std::make_unique<WhileStmt>();
    s->line = cur().line;
    s->col = cur().col;
    match("while");
    expect("(", "esperava '(' depois de 'while'");
    s->cond = parseExpression();
    expect(")", "esperava ')' depois da condicao do 'while'");
    s->body = parseStatement();
    return s;
}

StmtPtr Parser::parseFor() {
    auto s = std::make_unique<ForStmt>();
    s->line = cur().line;
    s->col = cur().col;
    match("for");
    expect("(", "esperava '(' depois de 'for'");

    if (!match(";")) {
        if (looksLikeVarDecl()) {
            s->init = parseVarDecl(); // ja consome o ';'
        } else {
            auto es = std::make_unique<ExprStmt>();
            es->line = cur().line;
            es->col = cur().col;
            es->expr = parseExpression();
            expect(";", "esperava ';' depois da inicializacao do 'for'");
            s->init = std::move(es);
        }
    }

    if (!check(";")) s->cond = parseExpression();
    expect(";", "esperava ';' depois da condicao do 'for'");

    if (!check(")")) s->step = parseExpression();
    expect(")", "esperava ')' para fechar o 'for'");

    s->body = parseStatement();
    return s;
}

StmtPtr Parser::parseForeach() {
    auto s = std::make_unique<ForeachStmt>();
    s->line = cur().line;
    s->col = cur().col;
    match("foreach");
    expect("(", "esperava '(' depois de 'foreach'");

    if (match("global")) s->byRef = true;

    bool typed = isTypeKeyword(cur().text) ||
                 (cur().kind == TokKind::Identifier &&
                  peekAt(1).kind == TokKind::Identifier);
    if (typed) {
        s->type = parseType();
        s->hasType = true;
        s->name = expectIdent("esperava o nome da variavel do 'foreach'");
    } else {
        s->name = expectIdent("esperava o nome da variavel do 'foreach'");
    }

    expect(";", "esperava ';' entre a variavel e a colecao no 'foreach'");
    s->iterable = parseExpression();
    expect(")", "esperava ')' para fechar o 'foreach'");
    s->body = parseStatement();
    return s;
}

StmtPtr Parser::parseDoWhile() {
    auto s = std::make_unique<DoWhileStmt>();
    s->line = cur().line;
    s->col = cur().col;
    match("do");
    s->body = parseStatement();
    expect("while", "esperava 'while' depois do bloco do 'do'",
           "A forma correta e: do { ... } while (condicao);");
    expect("(", "esperava '(' depois de 'while'");
    s->cond = parseExpression();
    expect(")", "esperava ')' depois da condicao do 'do-while'");
    expect(";", "esperava ';' no final do 'do { ... } while (...)'");
    return s;
}

StmtPtr Parser::parseSwitch() {
    auto s = std::make_unique<SwitchStmt>();
    s->line = cur().line;
    s->col = cur().col;
    match("switch");
    expect("(", "esperava '(' depois de 'switch'");
    s->cond = parseExpression();
    expect(")", "esperava ')' depois da expressao do 'switch'");
    expect("{", "esperava '{' para abrir os casos do 'switch'");

    while (!atEnd() && !check("}")) {
        SwitchCase c;
        if (match("case")) {
            c.value = parseExpression();
            expect(":", "esperava ':' depois do valor do 'case'");
        } else if (match("default")) {
            expect(":", "esperava ':' depois de 'default'");
        } else {
            fail("dentro do 'switch' eu esperava 'case' ou 'default'");
        }
        while (!atEnd() && !check("case") && !check("default") &&
               !check("}"))
            c.stmts.push_back(parseStatement());
        s->cases.push_back(std::move(c));
    }

    expect("}", "faltou fechar o 'switch' com '}'");
    return s;
}

StmtPtr Parser::parseTry() {
    auto s = std::make_unique<TryCatchStmt>();
    s->line = cur().line;
    s->col = cur().col;
    match("try");
    s->tryBody = parseBlock();

    if (match("catch")) {
        expect("(", "esperava '(' depois de 'catch'");
        Type et = parseType();
        s->errorType = et.base;
        s->errorName =
            expectIdent("esperava o nome da variavel de erro no 'catch'");
        expect(")", "esperava ')' depois da variavel de erro do 'catch'");
        s->catchBody = parseBlock();
    }

    if (match("finally")) s->finallyBody = parseBlock();

    if (!s->catchBody && !s->finallyBody)
        fail("esperava 'catch' ou 'finally' depois do bloco do 'try'",
             "Use try { ... } catch (Exception e) { ... } ou "
             "try { ... } finally { ... }.");
    return s;
}

StmtPtr Parser::parseThrow() {
    auto s = std::make_unique<ThrowStmt>();
    s->line = cur().line;
    s->col = cur().col;
    match("throw");
    if (check(";"))
        fail("esperava uma excecao depois de 'throw'",
             "Exemplo: throw new Exception(\"falhou\");");
    s->value = parseExpression();
    expect(";", "esperava ';' depois da excecao do 'throw'");
    return s;
}

StmtPtr Parser::parseReturn() {
    auto s = std::make_unique<ReturnStmt>();
    s->line = cur().line;
    s->col = cur().col;
    match("return");
    if (!check(";")) s->value = parseExpression();
    expect(";", "esperava ';' depois do 'return'");
    return s;
}

StmtPtr Parser::parseStatement() {
    int sl = cur().line, sc = cur().col;

    if (check("{")) return parseBlock();
    if (match(";")) {
        auto e = std::make_unique<EmptyStmt>();
        e->line = sl;
        e->col = sc;
        return e;
    }
    if (check("if")) return parseIf();
    if (check("while")) return parseWhile();
    if (check("for")) return parseFor();
    if (check("foreach")) return parseForeach();
    if (check("do")) return parseDoWhile();
    if (check("switch")) return parseSwitch();
    if (check("try")) return parseTry();
    if (check("throw")) return parseThrow();
    if (check("delete")) {
        // "delete" tambem pode ser nome de metodo (ex.: smb.delete(...)).
        // Se a expressao apos delete for uma chamada, tratamos como expr stmt.
        int save = pos_;
        match("delete");
        ExprPtr target = parseExpression();
        if (dynamic_cast<const Call*>(target.get())) {
            expect(";", "esperava ';' depois da chamada");
            auto es = std::make_unique<ExprStmt>();
            es->line = sl;
            es->col = sc;
            es->expr = std::move(target);
            return es;
        }
        auto s = std::make_unique<DeleteStmt>();
        s->line = sl;
        s->col = sc;
        s->target = std::move(target);
        expect(";", "esperava ';' depois de 'delete'");
        (void)save;
        return s;
    }
    if (check("return")) return parseReturn();

    if (match("break")) {
        auto s = std::make_unique<BreakStmt>();
        s->line = sl;
        s->col = sc;
        expect(";", "esperava ';' depois de 'break'");
        return s;
    }
    if (match("continue")) {
        auto s = std::make_unique<ContinueStmt>();
        s->line = sl;
        s->col = sc;
        expect(";", "esperava ';' depois de 'continue'");
        return s;
    }
    // nops: instrucao que nao faz nada, util para preencher else vazios.
    if (match("nops")) {
        auto s = std::make_unique<NopsStmt>();
        s->line = sl;
        s->col = sc;
        expect(";", "esperava ';' depois de 'nops'");
        return s;
    }

    if (looksLikeVarDecl()) return parseVarDecl();

    auto es = std::make_unique<ExprStmt>();
    es->line = sl;
    es->col = sc;
    es->expr = parseExpression();
    expect(";", "esperava ';' no final desta instrucao",
           "Talvez tenha faltado um ';' no final da linha anterior.");
    return es;
}

// ---------------------------------------------------------------------------
// Expressoes (precedencia crescente)
// ---------------------------------------------------------------------------
static int binPrec(const std::string& op) {
    if (op == "||") return 1;
    if (op == "&&") return 2;
    if (op == "|") return 3;
    if (op == "^") return 4;
    if (op == "&") return 5;
    if (op == "==" || op == "!=") return 6;
    if (op == "<" || op == ">" || op == "<=" || op == ">=" || op == "in") return 7;
    if (op == "<<" || op == ">>") return 8;
    if (op == "+" || op == "-" || op == "~") return 9; // ~ concatena texto
    if (op == "*" || op == "/" || op == "%") return 10;
    return 0;
}

static bool isAssignOp(const std::string& op) {
    return op == "=" || op == "+=" || op == "-=" || op == "*=" ||
           op == "/=" || op == "%=" || op == "&=" || op == "|=" ||
           op == "^=" || op == "<<=" || op == ">>=";
}

ExprPtr Parser::parseExpression() { return parseAssignment(); }

ExprPtr Parser::parseAssignment() {
    ExprPtr left = parseTernary();
    if (cur().kind == TokKind::Punct && isAssignOp(cur().text)) {
        auto a = std::make_unique<Assign>();
        a->line = cur().line;
        a->col = cur().col;
        a->op = advance().text;
        a->lhs = std::move(left);
        a->rhs = parseAssignment(); // associativa a direita
        return a;
    }
    return left;
}

ExprPtr Parser::parseTernary() {
    ExprPtr cond = parseBinary(1);
    if (match("?")) {
        auto t = std::make_unique<Ternary>();
        t->line = cond->line;
        t->col = cond->col;
        t->cond = std::move(cond);
        t->a = parseExpression();
        expect(":", "esperava ':' na expressao condicional (cond ? a : b)");
        t->b = parseExpression();
        return t;
    }
    return cond;
}

ExprPtr Parser::parseBinary(int minPrec) {
    ExprPtr left = parseUnary();
    for (;;) {
        std::string opText = cur().text;
        bool isIn = (cur().kind == TokKind::Identifier && opText == "in");
        int prec = 0;
        if (cur().kind == TokKind::Punct) prec = binPrec(opText);
        else if (isIn) prec = binPrec("in");
        if (prec == 0 || prec < minPrec) break;
        std::string op = advance().text;
        ExprPtr right = parseBinary(prec + 1);
        auto b = std::make_unique<Binary>();
        b->line = left->line;
        b->col = left->col;
        b->op = std::move(op);
        b->lhs = std::move(left);
        b->rhs = std::move(right);
        left = std::move(b);
    }
    return left;
}

ExprPtr Parser::parseUnary() {
    if (cur().kind == TokKind::Punct &&
        (cur().text == "!" || cur().text == "-" || cur().text == "+" ||
         cur().text == "~" || cur().text == "++" || cur().text == "--" ||
         cur().text == "&" || cur().text == "*")) {
        auto u = std::make_unique<Unary>();
        u->line = cur().line;
        u->col = cur().col;
        u->op = advance().text;
        u->prefix = true;
        u->operand = parseUnary();
        return u;
    }
    return parsePostfix();
}

std::vector<ExprPtr> Parser::parseArguments() {
    std::vector<ExprPtr> args;
    expect("(", "erro interno: esperava '('");
    if (!check(")")) {
        for (;;) {
            args.push_back(parseExpression());
            if (match(",")) continue;
            break;
        }
    }
    expect(")", "esperava ')' para fechar os argumentos da chamada");
    return args;
}

ExprPtr Parser::parsePostfix() {
    ExprPtr e = parsePrimary();
    for (;;) {
        if (check("(")) {
            auto c = std::make_unique<Call>();
            c->line = e->line;
            c->col = e->col;
            c->callee = std::move(e);
            c->args = parseArguments();
            e = std::move(c);
        } else if (match("[")) {
            auto ix = std::make_unique<Index>();
            ix->line = e->line;
            ix->col = e->col;
            ix->base = std::move(e);
            ix->index = parseExpression();
            expect("]", "esperava ']' para fechar o indice");
            e = std::move(ix);
        } else if (check(":::")) {
            auto fc = std::make_unique<ForeignCall>();
            fc->line = e->line;
            fc->col = e->col;
            fc->base = std::move(e);
            advance(); // :::
            fc->name = expectIdent("esperava o nome do metodo depois de ':::'");
            fc->args = parseArguments();
            e = std::move(fc);
        } else if (match(".")) {
            auto m = std::make_unique<Member>();
            m->line = e->line;
            m->col = e->col;
            m->base = std::move(e);
            m->name = expectIdent("esperava o nome do membro depois do '.'");
            if (m->name == "to" && check("!") && peekAt(1).kind == TokKind::Identifier &&
                peekAt(1).text == "string") {
                advance(); // !
                advance(); // string
                m->name = "to!string";
            }
            e = std::move(m);
        } else if (check("++") || check("--")) {
            auto u = std::make_unique<Unary>();
            u->line = e->line;
            u->col = e->col;
            u->op = advance().text;
            u->prefix = false;
            u->operand = std::move(e);
            e = std::move(u);
        } else {
            break;
        }
    }
    return e;
}

ExprPtr Parser::parsePrimary() {
    Token t = cur();

    if (t.kind == TokKind::IntLit) {
        advance();
        auto e = std::make_unique<IntLit>(t.text);
        e->line = t.line;
        e->col = t.col;
        return e;
    }
    if (t.kind == TokKind::FloatLit) {
        advance();
        auto e = std::make_unique<FloatLit>(t.text);
        e->line = t.line;
        e->col = t.col;
        return e;
    }
    if (t.kind == TokKind::StringLit) {
        advance();
        return buildStringLit(t);
    }
    if (t.kind == TokKind::CharLit) {
        advance();
        if (check(".") && peekAt(1).kind == TokKind::CharLit) {
            std::string key = "'" + t.text + "'";
            while (check(".") && peekAt(1).kind == TokKind::CharLit) {
                advance();
                Token seg = advance();
                key += ".'" + seg.text + "'";
            }
            auto e = std::make_unique<StringLit>();
            e->line = t.line;
            e->col = t.col;
            StringLit::Part p;
            p.text = std::move(key);
            e->parts.push_back(std::move(p));
            return e;
        }
        auto e = std::make_unique<CharLit>(t.text);
        e->line = t.line;
        e->col = t.col;
        return e;
    }

    if (t.kind == TokKind::Identifier) {
        advance();
        const std::string& s = t.text;
        if (s == "true" || s == "false") {
            auto e = std::make_unique<BoolLit>(s == "true");
            e->line = t.line;
            e->col = t.col;
            return e;
        }
        if (s == "all") {
            auto e = std::make_unique<Ident>("__quantic_all__");
            e->line = t.line;
            e->col = t.col;
            return e;
        }
        if (s == "null") {
            auto e = std::make_unique<NullLit>();
            e->line = t.line;
            e->col = t.col;
            return e;
        }
        if (s == "new") {
            auto e = std::make_unique<NewExpr>();
            e->line = t.line;
            e->col = t.col;
            e->typeName = expectIdent("esperava o nome da classe depois de 'new'");
            while (match(".")) {
                e->typeName += ".";
                e->typeName += expectIdent("esperava um nome depois do '.'");
            }
            e->args = parseArguments();
            return e;
        }
        if (s == "this") {
            auto e = std::make_unique<Ident>("this");
            e->line = t.line; e->col = t.col;
            return e;
        }
        if (s == "super") {
            auto e = std::make_unique<SuperExpr>();
            e->line = t.line; e->col = t.col;
            return e;
        }
        if (s == "__time__" || s == "__os__" || s == "__cpu__" ||
            s == "__file__" || s == "__line__" || s == "__me__") {
            Builtin::Kind k = Builtin::Time;
            if (s == "__os__") k = Builtin::Os;
            else if (s == "__cpu__") k = Builtin::Cpu;
            else if (s == "__file__") k = Builtin::File;
            else if (s == "__line__") k = Builtin::Line;
            else if (s == "__me__") k = Builtin::Me;
            auto e = std::make_unique<Builtin>(k);
            e->line = t.line;
            e->col = t.col;
            return e;
        }
        auto e = std::make_unique<Ident>(s);
        e->line = t.line;
        e->col = t.col;
        return e;
    }

    if (match("(")) {
        ExprPtr e = parseExpression();
        expect(")", "esperava ')' para fechar esta expressao");
        return e;
    }

    // Literal de vetor [1,2] ou array associativo ["a": 1, "b": 2]
    if (match("[")) {
        if (check("]")) {
            advance();
            auto a = std::make_unique<ArrayLit>();
            a->line = t.line;
            a->col = t.col;
            return a;
        }
        ExprPtr first = parseExpression();
        if (match(":")) {
            auto aa = std::make_unique<AssocArrayLit>();
            aa->line = t.line;
            aa->col = t.col;
            aa->elems.push_back({std::move(first), parseExpression()});
            while (match(",")) {
                if (check("]")) break;
                ExprPtr k = parseExpression();
                expect(":", "esperava ':' entre a chave e o valor do array associativo");
                aa->elems.push_back({std::move(k), parseExpression()});
            }
            expect("]", "esperava ']' para fechar o array associativo");
            return aa;
        }
        auto a = std::make_unique<ArrayLit>();
        a->line = t.line;
        a->col = t.col;
        a->elems.push_back(std::move(first));
        while (match(",")) {
            if (check("]")) break;
            a->elems.push_back(parseExpression());
        }
        expect("]", "esperava ']' para fechar o vetor");
        return a;
    }

    fail("eu esperava um valor ou uma expressao aqui",
         "Por exemplo: um numero, um texto entre \"aspas\", um nome de "
         "variavel ou uma chamada de funcao.");
}

// ---------------------------------------------------------------------------
// Literais de texto e interpolacao {$variavel}
// ---------------------------------------------------------------------------
ExprPtr Parser::parseEmbeddedExpr(const std::string& source, int line, int col) {
    try {
        Lexer lx(source, filename_);
        Parser p(lx.tokenize(), filename_);
        ExprPtr e = p.parseExpression();
        if (!p.atEnd())
            throw DjError("sobrou texto que nao entendi", line, col);
        return e;
    } catch (const DjError& e) {
        throw DjError(std::string("nao consegui entender o que esta dentro de "
                                  "{$...}: ") +
                          e.what(),
                      line, col,
                      "Dentro de {$...} use o nome de uma variavel, por "
                      "exemplo: {$idade}");
    }
}

ExprPtr Parser::buildStringLit(const Token& tok) {
    auto str = std::make_unique<StringLit>();
    str->line = tok.line;
    str->col = tok.col;

    const std::string& raw = tok.text;
    std::string lit;

    auto flush = [&]() {
        if (lit.empty()) return;
        StringLit::Part p;
        p.isExpr = false;
        p.text = lit;
        str->parts.push_back(std::move(p));
        lit.clear();
    };

    size_t i = 0;
    while (i < raw.size()) {
        char c = raw[i];

        if (c == '\\') {
            if (i + 1 >= raw.size()) {
                lit += '\\';
                ++i;
                continue;
            }
            char n = raw[i + 1];
            // \{ evita a interpolacao: \{$foo} imprime {$foo} literalmente.
            if (n == '{') {
                lit += '{';
                i += 2;
                continue;
            }
            // Escape hexadecimal: \x41 -> 'A'
            if (n == 'x' || n == 'X') {
                size_t k = i + 2;
                int val = 0, digits = 0;
                while (k < raw.size() && digits < 2 &&
                       std::isxdigit(static_cast<unsigned char>(raw[k]))) {
                    char h = raw[k];
                    int d = (h >= '0' && h <= '9')
                                ? h - '0'
                                : (std::tolower(static_cast<unsigned char>(h)) -
                                   'a' + 10);
                    val = val * 16 + d;
                    ++k;
                    ++digits;
                }
                if (digits == 0) {
                    lit += 'x';
                    i += 2;
                    continue;
                }
                lit += static_cast<char>(val);
                i = k;
                continue;
            }
            // Escape octal: \101 -> 'A'
            if (n >= '0' && n <= '7') {
                size_t k = i + 1;
                int val = 0, digits = 0;
                while (k < raw.size() && digits < 3 && raw[k] >= '0' &&
                       raw[k] <= '7') {
                    val = val * 8 + (raw[k] - '0');
                    ++k;
                    ++digits;
                }
                lit += static_cast<char>(val);
                i = k;
                continue;
            }
            switch (n) {
            case 'n': lit += '\n'; break;
            case 't': lit += '\t'; break;
            case 'r': lit += '\r'; break;
            case '0': lit += '\0'; break;
            case '\\': lit += '\\'; break;
            case '"': lit += '"'; break;
            case '\'': lit += '\''; break;
            default: lit += n; break;
            }
            i += 2;
            continue;
        }

        // Inicio de interpolacao: {$ ... }
        if (c == '{' && i + 1 < raw.size() && raw[i + 1] == '$') {
            size_t j = raw.find('}', i + 2);
            if (j == std::string::npos)
                fail("faltou fechar a interpolacao com '}'", 
                     "Escreva assim: \"ola {$nome}\"");
            std::string inner = raw.substr(i + 2, j - (i + 2));
            if (trim(inner).empty())
                fail("a interpolacao {$} esta vazia",
                     "Coloque o nome de uma variavel: {$idade}");
            ExprPtr e = parseEmbeddedExpr(inner, tok.line, tok.col);
            flush();
            StringLit::Part p;
            p.isExpr = true;
            p.expr = std::move(e);
            str->parts.push_back(std::move(p));
            i = j + 1;
            continue;
        }

        lit += c;
        ++i;
    }
    flush();

    // Texto vazio: garante que exista ao menos uma parte.
    if (str->parts.empty()) {
        StringLit::Part p;
        p.isExpr = false;
        p.text = "";
        str->parts.push_back(std::move(p));
    }
    return str;
}

} // namespace djavi
