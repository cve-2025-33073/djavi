// ============================================================================
//  Djavi - implementacao do analisador lexico
//  Autor: JavaNunes Rosenberg <javanunes@gmail.com> - 05/12/2026 - GPLv2
// ============================================================================
#include "lexer.hpp"
#include <cctype>

namespace djavi {

Lexer::Lexer(std::string source, std::string filename)
    : src_(std::move(source)), filename_(std::move(filename)) {}

char Lexer::peek(size_t ahead) const {
    if (pos_ + ahead >= src_.size()) return '\0';
    return src_[pos_ + ahead];
}

char Lexer::get() {
    if (eof()) return '\0';
    char c = src_[pos_++];
    if (c == '\n') {
        ++line_;
        col_ = 1;
    } else {
        ++col_;
    }
    return c;
}

Token Lexer::make(TokKind kind, std::string text, int line, int col) const {
    Token t;
    t.kind = kind;
    t.text = std::move(text);
    t.line = line;
    t.col = col;
    return t;
}

void Lexer::fail(const std::string& msg, int line, int col) const {
    throw DjError(msg, line, col);
}

// Pula espacos em branco e os tres estilos de comentario suportados.
void Lexer::skipWhitespaceAndComments() {
    for (;;) {
        char c = peek();
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            get();
            continue;
        }
        // Comentario de uma linha: // ...
        if (c == '/' && peek(1) == '/') {
            get();
            get();
            while (!eof() && peek() != '\n') get();
            continue;
        }
        // Comentario de bloco tradicional: /* ... */
        if (c == '/' && peek(1) == '*') {
            int sl = line_, sc = col_;
            get();
            get();
            while (!eof() && !(peek() == '*' && peek(1) == '/')) get();
            if (eof()) fail("comentario /* aberto e nunca fechado", sl, sc);
            get();
            get();
            continue;
        }
        // Comentario aninhado no estilo D: /+ ... +/
        if (c == '/' && peek(1) == '+') {
            int sl = line_, sc = col_;
            get();
            get();
            int depth = 1;
            while (!eof() && depth > 0) {
                if (peek() == '/' && peek(1) == '+') {
                    get(); get(); ++depth;
                } else if (peek() == '+' && peek(1) == '/') {
                    get(); get(); --depth;
                } else {
                    get();
                }
            }
            if (depth > 0) fail("comentario /+ aberto e nunca fechado", sl, sc);
            continue;
        }
        break;
    }
}

Token Lexer::next() {
    skipWhitespaceAndComments();
    if (eof()) return make(TokKind::End, "", line_, col_);

    int sl = line_, sc = col_;
    char c = peek();

    // --- Identificadores e palavras reservadas ---------------------------------
    if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
        std::string id;
        while (!eof()) {
            char d = peek();
            if (std::isalnum(static_cast<unsigned char>(d)) || d == '_') {
                id += d;
                get();
            } else {
                break;
            }
        }
        return make(TokKind::Identifier, id, sl, sc);
    }

    // --- Numeros ---------------------------------------------------------------
    if (std::isdigit(static_cast<unsigned char>(c))) {
        std::string n;
        bool isFloat = false;

        auto isHex = [](char x) {
            return std::isxdigit(static_cast<unsigned char>(x)) != 0;
        };
        auto isBin = [](char x) { return x == '0' || x == '1'; };

        if (c == '0' && (peek(1) == 'x' || peek(1) == 'X')) {
            n += get(); // 0
            n += get(); // x
            while (!eof() && (isHex(peek()) || peek() == '_')) n += get();
        } else if (c == '0' && (peek(1) == 'b' || peek(1) == 'B')) {
            n += get();
            n += get();
            while (!eof() && (isBin(peek()) || peek() == '_')) n += get();
        } else if (c == '0' && (peek(1) == 'o' || peek(1) == 'O')) {
            n += get();
            n += get();
            while (!eof() && ((peek() >= '0' && peek() <= '7') || peek() == '_'))
                n += get();
        } else {
            while (!eof() && (std::isdigit(static_cast<unsigned char>(peek())) ||
                              peek() == '_'))
                n += get();
            if (peek() == '.' && std::isdigit(static_cast<unsigned char>(peek(1)))) {
                isFloat = true;
                n += get(); // .
                while (!eof() && (std::isdigit(static_cast<unsigned char>(peek())) ||
                                  peek() == '_'))
                    n += get();
            }
            if (peek() == 'e' || peek() == 'E') {
                isFloat = true;
                n += get();
                if (peek() == '+' || peek() == '-') n += get();
                while (!eof() && (std::isdigit(static_cast<unsigned char>(peek())) ||
                                  peek() == '_'))
                    n += get();
            }
        }

        // Sufixos numericos do estilo D/C++: f, L, u, U, etc.
        while (!eof()) {
            char s = peek();
            if (s == 'f' || s == 'F' || s == 'l' || s == 'L' || s == 'u' ||
                s == 'U') {
                if (s == 'f' || s == 'F') isFloat = true;
                n += get();
            } else {
                break;
            }
        }

        return make(isFloat ? TokKind::FloatLit : TokKind::IntLit, n, sl, sc);
    }

    // --- Texto entre aspas duplas ---------------------------------------------
    if (c == '"') {
        get(); // abre
        std::string raw;
        for (;;) {
            if (eof())
                fail("texto aberto com \" e nunca fechado", sl, sc);
            char d = peek();
            if (d == '"') {
                get();
                break;
            }
            if (d == '\n')
                fail("texto aberto com \" e nunca fechado nesta linha", sl, sc);
            if (d == '\\') {
                raw += get(); // guarda a barra invertida
                if (eof())
                    fail("texto aberto com \" e nunca fechado", sl, sc);
                raw += get(); // guarda o caractere escapado
                continue;
            }
            raw += get();
        }
        return make(TokKind::StringLit, raw, sl, sc);
    }

    // --- Caractere entre aspas simples ----------------------------------------
    if (c == '\'') {
        get();
        std::string raw;
        for (;;) {
            if (eof())
                fail("caractere aberto com ' e nunca fechado", sl, sc);
            char d = peek();
            if (d == '\'') {
                get();
                break;
            }
            if (d == '\n')
                fail("caractere aberto com ' e nunca fechado nesta linha", sl, sc);
            if (d == '\\') {
                raw += get();
                if (eof())
                    fail("caractere aberto com ' e nunca fechado", sl, sc);
                raw += get();
                continue;
            }
            raw += get();
        }
        if (raw.empty())
            fail("caractere vazio: escreva algo entre ' '", sl, sc);
        return make(TokKind::CharLit, raw, sl, sc);
    }

    // --- Operadores e pontuacao ----------------------------------------------
    // Testamos primeiro os operadores maiores (3, depois 2, depois 1 caractere).
    static const char* three[] = {"<<=", ">>=", "...", ":::", nullptr};
    for (int i = 0; three[i]; ++i) {
        if (src_.compare(pos_, 3, three[i]) == 0) {
            std::string op = three[i];
            get(); get(); get();
            return make(TokKind::Punct, op, sl, sc);
        }
    }
    static const char* two[] = {
        "==", "!=", "<=", ">=", "&&", "||", "<<", ">>", "++", "--",
        "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "~=", "::", nullptr};
    for (int i = 0; two[i]; ++i) {
        if (src_.compare(pos_, 2, two[i]) == 0) {
            std::string op = two[i];
            get(); get();
            return make(TokKind::Punct, op, sl, sc);
        }
    }

    static const std::string single = "+-*/%=<>!&|^~(){}[];,.:?";
    if (single.find(c) != std::string::npos) {
        std::string op(1, get());
        return make(TokKind::Punct, op, sl, sc);
    }

    fail(std::string("caractere desconhecido '") + c + "'", sl, sc);
}

std::vector<Token> Lexer::tokenize() {
    std::vector<Token> out;
    for (;;) {
        Token t = next();
        bool end = t.is(TokKind::End);
        out.push_back(std::move(t));
        if (end) break;
    }
    return out;
}

} // namespace djavi
