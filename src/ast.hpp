// ============================================================================
//  Djavi - Arvore Sintatica Abstrata (AST)
//  Autor: JavaNunes Rosenberg <javanunes@gmail.com> - 05/12/2026 - GPLv2
//
//  Cada classe representa um pedaco do programa Djavi. O parser monta esta
//  arvore e o gerador de bytecode a percorre para produzir o programa.
// ============================================================================
#ifndef DJAVI_AST_HPP
#define DJAVI_AST_HPP

#include "common.hpp"
#include <memory>
#include <vector>

namespace djavi {

// ---------------------------------------------------------------------------
// Tipo da linguagem. Exemplos: int, string, double, int[] (vetor de int),
// int[][] (matriz), auto (tipo deduzido), string[string] (array associativo).
// ---------------------------------------------------------------------------
struct Type {
    std::string base;   // nome base do tipo ("int", "string", ...)
    int arrayDepth = 0; // quantidade de "[]" depois do tipo
    int pointerDepth = 0; // quantidade de '*' depois do tipo
    bool isAuto = false;
    // Array associativo: valor=base(+arrayDepth/pointerDepth), indice=assocKey.
    // Ex: string[string] => base="string", assocKey.base="string".
    std::shared_ptr<Type> assocKey;

    bool empty() const { return base.empty(); }
    bool isAssoc() const { return assocKey != nullptr; }
};

// ---------------------------------------------------------------------------
// Expressoes
// ---------------------------------------------------------------------------
struct Expr {
    int line = 1;
    int col = 1;
    virtual ~Expr() = default;
};
using ExprPtr = std::unique_ptr<Expr>;

struct IntLit : Expr {
    std::string text;
    explicit IntLit(std::string t) : text(std::move(t)) {}
};

struct FloatLit : Expr {
    std::string text;
    explicit FloatLit(std::string t) : text(std::move(t)) {}
};

struct CharLit : Expr {
    std::string raw; // conteudo bruto entre ' ' (com escapes preservados)
    explicit CharLit(std::string r) : raw(std::move(r)) {}
};

// Literal de texto. Pode conter interpolacao: "ola {$nome}".
// `parts` guarda trechos literais e trechos de expressao, ja decodificados.
struct StringLit : Expr {
    struct Part {
        bool isExpr = false;
        std::string text; // usado quando isExpr == false
        ExprPtr expr;     // usado quando isExpr == true
    };
    std::vector<Part> parts;
};

struct BoolLit : Expr {
    bool value = false;
    explicit BoolLit(bool v) : value(v) {}
};

struct NullLit : Expr {};

struct NewExpr : Expr {
    std::string typeName;
    std::vector<ExprPtr> args;
};

struct SuperExpr : Expr {}; // super (para super(...) ou super.metodo)

struct Ident : Expr {
    std::string name;
    explicit Ident(std::string n) : name(std::move(n)) {}
};

// Comandos internos que viram valores: __time__, __os__, __cpu__, __file__,
// __line__, __me__.
struct Builtin : Expr {
    enum Kind { Time, Os, Cpu, File, Line, Me };
    Kind kind;
    explicit Builtin(Kind k) : kind(k) {}
};

// Operador unario (prefixo ou posfixo): -x, !x, ++x, x++.
struct Unary : Expr {
    std::string op;
    ExprPtr operand;
    bool prefix = true;
};

// Operador binario: a + b, a == b, a ~ b (concatenacao de texto).
struct Binary : Expr {
    std::string op;
    ExprPtr lhs, rhs;
};

// Atribuicao: a = b, a += b.
struct Assign : Expr {
    std::string op;
    ExprPtr lhs, rhs;
};

struct Call : Expr {
    ExprPtr callee;
    std::vector<ExprPtr> args;
};

struct Index : Expr {
    ExprPtr base;
    ExprPtr index;
};

struct Member : Expr {
    ExprPtr base;
    std::string name;
};

struct ForeignCall : Expr {
    ExprPtr base;
    std::string name;
    std::vector<ExprPtr> args;
};

struct Ternary : Expr {
    ExprPtr cond, a, b;
};

// Literal de vetor: [1, 2, 3]. O bytecode monta o vetor em tempo de execucao.
struct ArrayLit : Expr {
    std::vector<ExprPtr> elems;
};

// Literal de array associativo: ["chave": valor, ...]
struct AssocArrayLit : Expr {
    std::vector<std::pair<ExprPtr, ExprPtr>> elems;
};

// ---------------------------------------------------------------------------
// Comandos
// ---------------------------------------------------------------------------
struct Stmt {
    int line = 1;
    int col = 1;
    virtual ~Stmt() = default;
};
using StmtPtr = std::unique_ptr<Stmt>;

struct Block : Stmt {
    std::vector<StmtPtr> stmts;
};

struct VarDecl : Stmt {
    Type type;
    std::string name;
    ExprPtr init;
};

struct ExprStmt : Stmt {
    ExprPtr expr;
};

struct IfStmt : Stmt {
    ExprPtr cond;
    StmtPtr thenS;
    StmtPtr elseS; // pode ser nulo
};

struct WhileStmt : Stmt {
    ExprPtr cond;
    StmtPtr body;
};

struct ForStmt : Stmt {
    StmtPtr init; // VarDecl, ExprStmt ou nulo
    ExprPtr cond; // pode ser nulo
    ExprPtr step; // pode ser nulo
    StmtPtr body;
};

struct DoWhileStmt : Stmt {
    StmtPtr body;
    ExprPtr cond;
};

// Um "case" (ou "default", quando value == nullptr) dentro de um switch.
struct SwitchCase {
    ExprPtr value;
    std::vector<StmtPtr> stmts;
};

struct SwitchStmt : Stmt {
    ExprPtr cond;
    std::vector<SwitchCase> cases;
};

// foreach (global? tipo? nome; colecao) comando
struct ForeachStmt : Stmt {
    bool byRef = false;
    bool hasType = false;
    Type type;
    std::string name;
    ExprPtr iterable;
    StmtPtr body;
};

struct ReturnStmt : Stmt {
    ExprPtr value; // pode ser nulo (return;)
};

struct TryCatchStmt : Stmt {
    std::string errorType;
    std::string errorName;
    StmtPtr tryBody;
    StmtPtr catchBody;   // pode ser nulo quando so existe "finally"
    StmtPtr finallyBody; // pode ser nulo
};

struct ThrowStmt : Stmt {
    ExprPtr value;
};

struct DeleteStmt : Stmt {
    ExprPtr target;
};

struct BreakStmt : Stmt {};
struct ContinueStmt : Stmt {};
struct NopsStmt : Stmt {};   // "nops": nao faz nada de proposito
struct EmptyStmt : Stmt {};  // um simples ';'

// ---------------------------------------------------------------------------
// Declaracoes de nivel superior
// ---------------------------------------------------------------------------
struct Param {
    Type type;
    std::string name;
    bool byRef = false; // palavra reservada "global" -> passagem por referencia
    ExprPtr def;        // valor padrao opcional
};

struct Decl {
    int line = 1;
    int col = 1;
    virtual ~Decl() = default;
};
using DeclPtr = std::unique_ptr<Decl>;

struct FuncDecl : Decl {
    Type ret;
    std::string name;
    std::vector<Param> params;
    StmtPtr body;      // nulo se for apenas prototipo
    bool prototype = false;
    bool isMethod = false;
    bool isConstructor = false;
    bool isOverride = false;
    bool isSafe = false;
};

struct GlobalVarDecl : Decl {
    Type type;
    std::string name;
    ExprPtr init;
};

// import a.b.C;       (estilo Java)
// import a.b.*;       (estilo Java, importa o pacote)
// import io = a.b;    (alias, compativel com D)
// import a.b : x, y;  (import seletivo, compativel com D)
struct ImportDecl : Decl {
    std::string path;
    std::string alias;
    bool wildcard = false;
    std::vector<std::string> symbols;
    // Preenchido pelo carregador de modulos quando o import aponta para um
    // ou mais arquivos .dj encontrados. Fica vazio para modulos embutidos
    // (std.*) e imports opcionais que nao correspondem a um arquivo local.
    std::vector<std::string> resolvedModules;
};

// alias Nome = Tipo;  -> cria outro nome para um tipo (estilo typedef do C/D).
// A forma Typedef!(Tipo, valorPadrao, "nome") tambem e aceita; os metadados
// opcionais do Typedef sao ignorados, mas o tipo-base e preservado.
struct AliasDecl : Decl {
    std::string name;
    Type type;
};

// group nome { ... }  -> vira um prefixo de nomes no bytecode.
struct GroupDecl : Decl {
    std::string name;
    std::vector<DeclPtr> decls;
};

struct FieldDecl : Decl {
    Type type;
    std::string name;
    ExprPtr init;
};

struct MethodDecl : Decl {
    FuncDecl func;
    bool isOverride = false;
    bool isConstructor = false;
};

struct ClassDecl : Decl {
    std::string name;
    std::string baseName;              // vazio se nao herda classe
    std::vector<std::string> interfaces;
    std::vector<FieldDecl> fields;
    std::vector<std::unique_ptr<FuncDecl>> methods; // inclui construtores
};

struct InterfaceDecl : Decl {
    std::string name;
    std::vector<std::unique_ptr<FuncDecl>> methods; // sem corpo
};

struct Program {
    std::string moduleName; // vindo de "group nome;"
    std::vector<DeclPtr> decls;
};

} // namespace djavi

#endif // DJAVI_AST_HPP
