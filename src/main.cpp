// ============================================================================
//  Djavi - ponto de entrada do compilador
//  Autor: JavaNunes Rosenberg <javanunes@gmail.com> - 05/12/2026 - GPLv2
//
//  Uso:
//     djavi arquivo.dj -o programa
//     djavi arquivo.dj --static -o programa
//
//  O Djavi le o arquivo .dj, confere a sintaxe, gera bytecode e monta um
//  executavel copiando uma das maquinas virtuais embutidas no compilador.
//  Sem --static, usa a VM dinamica; com --static, usa a VM estatica.
//  Nenhum compilador externo (g++/clang++/dmd) e chamado para produzir o
//  programa final. O executavel resultante nao usa libphobos nem libdruntime.
// ============================================================================
#include "bytecode.hpp"
#include "bytegen.hpp"
#include "lexer.hpp"
#include "parser.hpp"
#include "web.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <unordered_set>
#include <vector>

namespace fs = std::filesystem;

extern "C" {
extern const unsigned char _binary_djavi_vm_start[];
extern const unsigned char _binary_djavi_vm_end[];
extern const unsigned char _binary_djavi_vm_static_start[];
extern const unsigned char _binary_djavi_vm_static_end[];
}

namespace {

const char* DJAVI_VERSION = "0.10.0";

void printUsage() {
    std::cout <<
        "Djavi - compilador da linguagem Djavi (estilo D, simples e portavel)\n"
        "\n"
        "Uso:\n"
        "  djavi <arquivo.dj> [opcoes]\n"
        "\n"
        "Opcoes:\n"
        "  -o <nome>       nome do executavel de saida (padrao: nome do .dj)\n"
        "  --static        gera executavel estatico/monolitico (sem bibliotecas\n"
        "                  compartilhadas); sem esta opcao a saida e dinamica\n"
        "  --run           executa o programa logo depois de compilar\n"
        "  --emit-bc       apenas gera o bytecode Djavi (nao monta executavel)\n"
        "  --keep          mantem uma copia do bytecode em <saida>.djbc\n"
        "  --web <porta>   vira um servidor web HTTP na porta informada,\n"
        "                  executando index.dj e listando o diretorio atual\n"
        "  -h, --help      mostra esta ajuda\n"
        "  --version       mostra a versao\n"
        "\n"
        "Exemplos:\n"
        "  djavi ola.dj -o ola\n"
        "  djavi ola.dj --static -o ola\n"
        "  djavi --web 8080\n"
        "\n"
        "O Djavi NAO chama g++/clang++ para gerar o programa final. Ele embute\n"
        "a maquina virtual Djavi escolhida e anexa o bytecode ao executavel.\n";
}

bool endsWith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() &&
           s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::string shellQuote(const std::string& s) {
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

std::string readFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return "";
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// Mostra o erro com a linha do codigo fonte e um marcador ^ embaixo.
void printCompileError(const std::string& file, const djavi::DjError& e) {
    std::cerr << "Erro no arquivo \"" << file << "\" na linha " << e.line
              << ", coluna " << e.col << ":\n";
    std::cerr << "  " << e.what() << "\n";

    std::ifstream in(file);
    std::string line;
    int n = 1;
    while (std::getline(in, line)) {
        if (n == e.line) {
            std::cerr << "\n  " << line << "\n  ";
            for (int i = 1; i < e.col && i <= static_cast<int>(line.size()) + 1;
                 ++i)
                std::cerr << (i <= static_cast<int>(line.size()) &&
                                      line[i - 1] == '\t'
                                  ? '\t'
                                  : ' ');
            std::cerr << "^\n";
            break;
        }
        ++n;
    }
    if (!e.hint.empty()) std::cerr << "\nDica: " << e.hint << "\n";
}

std::string defaultOutputFor(const fs::path& src) {
    return src.stem().string();
}

// Procura uma funcao main (com corpo) no programa, inclusive dentro de groups.
bool programHasMain(const std::vector<djavi::DeclPtr>& decls) {
    for (const auto& d : decls) {
        if (auto* f = dynamic_cast<const djavi::FuncDecl*>(d.get())) {
            if (f->name == "main" && f->body) return true;
        }
        if (auto* g = dynamic_cast<const djavi::GroupDecl*>(d.get())) {
            if (programHasMain(g->decls)) return true;
        }
    }
    return false;
}

bool writeBytes(const std::string& path,
                const std::vector<std::uint8_t>& bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(out);
}

bool writeExecutable(const std::string& path,
                     const std::vector<std::uint8_t>& bytecode,
                     bool wantStatic) {
    const unsigned char* vmStart = wantStatic
                                       ? _binary_djavi_vm_static_start
                                       : _binary_djavi_vm_start;
    const unsigned char* vmEnd = wantStatic
                                     ? _binary_djavi_vm_static_end
                                     : _binary_djavi_vm_end;
    if (!vmStart || vmEnd <= vmStart) {
        std::cerr << "Erro: a maquina virtual Djavi "
                  << (wantStatic ? "estatica" : "dinamica")
                  << " nao foi embutida no compilador. Recompile com 'make'.\n";
        return false;
    }

    std::vector<std::uint8_t> image(vmStart, vmEnd);
    image.insert(image.end(), bytecode.begin(), bytecode.end());

    djavi::bc::Footer footer;
    footer.offset = static_cast<std::uint64_t>(vmEnd - vmStart);
    footer.size = static_cast<std::uint64_t>(bytecode.size());
    auto encoded = djavi::bc::encodeFooter(footer);
    image.insert(image.end(), encoded.begin(), encoded.end());

    if (!writeBytes(path, image)) return false;

#ifndef _WIN32
    std::error_code ec;
    fs::permissions(path,
                    fs::perms::owner_read | fs::perms::owner_write |
                        fs::perms::owner_exec | fs::perms::group_read |
                        fs::perms::group_exec | fs::perms::others_read |
                        fs::perms::others_exec,
                    fs::perm_options::replace, ec);
#endif
    return true;
}

struct FileDjError {
    std::string file;
    djavi::DjError error;
};

// Carrega o arquivo principal e todos os imports que apontam para arquivos
// .dj locais. Imports de std.* e de pacotes sem arquivo correspondente sao
// aceitos como modulos embutidos/opcionais.
struct ModuleLoader {
    std::vector<fs::path> searchDirs;
    std::vector<djavi::DeclPtr> imported;
    std::unordered_set<std::string> loaded;
    std::unordered_set<std::string> loading;
    bool rootHasMain = false;

    explicit ModuleLoader(const fs::path& root) {
        fs::path dir = root.parent_path();
        if (dir.empty()) dir = ".";
        addSearchDir(dir);
        std::error_code ec;
        fs::path cwd = fs::current_path(ec);
        if (!ec) addSearchDir(cwd);

        const char* env = std::getenv("DJAVI_LIBS");
        if (env && *env) {
            std::string paths(env);
            std::size_t start = 0;
            for (;;) {
                std::size_t sep = paths.find(':', start);
                std::string part = paths.substr(start, sep - start);
                if (!part.empty()) addSearchDir(part);
                if (sep == std::string::npos) break;
                start = sep + 1;
            }
        }
        addSearchDir("/usr/local/share/djavi/libs");
        addSearchDir("/usr/share/djavi/libs");
    }

    djavi::Program loadRoot(const fs::path& root) {
        djavi::Program program = parseFile(root);
        rootHasMain = programHasMain(program.decls);
        processImports(program.decls, root.parent_path().empty()
                                            ? fs::path(".")
                                            : root.parent_path());
        for (auto& group : imported) program.decls.push_back(std::move(group));
        return program;
    }

private:
    void addSearchDir(const fs::path& dir) {
        if (dir.empty()) return;
        for (const auto& existing : searchDirs)
            if (existing == dir) return;
        searchDirs.push_back(dir);
    }

    static void appendDjFiles(std::vector<fs::path>& files,
                              const fs::path& dir) {
        std::error_code ec;
        if (!fs::is_directory(dir, ec)) return;
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            if (ec) break;
            if (entry.is_regular_file() && entry.path().extension() == ".dj")
                files.push_back(entry.path());
        }
    }

    djavi::Program parseFile(const fs::path& path) {
        std::string code = readFile(path.string());
        if (code.empty()) {
            if (!fs::exists(path)) {
                throw FileDjError{
                    path.string(),
                    djavi::DjError("nao consegui abrir este arquivo importado",
                                   1, 1, "Confira o caminho e a extensao .dj.")};
            }
            throw FileDjError{
                path.string(),
                djavi::DjError("o arquivo importado esta vazio", 1, 1)};
        }

        if (code.size() >= 3 && static_cast<unsigned char>(code[0]) == 0xEF &&
            static_cast<unsigned char>(code[1]) == 0xBB &&
            static_cast<unsigned char>(code[2]) == 0xBF)
            code.erase(0, 3);

        try {
            djavi::Lexer lexer(code, path.string());
            std::vector<djavi::Token> tokens = lexer.tokenize();
            djavi::Parser parser(std::move(tokens), path.string());
            return parser.parseProgram();
        } catch (const djavi::DjError& e) {
            throw FileDjError{path.string(), e};
        }
    }

    static std::string lastComponent(const std::string& path) {
        std::size_t p = path.rfind('.');
        return p == std::string::npos ? path : path.substr(p + 1);
    }

    std::vector<fs::path> locateFiles(const djavi::ImportDecl& im,
                                      const fs::path& importerDir) {
        std::string rel = im.path;
        for (char& c : rel)
            if (c == '.') c = '/';

        std::vector<fs::path> bases;
        bases.push_back(importerDir);
        for (const auto& dir : searchDirs)
            if (std::find(bases.begin(), bases.end(), dir) == bases.end())
                bases.push_back(dir);

        std::vector<fs::path> files;

        for (const auto& base : bases) {
            if (!im.wildcard) {
                fs::path file = base / (rel + ".dj");
                std::error_code ec;
                if (fs::is_regular_file(file, ec)) files.push_back(file);
            }
            appendDjFiles(files, base / rel);
            if (!files.empty()) {
                std::sort(files.begin(), files.end());
                files.erase(std::unique(files.begin(), files.end()),
                            files.end());
                return files;
            }
        }
        return {};
    }

    std::string moduleNameFor(const djavi::ImportDecl& im,
                              const fs::path& file) {
        std::string base = im.alias.empty() ? im.path : im.alias;
        if (im.wildcard) {
            std::string stem = file.stem().string();
            if (stem != lastComponent(im.path)) base += "." + stem;
        }
        return base;
    }

    void loadModule(const fs::path& file, const std::string& moduleName,
                    const djavi::ImportDecl& im) {
        std::error_code ec;
        fs::path canon = fs::weakly_canonical(file, ec);
        if (ec) canon = fs::absolute(file, ec).lexically_normal();
        std::string pathKey = canon.string();
        std::string loadKey = pathKey + "|" + moduleName;

        if (loaded.count(loadKey)) return;
        if (loading.count(pathKey)) return;

        loading.insert(pathKey);
        djavi::Program module = parseFile(file);
        processImports(module.decls, file.parent_path());

        auto group = std::make_unique<djavi::GroupDecl>();
        group->line = im.line;
        group->col = im.col;
        group->name = moduleName;
        group->decls = std::move(module.decls);
        imported.push_back(std::move(group));

        loading.erase(pathKey);
        loaded.insert(loadKey);
    }

    void processImport(djavi::ImportDecl& im, const fs::path& importerDir) {
        std::vector<fs::path> files = locateFiles(im, importerDir);
        for (const auto& file : files) {
            std::string moduleName = moduleNameFor(im, file);
            im.resolvedModules.push_back(moduleName);
            loadModule(file, moduleName, im);
        }
    }

    void processImports(std::vector<djavi::DeclPtr>& decls,
                        const fs::path& importerDir) {
        for (auto& decl : decls) {
            if (auto* im = dynamic_cast<djavi::ImportDecl*>(decl.get())) {
                processImport(*im, importerDir);
            } else if (auto* group =
                           dynamic_cast<djavi::GroupDecl*>(decl.get())) {
                processImports(group->decls, importerDir);
            }
        }
    }
};

} // namespace

// Compila um arquivo .dj para bytecode. Usado pelo modo web (djavi --web),
// que precisa recompilar e executar index.dj a cada requisicao. As mensagens
// de erro NAO incluem a linha do codigo-fonte para nao expor .dj ao navegador.
bool djavi::compileFileToBytecode(const std::string& source,
                                  std::vector<std::uint8_t>& out,
                                  std::string& error) {
    out.clear();
    error.clear();
    if (!endsWith(source, ".dj")) {
        error = "o arquivo \"" + source + "\" nao tem a extensao .dj";
        return false;
    }
    try {
        ModuleLoader loader(source);
        djavi::Program program = loader.loadRoot(source);
        if (!loader.rootHasMain) {
            error = "nao encontrei uma funcao main() em \"" + source + "\"";
            return false;
        }
        djavi::BytecodeGenerator gen(source);
        djavi::bc::Program bcp = gen.generate(program);
        out = djavi::bc::serialize(bcp);
        return true;
    } catch (const FileDjError& e) {
        error = "Erro no arquivo \"" + e.file + "\" na linha " +
                std::to_string(e.error.line) + ", coluna " +
                std::to_string(e.error.col) + ":\n  " + e.error.what();
        if (!e.error.hint.empty()) error += "\nDica: " + e.error.hint;
        return false;
    } catch (const djavi::DjError& e) {
        error = "Erro no arquivo \"" + source + "\" na linha " +
                std::to_string(e.line) + ", coluna " + std::to_string(e.col) +
                ":\n  " + e.what();
        if (!e.hint.empty()) error += "\nDica: " + e.hint;
        return false;
    } catch (const std::exception& e) {
        error = std::string("Erro inesperado ao compilar: ") + e.what();
        return false;
    }
}

int main(int argc, char** argv) {
    std::string source;
    std::string output;
    bool haveOutput = false;
    bool wantStatic = false;
    bool runAfter = false;
    bool keepBytecode = false;
    bool emitOnly = false;
    bool haveWeb = false;
    int webPort = 0;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "-h" || a == "--help") {
            printUsage();
            return 0;
        }
        if (a == "--version") {
            std::cout << "Djavi " << DJAVI_VERSION << "\n";
            return 0;
        }
        if (a == "--web" || a.rfind("--web=", 0) == 0) {
            std::string porta;
            if (a == "--web") {
                if (i + 1 >= argc) {
                    std::cerr << "Erro: a opcao --web precisa do numero da "
                                 "porta. Exemplo: djavi --web 8080\n";
                    return 1;
                }
                porta = argv[++i];
            } else {
                porta = a.substr(6);
            }
            try {
                std::size_t used = 0;
                webPort = std::stoi(porta, &used);
                if (used != porta.size()) webPort = 0;
            } catch (...) {
                webPort = 0;
            }
            if (webPort <= 0 || webPort > 65535) {
                std::cerr << "Erro: porta invalida '" << porta
                          << "'. Use um numero entre 1 e 65535.\n";
                return 1;
            }
            haveWeb = true;
            continue;
        }
        if (a == "-o") {
            if (i + 1 >= argc) {
                std::cerr << "Erro: a opcao -o precisa do nome do arquivo de "
                             "saida. Exemplo: djavi ola.dj -o ola\n";
                return 1;
            }
            output = argv[++i];
            haveOutput = true;
            continue;
        }
        if (a.rfind("-o=", 0) == 0) {
            output = a.substr(3);
            haveOutput = true;
            continue;
        }
        if (a == "--static") { wantStatic = true; continue; }
        if (a == "--run") { runAfter = true; continue; }
        if (a == "--keep") { keepBytecode = true; continue; }
        if (a == "--emit-bc") { emitOnly = true; continue; }
        if (a == "--emit-cpp") {
            std::cerr << "Erro: o modo --emit-cpp foi removido. O Djavi agora "
                         "gera bytecode; use --emit-bc.\n";
            return 1;
        }
        if (!a.empty() && a[0] == '-') {
            std::cerr << "Erro: opcao desconhecida '" << a
                      << "'. Use --help para ver as opcoes.\n";
            return 1;
        }
        if (!source.empty()) {
            std::cerr << "Erro: por favor compile um arquivo .dj de cada vez.\n";
            return 1;
        }
        source = a;
    }

    if (haveWeb) {
        return djavi::runWebServer(webPort, DJAVI_VERSION);
    }

    if (source.empty()) {
        std::cerr << "Erro: nenhum arquivo informado.\n"
                     "Uso: djavi arquivo.dj -o programa\n";
        return 1;
    }

    // O Djavi so aceita arquivos com a extensao .dj.
    if (!endsWith(source, ".dj")) {
        std::cerr << "Erro: o arquivo \"" << source
                  << "\" nao tem a extensao .dj.\n"
                     "O compilador Djavi so aceita codigo-fonte em arquivos "
                     "com a extensao .dj.\n"
                     "Exemplo: djavi meuprograma.dj -o meuprograma\n";
        return 1;
    }

    // --- Compilacao: lexer -> parser -> imports -> bytecode ----------------
    std::vector<std::uint8_t> bytecode;
    djavi::Program program;
    ModuleLoader loader(source);
    try {
        program = loader.loadRoot(source);

        if (!emitOnly && !loader.rootHasMain) {
            std::cerr << "Erro no arquivo \"" << source
                      << "\": nao encontrei uma funcao main().\n"
                         "Todo programa Djavi precisa de uma funcao main() "
                         "para comecar, por exemplo:\n\n"
                         "  int main() {\n"
                         "      writeln(\"Ola, Mundo!\");\n"
                         "      return 0;\n"
                         "  }\n";
            return 1;
        }

        djavi::BytecodeGenerator gen(source);
        djavi::bc::Program bcp = gen.generate(program);
        bytecode = djavi::bc::serialize(bcp);
    } catch (const FileDjError& e) {
        printCompileError(e.file, e.error);
        return 1;
    } catch (const djavi::DjError& e) {
        printCompileError(source, e);
        return 1;
    } catch (const std::exception& e) {
        std::cerr << "Erro inesperado ao compilar \"" << source << "\": "
                  << e.what() << "\n";
        return 1;
    }

    fs::path srcPath(source);

    if (emitOnly) {
        fs::path bcPath;
        if (haveOutput)
            bcPath = output;
        else
            bcPath = srcPath.parent_path() /
                     (srcPath.stem().string() + ".djbc");
        if (!endsWith(bcPath.string(), ".djbc")) bcPath += ".djbc";

        if (!writeBytes(bcPath.string(), bytecode)) {
            std::cerr << "Erro: nao consegui escrever o bytecode em \""
                      << bcPath.string() << "\".\n";
            return 1;
        }
        std::cout << "Bytecode Djavi gerado em: " << bcPath.string() << "\n";
        return 0;
    }

    std::string outName = haveOutput ? output : defaultOutputFor(srcPath);

    if (keepBytecode) {
        std::string bcName = outName + ".djbc";
        if (!writeBytes(bcName, bytecode)) {
            std::cerr << "Erro: nao consegui escrever o bytecode em \"" << bcName
                      << "\".\n";
            return 1;
        }
    }

    if (!writeExecutable(outName, bytecode, wantStatic)) {
        std::cerr << "Erro: nao consegui criar o executavel \"" << outName
                  << "\".\n";
        return 1;
    }

    std::cout << "Pronto! Executavel criado: " << outName
              << (wantStatic ? " (estatico)" : " (dinamico)") << "\n";
    if (keepBytecode) std::cout << "Bytecode mantido em: " << outName << ".djbc\n";

    if (runAfter) {
        std::string runCmd = shellQuote(outName);
        if (outName.find('/') == std::string::npos)
            runCmd = shellQuote("./" + outName);
        std::cout << "Executando " << outName << "...\n";
        std::cout.flush();
        int r = std::system(runCmd.c_str());
        (void)r;
    }

    return 0;
}
