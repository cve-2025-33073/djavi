// ============================================================================
//  Djavi - gerador de bytecode
//  Autor: JavaNunes Rosenberg <javanunes@gmail.com> - 05/12/2026 - GPLv2
// ============================================================================
#ifndef DJAVI_BYTEGEN_HPP
#define DJAVI_BYTEGEN_HPP

#include "ast.hpp"
#include "bytecode.hpp"

#include <string>
#include <unordered_map>

namespace djavi {

class BytecodeGenerator {
public:
    explicit BytecodeGenerator(std::string sourceFile);
    bc::Program generate(const Program& program);

private:
    struct FuncSym {
        const FuncDecl* decl = nullptr;
        std::string qualified;
        std::string prefix;
        std::uint32_t id = 0;
    };

    struct GlobalSym {
        const GlobalVarDecl* decl = nullptr;
        std::string qualified;
        std::string prefix;
        std::uint32_t id = 0;
    };

    std::string sourceFile_;
    bc::Program program_;
    std::vector<FuncSym> funcs_;
    std::vector<GlobalSym> globals_;
    std::unordered_map<std::string, std::size_t> funcIndex_;
    std::unordered_map<std::string, std::size_t> globalIndex_;
    std::unordered_map<std::string, std::uint32_t> stringIndex_;
    std::vector<std::string> importScopes_;
    std::unordered_map<std::string, std::string> importAliases_;
    std::unordered_map<std::string, Type> typeAliases_;
    std::string rootPrefix_;

    struct ClassSym {
        const ClassDecl* decl = nullptr;
        std::string qualified;
        std::vector<std::string> fieldNames;
        std::unordered_map<std::string, Type> fieldTypes;
        std::unordered_map<std::string, std::uint32_t> methodFuncIds; // name -> func id
        std::unordered_map<std::string, std::string> methodSigs; // name#arity -> qualified
        std::string base;
        std::vector<std::string> interfaces;
    };
    struct InterfaceSym {
        const InterfaceDecl* decl = nullptr;
        std::string qualified;
        std::vector<std::string> required; // "name#arity"
    };
    std::unordered_map<std::string, ClassSym> classes_;
    std::unordered_map<std::string, InterfaceSym> interfaces_;

    void collect(const std::vector<DeclPtr>& decls, const std::string& prefix);
    void collectOne(const Decl& d, const std::string& prefix);
    void build();
    void buildClasses();
    std::string resolveFunc(const std::string& prefix, const std::string& name) const;
    std::string resolveGlobal(const std::string& prefix, const std::string& name) const;
    Type resolveType(const Type& t) const;
    std::string resolveTypeName(const std::string& name) const;
    const ClassSym* findClass(const std::string& name) const;
    const InterfaceSym* findInterface(const std::string& name) const;
    std::uint32_t intern(const std::string& s);

    friend class FnCompiler;
};

} // namespace djavi

#endif // DJAVI_BYTEGEN_HPP
