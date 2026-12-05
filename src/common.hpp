// ============================================================================
//  Djavi - a linguagem e o compilador
// ----------------------------------------------------------------------------
//  Autor:   JavaNunes Rosenberg <javanunes@gmail.com>
//  Data:    05/12/2026
//  Licenca: GNU General Public License v2 (GPLv2)
//
//  Este arquivo guarda definicoes comuns usadas por todas as fases do
//  compilador: tratamento de erros amigavel, tokens e utilidades de texto.
//
//  Sobre o nome "Djavi":
//    * O "D" homenageia a linguagem D.
//    * "javi" e uma alusao ao Java, pois a sintaxe do D lembra Java.
//    * Juntos, "D" + "Javi" soam como o frances "Deja vu": a sensacao de
//      ja ter visto algo parecido antes. Quem usa Djavi sente que ja viu
//      Java e C++ melhorados e mais simples.
//
//  Filosofia do projeto:
//    * O compilador Djavi NUNCA usa libphobos nem libdruntime.
//    * Todo programa gerado usa apenas bibliotecas que ja existem ha anos
//      em qualquer sistema Unix/Windows: libc, libstdc++, libgcc.
//    * Mensagens de erro devem ser simples, claras e acolhedoras,
//      compreensiveis por criancas e por quem esta comecando a programar.
// ============================================================================
#ifndef DJAVI_COMMON_HPP
#define DJAVI_COMMON_HPP

#include <string>
#include <vector>
#include <sstream>
#include <stdexcept>

namespace djavi {

// ---------------------------------------------------------------------------
// DjError: erro do compilador com localizacao (linha e coluna).
// Quando lancado, o programa principal mostra uma mensagem amigavel em
// portugues, dizendo exatamente onde o problema aconteceu.
// ---------------------------------------------------------------------------
struct DjError : public std::runtime_error {
    int line;      // linha do arquivo .dj (1 = primeira linha)
    int col;       // coluna do arquivo .dj (1 = primeiro caractere)
    std::string hint; // dica opcional para ajudar o programador

    DjError(const std::string& msg, int line_, int col_,
            const std::string& hint_ = "")
        : std::runtime_error(msg), line(line_), col(col_), hint(hint_) {}
};

// ---------------------------------------------------------------------------
// Tipos de token reconhecidos pelo analisador lexico (lexer).
// ---------------------------------------------------------------------------
enum class TokKind {
    End,        // fim do arquivo
    Identifier, // nomes: variaveis, funcoes, tipos, palavras reservadas
    IntLit,     // numero inteiro: 10, 0xFF, 0b1010, 1_000
    FloatLit,   // numero real: 3.14, 1.0e-9
    StringLit,  // texto entre aspas duplas: "ola"
    CharLit,    // caractere entre aspas simples: 'a'
    Punct       // operadores e pontuacao: + - * / ( ) { } ; , etc.
};

// ---------------------------------------------------------------------------
// Token: menor unidade significativa do codigo fonte.
// `text` guarda o texto bruto; `line`/`col` localizam o token.
// ---------------------------------------------------------------------------
struct Token {
    TokKind kind = TokKind::End;
    std::string text;
    int line = 1;
    int col = 1;

    bool is(TokKind k) const { return kind == k; }
    bool is(const char* s) const { return text == s; }
};

// ---------------------------------------------------------------------------
// Utilitarios de texto usados em varios lugares.
// ---------------------------------------------------------------------------
inline std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

inline std::string toLower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

// Converte um numero inteiro para texto (usado em mensagens).
inline std::string num(int n) {
    std::ostringstream os;
    os << n;
    return os.str();
}

} // namespace djavi

#endif // DJAVI_COMMON_HPP
