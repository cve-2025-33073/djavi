# Djavi — Biblioteca embutida e imports por pasta

Este guia cobre os recursos prontos do Djavi: importação de arquivos/pastas,
arrays associativos, strings, arquivos, sockets TCP, exceções, threads,
variáveis de ambiente, JSON remoto, MySQL, Samba (SMB/CIFS), comandos do sistema e o modo web
(`djavi --web`).

> Autor: JavaNunes Rosenberg `<javanunes@gmail.com>` — 05/12/2026 — GPLv2

## 1. Imports por pasta

Cada ponto em um `import` representa uma pasta. O caminho é procurado, nesta
ordem:

1. na pasta do arquivo que contém o `import`;
2. na pasta atual;
3. em cada pasta listada em `DJAVI_LIBS` (separadas por `:`);
4. em `/usr/local/share/djavi/libs`;
5. em `/usr/share/djavi/libs`.

Se o caminho for uma pasta, todos os arquivos `.dj` dentro dela são
incorporados ao programa. Não é preciso copiar o conteúdo nem listar cada
arquivo:

```d
import std.stdio;      // procura std/stdio/*.dj
import minha.util;     // procura minha/util/*.dj
import m = minha.util; // alias do módulo
import minha.util : funcaoUtil; // import seletivo
```

Para publicar uma extensão, crie a pasta correspondente e coloque nela um ou
mais arquivos `.dj`:

```text
/usr/share/djavi/libs/minha/util/a.dj
/usr/share/djavi/libs/minha/util/b.dj
```

```d
// /usr/share/djavi/libs/minha/util/a.dj
string saudacao() { return "Olá"; }
```

```d
// programa.dj
import minha.util;

int main() {
    writeln(saudacao());
    return 0;
}
```

Imports que não encontram arquivo local continuam sendo aceitos como módulos
embutidos/opcionais. Isso mantém compatibilidade com `import std.stdio;`
mesmo quando a pasta `std/stdio` não existe.

## 2. Arrays associativos

Arrays associativos usam uma chave (por exemplo `string`) em vez de índice numérico:

```d
string[string] telefones = ["Bozo": "236-0873", "SAMU": "192", "Policia": "190"];
string telefone = telefones["Policia"]; // "190"
telefone = telefones["Bozo"];           // "236-0873"
```

Operações suportadas:

- leitura por chave: `aa["chave"]`
- atribuição/inserção: `aa["nova"] = "valor";`
- presença de chave: `"chave" in aa` (retorna `bool`)
- remoção: `aa.remove("chave")`
- tamanho: `aa.length`

Ao consultar um índice/chave inexistente (em array associativo ou numérico), o Djavi lança
uma exceção com a mensagem:
`Ei cara, você gerou um ArrayIndexOutOfBoundsException, aprenda mexer em arrays!`

## 3. Strings e utilitários

```d
string nome = "Vladimir Putin";
writeln(nome.substring(9, 13)); // Putin
writeln(nome.substring(0, 7));  // Vladimir
writeln(count("banana banana", "na")); // 4
writeln(nome.indexOf("Putin"));     // 9
writeln(nome.lastIndexOf("i"));     // 12

string[] partes = "maca,banana,laranja".split(",");
writeln(partes[1]); // banana

int numero = 90;
writeln(numero.to!string); // "90"
writeln(nome.toUpper);     // VLADIMIR PUTIN
writeln(nome.toLower);     // vladimir putin

exit(0); // encerra o programa
```

- `substring(inicio, fim)`: intervalo inclusivo; índices inválidos geram erro em tempo de execução.
- `count(texto, busca)`: conta ocorrências de `busca` em `texto`.
- `indexOf(busca)` / `lastIndexOf(busca)`: primeira/última posição de um caractere ou substring, ou `-1` se não encontrar.
- `split(delimitador)`: divide o texto e devolve um `string[]`; espaços em branco são preservados como no D/Java (use `.strip()` no pedaço para removê-los).
- `.to!string`: converte valor numérico para string (erro se não for numérico).
- `.toUpper` / `.toLower`: retornam a string em maiúsculas/minúsculas.
- `exit(codigo)`: termina o processo imediatamente com o código informado.

### Números aleatórios

`uniform(x, y)` devolve um inteiro aleatório entre `x` e `y`, inclusive:

```d
int dado = uniform(1, 6);
int moeda = uniform(0, 1);
```

### Criptografia AES-128

`encrypt(chave, texto)` cifra um texto e devolve `ubyte[]`; `decrypt(chave, cifrado)`
devolve o texto original. O Djavi usa AES-128-CBC com IV aleatório e padding
PKCS#7, tudo dentro da VM:

```d
ubyte[] cifrado = encrypt("senha12345", "No meu banco tem 5 bilhoes de dolares");
string claro = decrypt("senha12345", cifrado);
writeln(claro); // No meu banco tem 5 bilhoes de dolares
```

O `ubyte[]` devolvido por `encrypt` já inclui o IV; guarde-o inteiro. A chave é
adaptada para 16 bytes (repetida/truncada). Chave errada ou dados corrompidos
fazem `decrypt` lançar uma exceção.

### Hash MD5

`md5(valor)` devolve o hash MD5 do texto em 32 caracteres hexadecimais
minúsculos, igual a `md5()` do PHP. Não precisa do modo web:

```d
writeln(md5("abc")); // 900150983cd24fb0d6963f7d28e17f72
writeln(md5(""));    // d41d8cd98f00b204e9800998ecf8427e
```

## 4. Arquivos

`File` é um objeto embutido. Nenhum `import` é necessário.

```d
auto arquivo = File("clientes.txt", "a");
arquivo.writeln("Mark Zbikowski");
arquivo.close();
```

### Modos

| Modo | Significado |
| --- | --- |
| `"r"` | Leitura. |
| `"w"` | Escrita, apagando o conteúdo anterior. |
| `"a"` | Escrita no final do arquivo. |
| `"r+"` | Leitura e escrita sem apagar. |
| `"w+"` | Leitura e escrita, apagando o conteúdo anterior. |
| `"a+"` | Leitura e escrita no final. |

Acrescente `b` para modo binário, por exemplo `"rb"` ou `"wb"`.

### Métodos de `File`

| Método | Uso |
| --- | --- |
| `writeln(...)` | Escreve os valores e uma quebra de linha. |
| `write(...)` | Escreve os valores sem quebra de linha. |
| `readln()` | Lê uma linha; inclui `\n` quando existe. |
| `readText()` / `read()` | Lê o restante do arquivo como texto. |
| `eof()` | Indica se chegou ao fim. |
| `tell()` | Posição atual. |
| `seek(pos)` | Move a posição de leitura. |
| `flush()` | Descarrega o buffer. |
| `isOpen` | Campo booleano: arquivo aberto. |
| `closed` | Campo booleano: arquivo fechado. |
| `name` / `path` | Caminho do arquivo. |
| `size` | Tamanho em bytes. |
| `close()` | Fecha o arquivo. |

Feche arquivos assim que terminar. Se uma operação falhar, ela gera uma
exceção que pode ser capturada com `try`/`catch`.

### Funções globais no estilo `std.file`

As funções abaixo podem ser chamadas diretamente ou com o prefixo
`std.file.`:

| Função | Retorno | Uso |
| --- | --- | --- |
| `exists(caminho)` | `bool` | O caminho existe? |
| `isFile(caminho)` | `bool` | É arquivo regular? |
| `isDir(caminho)` | `bool` | É pasta? |
| `getSize(caminho)` | inteiro | Tamanho em bytes. |
| `readText(caminho)` | `string` | Lê o arquivo inteiro. |
| `writeText(caminho, texto)` | nulo | Escreve, apagando o anterior. |
| `appendText(caminho, texto)` | nulo | Escreve no final. |
| `remove(caminho)` | `bool` | Remove arquivo ou pasta vazia. |
| `rename(de, para)` | `bool` | Renomeia/move. |
| `copy(de, para)` | `bool` | Copia sobrescrevendo o destino. |
| `mkdir(caminho)` | `bool` | Cria uma pasta. |
| `mkdirRecurse(caminho)` | `bool` | Cria pastas intermediárias. |
| `rmdir(caminho)` | `bool` | Remove pasta vazia. |
| `rmdirRecurse(caminho)` | `bool` | Remove pasta e conteúdo. |
| `getcwd()` | `string` | Pasta atual. |
| `chdir(caminho)` | `bool` | Muda a pasta atual. |
| `tempDir()` | `string` | Pasta temporária do sistema. |
| `baseName(caminho)` | `string` | Nome do arquivo. |
| `dirName(caminho)` | `string` | Pasta do caminho. |
| `extension(caminho)` | `string` | Extensão, incluindo o ponto. |
| `absolutePath(caminho)` | `string` | Caminho absoluto. |
| `isAbsolute(caminho)` | `bool` | O caminho é absoluto? |

`std.file.read` e `std.file.write` também funcionam quando usados com o
prefixo completo.

```d
writeText("nomes.txt", "Ana\n");
appendText("nomes.txt", "Bia\n");

if (exists("nomes.txt")) {
    writeln(readText("nomes.txt").strip());
    writeln(getSize("nomes.txt"));
}
remove("nomes.txt");
```

## 5. Sockets TCP

`TcpSocket` é embutido e não precisa de `import`. Ele funciona em Linux e
Windows (o build do Windows usa `ws2_32`).

### Cliente

```d
auto sock = new TcpSocket("exemplo.com", 6663);
sock.connect();
sock.send("Olá mundo");
sock.close();
```

### Servidor

Com o host vazio, `receive()` cria o listener, espera uma conexão, lê os
dados até o outro lado fechar e devolve o texto:

```d
auto sock = new TcpSocket("", 6663);
string recebido = sock.receive();
writeln(recebido);
sock.close();
```

### Métodos e campos

| Item | Uso |
| --- | --- |
| `connect()` | Conecta ao host/porta. Em host vazio, prepara o listener. |
| `send(texto)` | Envia texto. |
| `sendLine(texto)` | Envia texto seguido de `\n`. |
| `receive()` | Recebe até a conexão fechar. |
| `receiveLine()` | Recebe até `\n` (sem incluir a quebra). |
| `close()` | Fecha conexões e listener. |
| `host`, `port` | Endereço configurado. |
| `connected` | Há conexão aceita/estabelecida? |
| `closed` | O socket foi fechado? |

`receive()` bloqueia até o outro lado fechar. Para protocolos que não fecham
a conexão após cada mensagem, use `receiveLine()` ou combine com
`sendLine()`. Sempre feche o socket e trate falhas de rede com
`try`/`catch`.

## 6. Exceções: `try` / `catch` / `finally`

Use `try` para executar código que pode falhar, `catch (Exception e)` para
tratar o erro, `throw new Exception("mensagem")` para lançar uma exceção e
`finally` para limpeza. A mensagem fica em `e.message`; imprimir `e` também
mostra a mensagem.

```d
try {
    int zero = 0;
    writeln(10 / zero);
} catch (Exception e) {
    writeln("Falhou: ", e.message);
} finally {
    writeln("fim do bloco");
}
```

Também é possível lançar e relançar exceções:

```d
try {
    throw new Exception("falha proposital");
} catch (Exception e) {
    writeln("capturado: ", e.message);
    // throw e; // relança a mesma mensagem
}

try {
    writeln("antes");
} finally {
    writeln("sempre executa");
}
```

Regras importantes:

- `finally` executa no fim normal, em `return`, em `break`, em `continue` e
  quando uma exceção escapa do `try`/`catch`.
- `return`, `break` ou `continue` dentro do `finally` substituem a saída
  anterior.
- Uma exceção lançada pelo `finally` substitui a exceção anterior.
- Finalizadores aninhados executam do mais interno para o mais externo.
- O Djavi aceita um `catch` por `try`, e a exceção deve ser um objeto
  `Exception`. `throw "texto";` não é aceito.

O Djavi transforma em exceção os erros de execução, incluindo:

- divisão por zero;
- falhas ao abrir, ler ou escrever arquivos;
- falhas de conexão, envio e recebimento em sockets;
- índice fora dos limites;
- falta de memória;
- estouro de pilha por chamadas recursivas demais.

Se ninguém capturar, a VM mostra `Erro em tempo de execucao: ...` e termina
com código 1, depois de executar os `finally` pendentes.

## 7. Threads (concorrência simples)

```d
void espera() {
    Thread.sleep(200);
    writeln("pronto");
}

void main() {
    int h = Thread.start(espera()); // roda em paralelo
    writeln("agora");               // não espera a thread
    Thread.sleep(300);
    // Thread.stop(h);              // cancela e espera terminar
}
```

- `Thread.sleep(ms)`: pausa a execução por `ms` milissegundos (`int`).
- `Thread.start(funcao(...))`: inicia uma função nomeada em outra thread e
  retorna um handler `int`. Os argumentos são avaliados antes do início.
- `Thread.stop(handler)`: sinaliza parada e aguarda a thread.
- A parada é cooperativa (checada entre passos do bytecode e durante
  `sleep`); chamada nativa bloqueante não é interrompida.
- Globais são compartilhadas entre threads, sem sincronização automática;
  argumentos por referência (`global`) não são suportados em `start`.

## 8. Variáveis de ambiente

```d
string rota = environment.get("HOME");
writeln(rota);
```

| Chamada | Uso |
| --- | --- |
| `environment.get(nome)` | Valor da variável ou `""`. |
| `environment.get(nome, padrao)` | Valor ou `padrao` se não existir. |
| `environment.has(nome)` | `true` se existir. |
| `environment.set(nome, valor)` | Define/altera. |
| `environment.remove(nome)` | Remove. |

```d
if (!environment.has("DJAVI_DEBUG")) {
    environment.set("DJAVI_DEBUG", "1");
}
writeln(environment.get("DJAVI_DEBUG"));
environment.remove("DJAVI_DEBUG");
```

## 9. JSON remoto e comandos do sistema

O tipo `json` guarda documentos JSON como texto e aceita as mesmas operações
de `string`. Para buscar JSON em um servidor, use `getJson(url, caminho)`:

```d
string nome = getJson("http://servidor/json", "root.nome");
string item = getJson("http://servidor/json",
                      "root.casadocom.bolsas[1].nome");

auto idade = getJson("http://servidor/json", "root.casadocom.idade");
writeln(idade);          // 25
writeln(idade.status()); // 200
```

- O caminho usa `.` para campos e `[n]` para índices de vetor (a partir de
  `0`). `root` representa o documento inteiro.
- Escalares viram texto puro; objetos e vetores viram JSON compacto.
- O código HTTP fica guardado no valor; `.status()` o devolve mesmo depois de
  atribuir o resultado a uma variável.
- `http://` é atendido por um cliente HTTP embutido. `https://` usa o `curl`
  do sistema (`curl -sS -L`).
- JSON inválido ou caminho inexistente devolve `""`, preservando o status.

`getJsonLocal(json, caminho)` faz a mesma navegação em um JSON local (string/variável),
sem HTTP: `getJsonLocal(codigo, "root.casadocom.bolsas[1].nome")`.

Para enviar JSON por POST (webhooks/APIs), use `putJson(url, codigo, status)`:

```d
int codigo = 0;
json corpo = "{\"chat_id\": \"123\", \"text\": \"Oi\"}";
string resp = putJson("https://api.telegram.org/bot/sendMessage", corpo, codigo);
writeln(codigo); // 200, 400, 401, 403, 404, 429...
```

- Envia `POST` com `Content-Type: application/json`.
- `status` recebe o código HTTP por referência (`global`).
- Retorna o corpo da resposta e fecha a conexão.

`system(comando)` executa um comando e devolve apenas a saída padrão. Se o
comando não existir, devolve `""` sem imprimir mensagens de erro:

```d
writeln("[", system("comando_inexistente"), "]"); // []
```

## 10. Baixo nível (subconjunto seguro)

```d
int foo = 51;
int* pt = &foo;      // ponteiro para a variável
writeln(*pt);        // 51
*pt = 77;            // altera foo
delete pt;           // invalida o alvo
```

- `&var` obtém um ponteiro (handle) para a variável; `*pt` lê/escreve o alvo.
- `delete` invalida o alvo; usar depois disso (ou ponteiro inválido) gera a
  exceção: `Amiguinho(a), você fez merda com um ponteiro! Evite usar isso, você não está em 1980!` (capturável por `try/catch`).
- `hardware(valor, registrador, interrupcaoOpcional)`: valida/atribui um
  registrador simulado (ex.: `"ah"`). No modo seguro da VM Linux não chama
  interrupção real de BIOS; registrador/interrupção inválidos geram exceção.
- `LoadLibraryA("lib.so")` carrega biblioteca nativa; chamada externa usa
  `lib:::simbolo(args...)` (convenção C simples, até 4 args inteiros/ponteiro,
  retorno inteiro). `delete lib;` libera o handle.

## 11. MySQL (embutido)

Conexão estilo simples (parecida com PHP), usando o cliente `mysql`/`mariadb` do sistema:

```d
auto handler = mysql_connect("javanunes.com", 3306, "root", "1234", "receitas");
string sql = "SELECT modelo FROM Carros WHERE dono='Bill Gates'";
handler.query(sql);

if (handler.lines() > 0) {
    string[string] row = handler.mysql_fetch_array();
    writeln(row["modelo"]);
}
handler.close();
```

Métodos:

- `mysql_connect(host, porta, usuario, senha, banco)` → retorna um handler MySQL.
- `handler.query(sql)` — executa SQL (SELECT/INSERT/UPDATE/DELETE...). Deve ser chamado antes dos demais (exceto `close()`).
- `handler.lines()` — número de linhas retornadas/afetadas; `-9` em erro/estado inválido.
- `handler.ready()` — `true` enquanto houver linhas a ler.
- `handler.mysql_fetch_array()` — retorna a próxima linha como array associativo `string[string]` (nome do campo → valor).
- `handler.close()` — fecha e limpa o estado.

Erros gerados:

- usar `lines/ready/mysql_fetch_array` antes de `query()`: `Ops! Você jogou o carro na frente dos bois ao querer gerenciar um banco sem usar query!`
- SQL inválido: `Ops! Clausula para MySQL tem erro e não segue o padrão SQL, formule melhor!`
- resultado maior que RAM+swap: `Ops! Você não tem tanta memória para suportar o resultado requerido do banco, banco gordo demais!`

## 12. Modo web (`djavi --web <porta>`)

O compilador `djavi` também funciona como servidor HTTP para aplicações web
simples, no estilo do PHP:

```sh
djavi --web 8080
```

Ele lista o diretório onde foi iniciado e, se existir `index.dj`, executa esse
programa na VM a cada requisição. Só o que `write`/`writeln` imprime chega ao
navegador. Arquivos `.dj` nunca são servidos como texto (um pedido executa o
programa) e `.djbc` é bloqueado; demais arquivos são servidos normalmente.

Se existir um arquivo `.djavi`, a primeira linha dele é usada como informação
de versão (cabeçalho `Server`); caso contrário, usa-se a versão real do Djavi.
Cada acesso é registrado no terminal:

```text
[200.168.17.200]: [13/12/2026 09:04:44] , "GET / HTTP/1.1" 200
```

### `webGet(campo)`

Devolve o valor de um campo enviado por GET (query string) ou POST
(formulário). Campo ausente devolve `""`.

```d
// http://servidor/index.dj?nome=carlos
void main(){
   writeln(webGet("nome")); // carlos
}
```

### `setCookie(nome, valor, prazoSegundos)` e `getCookie(nome)`

`setCookie` envia um cookie ao navegador com validade em segundos (como
`setcookie` do PHP). `getCookie` lê um cookie já enviado pelo cliente:

```d
void main(){
   setCookie("sessao", md5("segredo"), 3600);
   writeln("sessao atual: ", getCookie("sessao"));
}
```

### `webGetFile(campo)`

Devolve um `ubyte[]` com o conteúdo binário de um arquivo enviado via
`multipart/form-data`, indexado pelo `name` do `<input type="file">`:

```d
void main(){
   ubyte[] dados = webGetFile("arquivo");
   writeln("Recebi ", dados.length, " bytes.");
}
```

### Limitações do modo web

- `readln()` lança `Ops! Para a entrada no modo web apenas use funções que recebam GET e POST!`.
- Cada requisição recompila e roda o `.dj` em uma VM limpa (sem estado entre
  requisições), por isso o modo web é para protótipos e APIs simples.
- Erros de compilação/exceções viram HTTP 500 sem exibir o código-fonte `.dj`.

## 13. Limitações atuais

- `File`, `TcpSocket`, `Exception`, `MySQL`, `Samba` e `Properties` são objetos
  nativos embutidos, não classes definidas pelo usuário.
- Ainda não existem classes/structs genéricos, templates genéricos, enums,
  mixins, herança, múltiplos `catch` nem exceções personalizadas.
- `alias` cria nomes de tipos no escopo do módulo/group, incluindo
  `Typedef!Tipo` e `Typedef!(Tipo, valorPadrao, "nome")`; aliases de
  símbolos/funções ainda não existem.
- O `import` já carrega arquivos e pastas inteiras; os recursos de linguagem
  acima precisam ser implementados antes de serem importados.

## 18. Samba (SMB/CIFS)

Classe embutida para acessar compartilhamentos Samba/Windows pela rede (usa
`smbclient` do sistema, como o MySQL usa o cliente `mysql/mariadb`).

```d
import std.stdio;

int main() {
    // host, usuario, senha (gera excecao se nao conectar)
    Samba smb = new Samba("192.168.1.10", "John", "12345678");

    // "/" lista os compartilhamentos (sharenames) da raiz
    string[] fs = smb.list("/");
    writeln(fs[0]); // ex.: /C$

    // lista um diretorio/compartilhamento
    string[] etc = smb.list("/C$/Windows/System32/Drivers/etc");
    writeln(etc[0]); // ex.: /C$/Windows/System32/Drivers/etc/host

    // baixa arquivo remoto para o diretorio atual
    smb.get("/C$/Windows/System32/Drivers/etc/host");

    // copia arquivo local para destino remoto
    smb.copy("/tmp/texto.txt", "/C$/temp/");

    // remove arquivo remoto
    smb.delete("/C$/Windows/System32/Drivers/etc/host");

    smb.close();
    return 0;
}
```

Notas:
- `list("/")` retorna compartilhamentos como `/Nome`.
- `get(remoto)` salva no diretório atual com o nome base do arquivo remoto.
- `copy(local, remoto)` envia arquivo local; se `remoto` terminar com `/`,
  usa o nome do arquivo local.
- Erros de conexão/operação geram exceção (`try/catch`).

## 19. Properties (arquivos no estilo smb.conf)

Objeto embutido para ler e escrever arquivos de propriedades com sessões
`[sessao]` e pares `chave = valor`, inspirado no `java.util.Properties`.

```d
import std.stdio;

int main() {
    Properties props = new Properties("/etc/samba/smb.conf");
    string v1 = props.getProperty("sessao2.valor1");         // guest
    string v2 = props.getProperty("'sessao foo'.'os name'"); // Windows NT
    props.setProperty("sessao1.valor1", "pentagon.gov");
    props.setProperty('sessao foo'.'os name', "Windows NT 6.1");
    props.close();
    return 0;
}
```

- `new Properties(caminho)`: exige arquivo existente e acessível; caso contrário
  gera exceção.
- `getProperty(chave)`: usa `sessao.propriedade` (ou `'sessao'.'propriedade'`
  quando há espaços); devolve `""` se não encontrar.
- `setProperty(chave, valor)`: altera o valor ou cria sessão/propriedade no fim
  do arquivo e salva; gera exceção se não puder escrever.
- `close()`: encerra o uso do objeto.
- Limites: sessão de 1 a 64 caracteres, propriedade até 32, valor até 512;
  aspas simples/duplas e `=` são proibidos nesses textos, gerando exceção.

## Dicas
