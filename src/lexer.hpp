// ============================================================================
//  Djavi - analisador lexico (lexer)
//  Autor: JavaNunes Rosenberg <javanunes@gmail.com> - 05/12/2026 - GPLv2
//
//  Transforma o texto do arquivo .dj em uma lista de tokens.
//  Reconhece comentarios no estilo C/C++/D:
//     // comentario de uma linha
//     /* comentario de varias linhas */
//     /+ comentario aninhado (estilo D) +/
//  Reconhece tambem literais de texto com escapes, numeros e operadores.
// ============================================================================
#ifndef DJAVI_LEXER_HPP
#define DJAVI_LEXER_HPP

#include "common.hpp"

namespace djavi {

class Lexer {
public:
    // `source` e o conteudo do arquivo .dj; `filename` aparece em erros.
    Lexer(std::string source, std::string filename);

    // Produce o proximo token. Ao final retorna TokKind::End.
    Token next();

    // Tokeniza tudo de uma vez (mais simples para o parser).
    std::vector<Token> tokenize();

    const std::string& filename() const { return filename_; }

private:
    std::string src_;
    std::string filename_;
    size_t pos_ = 0;
    int line_ = 1;
    int col_ = 1;

    char peek(size_t ahead = 0) const;
    char get();
    bool eof() const { return pos_ >= src_.size(); }

    void skipWhitespaceAndComments();
    [[noreturn]] void fail(const std::string& msg, int line, int col) const;

    Token make(TokKind kind, std::string text, int line, int col) const;
};

} // namespace djavi

#endif // DJAVI_LEXER_HPP
