// ============================================================================
//  Djavi - API compartilhada do modo web
//  Autor: JavaNunes Rosenberg <javanunes@gmail.com> - 13/12/2026 - GPLv2
//
//  Este cabecalho e compartilhado entre o compilador (servidor HTTP) e a
//  maquina virtual (funcoes nativas setCookie/getCookie/webGet/webGetFile).
//  O compilador preenche um WebRequest por requisicao e manda a VM executar
//  o bytecode com esse contexto. A saida de write/writeln e capturada em
//  WebRequest::output em vez de ir para o terminal.
// ============================================================================
#ifndef DJAVI_WEBAPI_HPP
#define DJAVI_WEBAPI_HPP

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace djavi {

struct WebRequest {
    // Campos recebidos por GET (query string) e por POST (formulario).
    std::unordered_map<std::string, std::string> get;
    std::unordered_map<std::string, std::string> post;
    // Cookies enviados pelo navegador (Cookie: nome=valor).
    std::unordered_map<std::string, std::string> cookies;
    // Arquivos enviados por multipart/form-data, indexados pelo campo HTML.
    std::unordered_map<std::string, std::vector<std::uint8_t>> files;
    // Cabecalhos Set-Cookie produzidos por setCookie() durante a execucao.
    std::vector<std::string> setCookies;
    // Saida capturada de write/writeln.
    std::string output;
    // Mensagem de erro/excecao da execucao (se houver).
    std::string error;
    // Verdadeiro enquanto a VM executa em modo web.
    bool active = false;
};

// Executado pela VM (vm/vm_main.cpp). Deserializa e roda o bytecode com o
// contexto web informado. Retorna 0 em sucesso e 1 em erro de execucao.
int runBytecodeWeb(const std::vector<std::uint8_t>& bytecode,
                   const std::string& programName, WebRequest& request);

} // namespace djavi

#endif // DJAVI_WEBAPI_HPP
