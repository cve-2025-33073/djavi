// ============================================================================
//  Djavi - servidor web embutido no compilador
//  Autor: JavaNunes Rosenberg <javanunes@gmail.com> - 13/12/2026 - GPLv2
//
//  O comando "djavi --web <porta>" inicia um servidor HTTP que lista o
//  diretorio atual e executa arquivos .dj (por padrao index.dj) na maquina
//  virtual, devolvendo ao navegador apenas o que write/writeln imprimiu.
//  O codigo-fonte .dj nunca e servido nem pode ser baixado.
// ============================================================================
#ifndef DJAVI_WEB_HPP
#define DJAVI_WEB_HPP

#include <cstdint>
#include <string>
#include <vector>

namespace djavi {

// Implementado em main.cpp: compila um .dj e devolve o bytecode serializado.
// Em caso de erro, preenche "error" com uma mensagem sem expor o codigo-fonte.
bool compileFileToBytecode(const std::string& source,
                           std::vector<std::uint8_t>& out,
                           std::string& error);

// Implementado em web.cpp: bloqueia servindo HTTP na porta informada ate o
// processo ser encerrado (Ctrl+C). Retorna o codigo de saida do processo.
int runWebServer(int port, const std::string& version);

} // namespace djavi

#endif // DJAVI_WEB_HPP
