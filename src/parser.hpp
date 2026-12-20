// ============================================================================
//  Djavi - analisador sintatico (parser)
//  Autor: JavaNunes Rosenberg <javanunes@gmail.com> - 05/12/2026 - GPLv2
//
//  Le a lista de tokens e monta a AST. Tambem entende a interpolacao de
//  textos "{$variavel}" e os comandos internos __time__, __os__, __cpu__,
//  __file__, __line__ e __me__.
// ============================================================================
#ifndef DJAVI_PARSER_HPP
#define DJAVI_PARSER_HPP

#include "ast.hpp"
#include "lexer.hpp"

namespace djavi {

class Parser {
public:
    Parser(std::vector<Token> tokens, std::string filename);

    // Ponto de entrada: devolve o programa completo (grupo + declaracoes).
    Program parseProgram();

    // Usado internamente tambem para expressoes embutidas em "{$...}".
    ExprPtr parseExpression();

private:
    std::vector<Token> toks_;
    std::string filename_;
    size_t pos_ = 0;

    // --- acesso ao fluxo de tokens -------------------------------------------
    const Token& cur() const;
    const Token& peekAt(size_t off) const;
    const Token& advance();
    bool atEnd() const;
    bool check(const char* text) const;
    bool match(const char* text);
    void expect(const char* text, const std::string& friendlyMsg,
                const std::string& hint = "");
    std::string expectIdent(const std::string& friendlyMsg);
    std::string parseAnnotation();
    [[noreturn]] void fail(const std::string& msg,
                           const std::string& hint = "") const;

    // --- tipos e declaracoes -------------------------------------------------
    static bool isTypeKeyword(const std::string& s);
    Type parseType();
    Type parseAliasType();
    std::string parseQualifiedName();
    bool looksLikeVarDecl() const;

    Program parseProgramBody(bool insideGroup);
    DeclPtr parseTopDecl();
    DeclPtr parseImport();
    DeclPtr parseAlias();
    DeclPtr parseGroup();
    DeclPtr parseClass();
    DeclPtr parseInterface();
    FuncDecl* parseFunction(Type ret, const std::string& name, int line, int col);
    std::unique_ptr<FuncDecl> parseMethod(const std::string& className, bool isInterface);
    DeclPtr parseGlobalVar(Type type, const std::string& name, int line, int col);

    // --- comandos ------------------------------------------------------------
    StmtPtr parseStatement();
    StmtPtr parseBlock();
    StmtPtr parseVarDecl();
    StmtPtr parseIf();
    StmtPtr parseWhile();
    StmtPtr parseFor();
    StmtPtr parseForeach();
    StmtPtr parseDoWhile();
    StmtPtr parseSwitch();
    StmtPtr parseTry();
    StmtPtr parseThrow();
    StmtPtr parseReturn();

    // --- expressoes ----------------------------------------------------------
    ExprPtr parseAssignment();
    ExprPtr parseTernary();
    ExprPtr parseBinary(int minPrec);
    ExprPtr parseUnary();
    ExprPtr parsePostfix();
    ExprPtr parsePrimary();
    std::vector<ExprPtr> parseArguments();
    std::unique_ptr<FuncDecl> parseConstructorDecl(const std::string& className);

    // --- literais e interpolacao --------------------------------------------
    ExprPtr buildStringLit(const Token& tok);
    ExprPtr parseEmbeddedExpr(const std::string& source, int line, int col);
};

} // namespace djavi

#endif // DJAVI_PARSER_HPP
