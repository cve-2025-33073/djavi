// ============================================================================
//  Djavi - inventario de palavras reservadas da linguagem D
//  Autor: JavaNunes Rosenberg <javanunes@gmail.com> - 05/12/2026 - GPLv2
//
//  Djavi aceita a sintaxe basica de D e reconhece o vocabulario reservado de
//  D para poder dar mensagens claras sobre recursos ainda nao implementados.
// ============================================================================
#ifndef DJAVI_KEYWORDS_HPP
#define DJAVI_KEYWORDS_HPP

#include <string>

namespace djavi {

inline bool isDKeyword(const std::string& s) {
    static const char* words[] = {
        "abstract", "alias", "align", "asm", "assert", "auto", "body",
        "bool", "break", "byte", "case", "cast", "catch", "cdouble",
        "cent", "cfloat", "char", "class", "const", "continue", "creal",
        "dchar", "debug", "default", "delegate", "delete", "deprecated",
        "do", "double", "else", "enum", "export", "extern", "false",
        "final", "finally", "float", "for", "foreach", "foreach_reverse",
        "function", "goto", "idouble", "if", "ifloat", "immutable",
        "import", "in", "inout", "int", "interface", "invariant", "ireal",
        "is", "lazy", "long", "macro", "mixin", "module", "new", "nothrow",
        "null", "out", "override", "package", "pragma", "private",
        "protected", "public", "pure", "real", "ref", "return", "scope",
        "shared", "short", "static", "struct", "super", "switch",
        "synchronized", "template", "this", "throw", "true", "try",
        "typeid", "typeof", "ubyte", "ucent", "uint", "ulong", "union",
        "unittest", "ushort", "version", "void", "wchar", "while", "with",
        "__FILE__", "__FILE_FULL_PATH__", "__MODULE__", "__LINE__",
        "__FUNCTION__", "__PRETTY_FUNCTION__", "__traits", "__gshared",
        "__vector", "__parameters", "__DATE__", "__TIME__", "__TIMESTAMP__",
        "__VENDOR__", "__VERSION__", "__EOF__", nullptr};
    for (int i = 0; words[i]; ++i)
        if (s == words[i]) return true;
    return false;
}

} // namespace djavi

#endif // DJAVI_KEYWORDS_HPP
