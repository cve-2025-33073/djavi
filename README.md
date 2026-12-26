# Djavi

**Djavi** é uma linguagem de programação e um compilador livres (GPLv2),
inspirados na linguagem D, com sintaxe parecida com Java e C++ — mas mais
simples e segura, capaz de criar executáveis para sistemas operacionais Unix Like como Linux e ao mesmo
tempo servir como servidor web de aplicações próprias, tudo usando apenas um único executável sem complicações
típicas e horrorosas que outras linguagens de gente maluca amam.
Se nós gostássemos de dificuldade, iríamos catar e quebrar pedra e não criar software.
Djavi, uma linguagem que em poucas horas qualquer um consegue usar.


> Autor: **JavaNunes Rosenberg** — <javanunes@gmail.com>
> Data de criação: **05/12/2026**

## Por que o nome "Djavi"?

- O **"D"** homenageia a linguagem **D**.
- **"javi"** é uma alusão ao **Java**, já que a sintaxe de D lembra Java.
- Juntos, **"D" + "Javi"** soam como a palavra francesa **"Déjà vu"** — a
  sensação de já ter visto algo antes. Quem programa em Djavi sente que já
  viu Java e C++ melhorados e mais simples.

## Filosofia

O Djavi é fácil e seguro como o D, mas sem o peso que tornou o D impopular:
**nunca** usamos `libphobos` nem `libdruntime`.

Os programas Djavi são executados por uma **máquina virtual própria**
(`djavi-vm`), embutida no compilador. Ela usa apenas `libc`, `libstdc++` e
`libgcc` — nunca `libphobos` nem `libdruntime`.

Assim, os executáveis gerados rodam em uma enorme variedade de sistemas,
principalmente **Linux** e, secundariamente, **Windows**, em processadores
**x86 e x64**.

O próprio compilador `djavi` é um executável **estático**, pensado para
funcionar até em um sistema com bibliotecas danificadas ou ausentes.

## Como funciona

O comando `djavi` lê o arquivo `.dj`, carrega os imports locais, confere a
sintaxe e gera **bytecode Djavi**. Depois ele copia uma das máquinas virtuais
embutidas no próprio compilador e anexa o bytecode, formando o executável
final. Sem `--static`, usa a VM dinâmica; com `--static`, usa a VM estática.

Com `djavi --web <porta>`, o compilador também pode servir o diretório atual
como uma aplicação web, executando `index.dj` (ou outro `.dj` pedido) na VM a
cada requisição, sem nunca expor o código-fonte.

O Djavi **não chama `g++`, `clang++`, `dmd` nem nenhum outro compilador**
para produzir o programa do usuário. Também não gera C++ intermediário. A
única ferramenta necessária para usar o compilador já pronto é o próprio
`djavi`.

O binário `djavi` é **estático**, então ele continua rodando mesmo que as
bibliotecas compartilhadas do sistema estejam quebradas. Para gerar novos
programas, **não é preciso ter um compilador C++ instalado**.

## Requisitos

Para **usar** o Djavi pronto:

- Nenhum compilador externo.
- Programas padrão usam as bibliotecas compartilhadas do sistema (`libc`,
  `libstdc++`); programas gerados com `--static` não dependem delas.

Para **construir** o Djavi a partir do código-fonte:

- Um compilador C++17 (por padrão `g++`; use `CXX=clang++` se preferir).
- `make` no Linux/macOS, ou `build.bat` no Windows.
- Bibliotecas estáticas do sistema (`libc.a`, `libstdc++.a`, `libgcc.a`)
  para gerar o compilador estático. Na maioria das distribuições Linux elas
  vêm com o pacote de desenvolvimento do GCC.

## Compilando o compilador

```sh
make
```

Isso gera o executável **`djavi`**, estaticamente linkado por padrão, junto
com as máquinas virtuais **`djavi-vm`** (dinâmica) e **`djavi-vm-static`**
(estática), ambas embutidas.

Se o seu sistema não tiver as bibliotecas estáticas, compile o compilador e
as VMs dinamicamente:

```sh
make STATIC= VM_STATIC=
```

Instalação:

```sh
sudo make install
```

### Windows (secundário)

No Windows, use o **MinGW-w64** (por exemplo via MSYS2). Com o `g++` e o
`ld` no `PATH`, basta executar:

```bat
build.bat
```

O `build.bat` compila as VMs dinâmica e estática e incorpora os bytes de
ambas ao `djavi.exe`. Os programas gerados no Windows nunca chamam `g++` na
hora de compilar; sem `--static` usam a VM dinâmica, com `--static` a VM
estática.

## Como usar

A forma de usar lembra a de um compilador tradicional:

```sh
djavi arquivo.dj -o meuprograma
```

Se não houver erros, é criado o executável `meuprograma`, **dinâmico por
padrão**. Para criar um **executável estático/monolítico** (não depende de
bibliotecas compartilhadas — ideal para reparar sistemas com bibliotecas
corrompidas):

```sh
djavi --static arquivo.dj -o meuprograma
```

### Opções

| Opção | Descrição |
| --- | --- |
| `-o <nome>` | Nome do executável de saída (padrão: nome do `.dj`). |
| `--static` | Gera a saída estática/monolítica usando a VM estática. |
| `--run` | Compila e executa em seguida. |
| `--keep` | Mantém uma cópia do bytecode em `<saída>.djbc`. |
| `--emit-bc` | Apenas gera o bytecode Djavi (não monta executável). |
| `--web <porta>` | Vira um servidor web HTTP na porta indicada, executando `index.dj` e listando o diretório atual (veja a seção "Modo web"). |
| `-h`, `--help` | Mostra a ajuda. |
| `--version` | Mostra a versão. |

O Djavi **só aceita arquivos com a extensão `.dj`**. Qualquer outro arquivo
é recusado com uma mensagem clara.

### Mensagens de erro

Os erros mostram o **arquivo**, a **linha**, a **coluna**, o trecho do código
e uma **dica** em linguagem simples, pensada para crianças e iniciantes:

```
Erro no arquivo "ola.dj" na linha 3, coluna 5:
  esperava ';' no final desta instrucao

      return 0;
      ^

Dica: Talvez tenha faltado um ';' no final da linha anterior.
```

## Um primeiro programa

```d
// ola.dj
int main() {
    writeln("Ola, Mundo! Bem-vindo ao Djavi.");
    return 0;
}
```

```sh
djavi ola.dj -o ola
./ola
```

## Guia rápido da linguagem

### Comentários

```d
// comentário de uma linha

/* comentário
   de várias linhas */

/+ comentário aninhado no estilo D +/
```

### `group`: o namespace do Djavi

No lugar de `module` do D, o Djavi usa **`group`**. Há duas formas:

```d
// Forma de arquivo: vale para o arquivo inteiro
group minha.livraria;

// Forma de bloco: cria um namespace explícito
group util {
    int soma(int a, int b) { return a + b; }
}
```

Nomes com ponto viram grupos aninhados internamente (`group a.b;` →
`a.b`). A função `main` continua sendo o ponto de entrada do programa.

### `global`: passagem por referência

No lugar de `ref` do D, o Djavi usa **`global`**. Um parâmetro marcado com
`global` é passado por referência:

```d
int somar(global int alvo, int valor) {
    alvo = alvo + valor;
    return alvo;
}

int main() {
    int x = 1;
    somar(x, 10);
    writeln(x); // 11
    return 0;
}
```

Também funciona no `foreach`:

```d
foreach (global x; numeros) {
    x = x * 2; // altera o vetor original
}
```

### `nops`: não faz nada

**`nops`** é uma instrução que não faz absolutamente nada. Serve para
preencher blocos `else` ou de tratamento de erro onde não se quer fazer nada:

```d
if (tudoCerto) {
    writeln("ok");
} else {
    nops;
}
```

### Tipos

`void`, `bool`, `char`, `byte`, `ubyte`, `short`, `ushort`, `int`, `uint`,
`long`, `ulong`, `float`, `double`, `real`, `string`, `json`, `size_t`,
`auto`.

Também existem os apelidos `int8/16/32/64`, `uint8/16/32/64`,
`float32/float64`.

O tipo `ubyte` representa um byte bruto (0 a 255). Aceita literais
hexadecimais como `0xA4` e `0xFF`, inclusive em vetores `ubyte[]`:

```d
ubyte primeiro = 0xA4;
ubyte[] bytes = [0x00, 0x7F, 0x80, 0xFF];
writeln(bytes[3]); // 255
```

`json` é um tipo textual para guardar documentos JSON. Ele aceita os mesmos
operadores e funções de `string` e costuma ser usado com `getJson`:

```d
json dados = "{\"nome\": \"Ana\"}";
writeln(dados); // {"nome": "Ana"}
```

Vetores usam `tipo[]`:

```d
int[] numeros = [10, 20, 30];
writeln(numeros.length); // 3
```

### `fifo`: buffer consumível (máx. 1024 bytes)

`fifo` guarda um texto temporário de até 1024 bytes. Ao ser **impresso** ou
**retornado**, o conteúdo é consumido e a variável fica vazia. Comparações não
consomem o conteúdo.

```d
fifo variavel = "foo 0101010101010 bar";
writeln(variavel); // foo 0101010101010 bar
writeln(variavel); // (vazio: já foi consumido)
```

Se o valor passar de 1024 bytes, o Djavi lança uma exceção com a mensagem:
`Você estorou uma varíavel fifo, ela recebeu mais do que aguenta! Trate isso!`

### `quantic`: valor ternário (true, false, all)

`quantic` é um tipo especial parecido com booleano, mas ternário: pode ser
`true`, `false` ou `all`. `all` representa os dois estados ao mesmo tempo
(como o gato de Schrödinger).

```d
quantic variavel = all;
if (variavel == true) { /* verdadeiro: all casa com true e false */ }

quantic v2 = false;
if (v2 == true) { /* falso */ }
```

`all` só pode ser atribuído a variáveis do tipo `quantic`; atribuir `all` a
`bool` gera erro. Quanto menos uma variável `quantic` é observada
(impressa/retornada/lida), mais seu valor pode variar com a entropia; quanto
mais é observada, mais tende a se estabilizar no primeiro valor observado.

### `alias`: outros nomes para tipos

`alias Nome = Tipo;` cria outro nome para um tipo, como o `typedef` do C:

```d
alias Idade = int;
Idade minhaIdade = 30;

alias Metro = Typedef!double;
Metro distancia = 100.0;

alias Segundo = Typedef!(double, 0.0, "segundo");
Segundo tempo = 2.5;
```

As formas `Typedef!Tipo` e `Typedef!(Tipo, valorPadrao, "nome")` do D são
aceitas: o tipo-base é preservado e os metadados extras são ignorados. Nesta
versão, `alias` cria nomes de tipos no escopo do módulo/group.

### Arrays associativos (mapas)

Quando um número não basta como índice, use uma chave (tipo D): `valor[chave]`.

```d
string[string] telefones = ["Bozo": "236-0873", "SAMU": "192", "Policia": "190"];
writeln(telefones["Policia"]); // 190
writeln(telefones["Bozo"]);    // 236-0873

telefones["Bombeiros"] = "193";     // insere/atualiza
writeln("SAMU" in telefones);       // true (a chave existe?)
telefones.remove("SAMU");           // remove
writeln(telefones.length);          // quantos itens
```

Se você pedir uma chave/índice que não existe, o Djavi avisa com uma exceção:
`Ei cara, você gerou um ArrayIndexOutOfBoundsException, aprenda mexer em arrays!`

### Variáveis

```d
int idade = 18;
string nome = "Ana";
double altura = 1.75;
auto copia = idade;
bool pronto = true;
```

Variáveis sem valor inicial são inicializadas com o valor padrão do tipo.

### Funções

```d
int dobro(int x) {
    return x * 2;
}

int add(int a, int b = 10) { // valor padrão
    return a + b;
}

int quadrado(int x); // protótipo
```

`main` pode receber os argumentos da linha de comando:

```d
int main(string[] args) {
    writeln("argumentos: ", args.length);
    return 0;
}
```

### Controle de fluxo

```d
if (condicao) {
    // ...
} else if (outra) {
    // ...
} else {
    nops;
}

while (condicao) { /* ... */ }

do {
    /* ... */
} while (condicao);

for (int i = 0; i < 10; i++) { /* ... */ }

foreach (item; colecao) { /* ... */ }
foreach (int item; colecao) { /* ... */ }
foreach (global item; colecao) { /* ... */ }

switch (valor) {
    case 1: {
        writeln("um");
        break;
    }
    case 2: {
        writeln("dois");
        break;
    }
    default: {
        nops;
    }
}

break;
continue;
return valor;
```

Os `case` do `switch` seguem o comportamento de D/C: sem `break`, o
controle "escorrega" para o próximo caso. Use `break` quando quiser parar.

### Verificações de segurança (`assert`)

`assert(condicao)` verifica uma condição em tempo de execução. Se ela for
falsa, o programa mostra uma mensagem clara e para, ajudando a encontrar
erros cedo:

```d
int idade = 18;
assert(idade >= 0); // se falhar, mostra o arquivo e a linha
```

### Textos e interpolação

Textos usam aspas duplas. Dentro de um texto, `{$variavel}` é trocado pelo
valor da variável:

```d
int foo = 42;
writeln("foo = {$foo}");        // foo = 42
writeln("literal: \{$foo}");    // literal: {$foo}
```

A barra invertida antes de `{` (`\{`) desliga a interpolação. Aceita-se
também expressões simples dentro das chaves, como `{$nome.length}`.

Escapes: `\n`, `\t`, `\r`, `\\`, `\"`, `\'`, `\0`.

O operador **`~`** concatena textos, como no D:

```d
string s = "Ola, " ~ nome ~ "!";
```

### Comandos internos

| Comando | Resultado |
| --- | --- |
| `__time__` | Data e hora atuais: `"dd/mm/aaaa hh:mm"`. |
| `__os__` | Nome do sistema operacional hospedeiro (`Linux`, `Windows`, ...). |
| `__cpu__` | Nome do processador hospedeiro. |
| `__file__` | Nome do arquivo `.dj` (bônus). |
| `__line__` | Linha atual no `.dj` (bônus). |
| `__me__` | Caminho absoluto do executável em execução. |

```d
writeln("Agora: ", __time__);
writeln("Sistema: ", __os__);
writeln("CPU: ", __cpu__);
writeln("Executável: ", __me__);
```

### Saída de dados

`write`, `writeln`, `print` e `println` imprimem na saída padrão, aceitando
vários argumentos:

```d
writeln("x = ", x, " e y = ", y);
```

### Entrada, imports e comandos externos

`readln()` lê uma linha da entrada padrão. Métodos e funções de texto comuns
do D estão disponíveis: `strip`, `stripLeft`, `stripRight`, `toLower`,
`toUpper`, `chomp`, `indexOf`, `lastIndexOf`, `canFind`, `replace`,
`split(delimitador)` e `substring(inicio, fim)` (intervalo inclusivo).
`toUpper`/`toLower` também podem ser usados como propriedade
(`nome.toUpper`), `length` retorna o tamanho de strings/vetores e
`count(texto, busca)` conta ocorrências. `split` devolve um `string[]`,
preservando espaços em branco como no D e no Java.

```d
string nome = readln().strip();
writeln("Olá, ", nome);

string s = "caza";
s = s.replace("caza", "casa"); // "casa"
writeln(s.indexOf("ca"));       // 0
writeln(s.lastIndexOf("a"));    // 3
writeln(s.canFind("sa"));       // true
writeln(s.substring(0, 1));     // "ca"
writeln(count("banana", "na")); // 2
writeln(s.length);              // 4

string[] partes = "maca,banana,laranja".split(",");
writeln(partes[1]);             // banana
```

Como no D e no Java, o espaço em branco ao redor de cada pedaço é preservado.
Se o texto tiver `", "` como separador, use `partes[1].strip()` para remover o
espaço extra.

`lastIndexOf` procura a última ocorrência de um caractere ou de uma
substring e devolve o índice a partir de `0`, ou `-1` quando não encontra:

```d
string ip = "255.255.255.0";
writeln(ip.lastIndexOf('.'));        // 11
string nome = "Lauro de Paula de Cintra";
writeln(nome.lastIndexOf("de"));     // 15
```

`import` aceita o estilo Java (`import java.util.*;`, `import pacote.Classe;`)
e também formas do D (`import std.stdio;`, `import io = std.stdio;`,
`import std.stdio : writeln;`). Imports que correspondem a arquivos `.dj`
locais são carregados de verdade:

```d
import lib.math;          // carrega lib/math.dj
import m = lib.math;      // alias
import lib.pacote.*;      // carrega os .dj da pasta lib/pacote
```

Cada ponto no nome do import representa uma pasta. O Djavi procura primeiro
na pasta do arquivo que contém o `import`, depois na pasta atual, em
`$DJAVI_LIBS` (quando definida), em `/usr/local/share/djavi/libs` e em
`/usr/share/djavi/libs`. Se o caminho apontar para uma pasta, todos os
arquivos `.dj` dentro dela são incorporados de uma vez:

```d
import minha.util;   // carrega minha/util/*.dj
```

Assim, `import std.stdio;` pode carregar
`/usr/share/djavi/libs/std/stdio/*.dj`. Basta instalar os arquivos de extensão
nessa pasta para que outros programas possam reutilizá-los sem copiar o
código. Imports sem arquivo local correspondente continuam aceitos como
módulos embutidos/opcionais.

`system` executa um comando no sistema operacional e devolve a saída padrão
como texto. Se o comando não existir, devolve `""` sem imprimir mensagens de
erro:

```d
string saida = system("ls -la");
writeln(saida);

string vazio = system("comando_que_nao_existe");
writeln("[", vazio, "]"); // []
```

### Conversão, strings e encerramento

```d
int numero = 90;
string s = numero.to!string;    // "90" (apenas valores numéricos)
writeln("abc".toUpper);         // "ABC"
writeln(count("banana", "na")); // 2
exit(0);                        // encerra o programa com código 0
```

### Números aleatórios: `uniform`

`uniform(x, y)` devolve um inteiro aleatório entre `x` e `y`, inclusive,
usando a entropia do sistema. Se `x` for maior que `y`, os limites são
trocados automaticamente:

```d
int dado = uniform(1, 6);   // 1, 2, 3, 4, 5 ou 6
int moeda = uniform(0, 1);  // 0 ou 1
```

### Criptografia embutida: `encrypt` e `decrypt`

`encrypt(chave, texto)` cifra um texto com AES-128 e devolve o resultado como
`ubyte[]`. `decrypt(chave, cifrado)` faz o caminho inverso e devolve o texto
original:

```d
ubyte[] cifrado = encrypt("senha12345", "No meu banco tem 5 bilhoes de dolares");
string claro = decrypt("senha12345", cifrado);
writeln(claro); // No meu banco tem 5 bilhoes de dolares
```

O Djavi usa AES-128 em modo CBC com IV aleatório e padding PKCS#7. O
`ubyte[]` devolvido por `encrypt` já inclui o IV; guarde-o inteiro para
descriptografar. A chave textual é adaptada para 16 bytes (repetida ou
truncada) para caber no AES-128. Se a chave estiver errada ou os dados
estiverem corrompidos, `decrypt` lança uma exceção. Tudo é implementado dentro
da VM, sem depender de bibliotecas externas de criptografia.

### Hash MD5: `md5`

`md5(valor)` devolve o hash MD5 do texto como 32 caracteres hexadecimais
minúsculos, exatamente como `md5()` do PHP. Funciona em qualquer programa,
não só no modo web:

```d
writeln(md5("abc")); // 900150983cd24fb0d6963f7d28e17f72
writeln(md5(""));    // d41d8cd98f00b204e9800998ecf8427e
```

### JSON remoto: `getJson`

`getJson(url, caminho)` busca um documento JSON via HTTP/HTTPS e devolve o
valor indicado pelo caminho. O caminho usa pontos para campos e `[n]` para
índices de vetores (começando em `0`). A palavra `root` representa o
documento inteiro. Escalares são devolvidos como texto puro; objetos e vetores
são devolvidos como JSON compacto.

```d
string nome = getJson("http://servidor/json", "root.nome");
string item = getJson("http://servidor/json",
                      "root.casadocom.bolsas[1].nome");

auto resposta = getJson("http://servidor/json", "root.casadocom.idade");
writeln(resposta);         // 25
writeln(resposta.status()); // 200
```

`resposta.status()` devolve o código HTTP da resposta (`200`, `404`, ...).
O status fica guardado no valor, então continua disponível depois de atribuir
o resultado a uma variável. Em `https://`, o Djavi usa o programa `curl` do
sistema para fazer a requisição.

### Ler JSON local: `getJsonLocal`

`getJsonLocal(json, caminho)` lê um valor de um JSON já guardado em variável
(ou passado direto), sem fazer HTTP. O caminho usa a mesma navegação do
`getJson`: `root` é o objeto raiz, `.` entra em campos e `[n]` acessa índices
(começando em `0`).

```d
json codigo = "{\"nome\":\"Aroldo\",\"casadocom\":{\"nome\":\"Maria Vanessa\",\"bolsas\":[{\"nome\":\"luidiviton\"},{\"nome\":\"gucci\"}]}}";
writeln(getJsonLocal(codigo, "root.nome"));                     // Aroldo
writeln(getJsonLocal(codigo, "root.casadocom.bolsas[1].nome")); // gucci
writeln(getJsonLocal("{\"nome\":\"Ricardo\",\"cor\":\"Pardo\"}", "root.cor")); // Pardo
```

JSON inválido ou caminho inexistente devolve `""`.

### Enviar JSON por POST: `putJson`

`putJson(url, codigo, status)` envia um JSON por HTTP/HTTPS usando `POST`, com
o cabeçalho `Content-Type: application/json`. É útil para webhooks e APIs.

- `url`: endpoint que vai receber o JSON (ex.: `https://api.telegram.org/bot/sendMessage`).
- `codigo`: variável/valor `json` (ou string) com o corpo a enviar.
- `status`: variável `int` passada por referência (`global`), que recebe o
  código HTTP da resposta (`200`, `400`, `401`, `403`, `404`, `429` etc.).

A função devolve o corpo da resposta como string e fecha a conexão.

```d
import std.json;

int codigo = 0;
json corpo = "{\"chat_id\": \"123456789\", \"text\": \"Teste\", \"disable_notification\": true}";
string resposta = putJson("https://api.telegram.org/bot/sendMessage", corpo, codigo);
writeln(codigo);   // 200, 401, 404...
writeln(resposta); // resposta JSON do servidor
```

Em `https://`, o Djavi usa o `curl` do sistema; em `http://` usa o cliente HTTP
embutido na VM. O status também fica disponível no valor retornado com
`.status()`.

### Arquivos: `File` e `std.file`

Operações de arquivo são embutidas e não precisam de `import`:

```d
auto arquivo = File("clientes.txt", "a");
arquivo.writeln("Mark Zbikowski");
arquivo.close();
```

Modos aceitos: `"r"`, `"w"`, `"a"`, `"r+"`, `"w+"`, `"a+"` e variantes com
`"b"`. O objeto `File` oferece `writeln`, `write`, `readln`, `readText`,
`read`, `eof`, `tell`, `seek`, `flush`, `isOpen` e `close`.

Também há funções globais no estilo `std.file`:

| Função | Uso |
| --- | --- |
| `exists`, `isFile`, `isDir` | Consultam o sistema de arquivos. |
| `getSize` | Tamanho do arquivo em bytes. |
| `readText`, `writeText`, `appendText` | Leem/escrevem texto inteiro. |
| `remove`, `rename`, `copy` | Removem, renomeiam e copiam arquivos. |
| `mkdir`, `mkdirRecurse`, `rmdir`, `rmdirRecurse` | Criam/removem pastas. |
| `getcwd`, `chdir`, `tempDir` | Pasta atual e pasta temporária. |
| `baseName`, `dirName`, `extension`, `absolutePath`, `isAbsolute` | Manipulam caminhos. |

```d
writeText("nomes.txt", "Ana\n");
appendText("nomes.txt", "Bia\n");
writeln(readText("nomes.txt").strip());
writeln(exists("nomes.txt"));
remove("nomes.txt");
```

### Arquivos de propriedades: no estilo smb.conf

Você pode ler e escrever em arquivos de propriedades assim como ocorre em Java
Digamos que o seu arquivo /etc/samba/smb.conf esteja com esse código dentro:

[sessao1]<BR/>
valor1 = nsa.gov<BR/>
valor2 = yes<BR/>
[sessao2]<BR/>
valor1 = guest<BR/>
valor2 = public<BR/>
[sessao foo]<BR/>
os name = Windows NT<BR/>

Então, considerando-se o formato acima de arquivo, para lermos a propriedade "valor1" da "sessão2" deveremos escrever o seguinte código que tornará isso possível na linguagem Djavi através da classe `Properties`:

```d
// A classe Properties leva no construtor o nome do arquivo.
Properties props = new Properties("/etc/samba/smb.conf");
// Percorre entre sessões e valores usando pontos e retorna "guest"
string valor = props.getProperty("sessao2.valor1");
// Fecha o arquivo para leitura.
props.close();
```

Caso o programador Djavi queira escrever/alterar um valor ou criá-lo, deverá usar o seguinte código levando
o trecho de arquivo /etc/samba/smb.conf acima, o codigo abaixo será:

```d
// A classe Properties leva no construtor o nome do arquivo.
Properties props = new Properties("/etc/samba/smb.conf");
//Isso modifica o valor de "os name" da "sessao foo" de "Windows NT" para "Windows NT 6.1" e salva, se não tem, cria.
props.setProperty('sessao foo'.'os name', "Windows NT 6.1");
// Fecha o arquivo
props.close();
```

Limites de segurança para escrita e leitura de arquivos de propriedades em Djavi: nome de sessão só poderá ter entre 1 e 64 caracteres, nome de propriedades só poderão ter no máximo 32 caracteres, valores
de propriedades só poderão ter no máximo 512 caracteres, tanto nome de propriedade, como nome de sessão e valores não poderão contar aspas simples e duplas nem sinais de igualdade dentro de si.



### Abrindo socket TCP simples: `TcpSocket`

`TcpSocket` é um objeto embutido. `new TcpSocket(host, porta)` apenas
configura o destino; a conexão acontece em `connect()` ou no primeiro
`send()`/`receive()`.
Veja um exemplo simples:

```d
string target = "92.118.39.248";
// Abre socket para o host alvo na porta 22
auto sock = new TcpSocket(target,22);
// Conecta
sock.connect();
// Manda o pacote
sock.send("Olá aliens!");
// Fecha a conexão
sock.close();
```

No Djavi para ter um socket server basta TcpSocket receber o primeiro construtor vazio, simples!

```d
// Monta o socket como servidor na pora 2222
auto sock = new TcpSocket("",2222);
sock.connect();

writeln("Esperando... ");

// Quando alguem envia um pacote e fecha a conexão, o pacote é retornado em resposta
auto resposta = sock.receive();

// Imprime a resposta recebida apos o cliente fechar a conexão de envio
writeln("Resposta: {$resposta}");
```



### Modo web (`--web <porta>`)

Além de gerar executáveis autocontidos, o **próprio compilador `djavi`** pode
virar um servidor de aplicações web, no estilo `python3 -m http.server` mas
executando Djavi:

```sh
djavi --web 8080
```

O servidor usa HTTP, lista o conteúdo do diretório onde foi iniciado e, quando
existe um `index.dj`, executa esse arquivo na máquina virtual a cada
requisição. Ao navegador chega **apenas o que `write`/`writeln` imprimiu**.
Arquivos `.dj` **nunca** são exibidos como texto nem podem ser baixados: um
pedido a um `.dj` sempre executa o programa; `.djbc` é bloqueado; os demais
arquivos (HTML, CSS, imagens, etc.) são servidos normalmente para o navegador
ver o conteúdo.

```d
// index.dj
void main(){
   string bozo = "Luiz Ricardo";
   writeln("<html><h1>Meu nome é {$bozo} !</h1></html>");
}
```

Pedindo `http://localhost:8080/` (com `index.dj` no diretório) o navegador
recebe somente:

```html
<html><h1>Meu nome é Luiz Ricardo !</h1></html>
```

Informações de versão: se existir um arquivo `.djavi` no diretório, o Djavi lê
**a primeira linha** e a envia como identificação do servidor (cabeçalho
`Server` e página de listagem). Sem `.djavi`, é informada a versão real do
Djavi.

Cada requisição é registrada no terminal onde o servidor roda, no formato:

```text
[200.168.17.200]: [13/12/2026 09:04:44] , "GET / HTTP/1.1" 200
```

Erros de compilação, exceções e falhas de `assert` viram uma resposta HTTP
500 amigável. A linha do código-fonte **não** aparece nessas mensagens, para
não expor `.dj`.

Métodos de teclado como `readln()` não fazem sentido no modo web: se forem
chamados, lançam a exceção
`Ops! Para a entrada no modo web apenas use funções que recebam GET e POST!`.

#### Lendo GET e POST: `webGet`

`webGet(campo)` devolve o valor de um parâmetro enviado pela URL (GET) ou por
formulário (POST). Se o campo não existir, devolve `""`.

```d
// http://servidor/index.dj?nome=carlos
void main(){
   string entrou = webGet("nome");
   writeln(entrou); // carlos
}
```

Funciona também com POST:

```html
<form action="index.dj" method="POST">
   <input type="hidden" id="usuario" name="nome2" value="Carlos">
</form>
```

```d
void main(){
   writeln(webGet("nome2")); // Carlos
}
```

#### Cookies: `setCookie` e `getCookie`

`setCookie(nome, valor, prazoSegundos)` envia ao navegador um cookie que expira
depois de `prazoSegundos` (semelhante a `setcookie` do PHP). `getCookie(nome)`
lê um cookie já enviado pelo navegador e devolve seu valor (ou `""`):

```d
void main(){
   setCookie("sessao", md5("segredo"), 3600); // vale por 1 hora
   writeln("sessao=", getCookie("sessao"));
}
```

#### Upload de arquivos: `webGetFile`

Para ler um arquivo enviado por `multipart/form-data`, use
`ubyte[] webGetFile(nomeDoCampo)`. Ele devolve os bytes brutos do arquivo
(ou um array vazio se o campo não vier):

```html
<form action="index.dj" method="post" enctype="multipart/form-data">
  <label for="arquivo">Escolha um arquivo:</label>
  <input type="file" id="arquivo" name="arquivo" required>
  <button type="submit">Enviar</button>
</form>
```

```d
void main(){
   ubyte[] dados = webGetFile("arquivo");
   if (dados.length > 0) {
       writeln("Recebi ", dados.length, " bytes.");
       // "dados" contém o conteúdo binário do arquivo, pronto para ser gravado.
   } else {
       writeln("Nenhum arquivo enviado.");
   }
}
```

O modo web é ótimo para protótipos e APIs simples: cada requisição recompila e
roda o `index.dj` em uma VM limpa (como o PHP), então não há estado global
compartilhado entre requisições.



Conexão direta com MySQL, no estilo simples do PHP (usa o cliente `mysql`/`mariadb` do sistema):

```d
auto handler = mysql_connect("javanunes.com", 3306, "root", "1234", "Automoveis");

// monta e executa a consulta
string sql = "SELECT modelo FROM Carros WHERE dono='Bill Gates'";
handler.query(sql);

// uma linha: pega os campos como array associativo (nome do campo = chave)
if (handler.lines() > 0) {
    string[string] row = handler.mysql_fetch_array();
    writeln(row["modelo"]);
}

// várias linhas? percorre com ready()
handler.query("SELECT modelo FROM Carros WHERE dono='Bill Gates'");
string[string] row;
while (handler.ready()) {
    row = handler.mysql_fetch_array();
    writeln(row["modelo"]);
}

handler.close(); // fecha a conexão e limpa a memória
```

Métodos do handler: `query(sql)`, `lines()` (linhas afetadas/retornadas, `-9` em erro), `ready()`, `mysql_fetch_array()`, `close()`. Chame `query()` antes dos outros (só `close()` pode vir antes). SQL com erro lança: `Ops! Clausula para MySQL tem erro e não segue o padrão SQL, formule melhor!`. Sem memória para o resultado: `Ops! Você não tem tanta memória para suportar o resultado requerido do banco, banco gordo demais!`.

### Threads (concorrência simples)

`Thread.sleep(ms)` pausa por milissegundos. `Thread.start(funcao(...))` roda
uma função em paralelo e devolve um handler `int`; `Thread.stop(handler)`
pede a parada e espera a thread terminar.

```d
void espera() {
    Thread.sleep(9000);
    writeln("Boa tarde!");
}

void main() {
    int h = Thread.start(espera());
    writeln("Bom dia"); // sai primeiro
    // Thread.stop(h);  // cancela, se precisar
}
```

`start` aceita chamada de função nomeada (args avaliados antes de iniciar).
A parada é cooperativa (efetiva em `sleep`/passos do bytecode); globais são
compartilhadas entre threads, sem sincronização automática.

### Variáveis de ambiente

```d
string rota = environment.get("HOME");
writeln(rota);
```

Também existem `environment.get(nome, padrao)`, `environment.has(nome)`,
`environment.set(nome, valor)` e `environment.remove(nome)`.

### Operadores

Aritméticos: `+ - * / %`
Concatenação de texto: `~`
Comparação: `== != < > <= >=`
Lógicos: `&& || !`
Bit a bit: `& | ^ ~ << >>`
Atribuição: `= += -= *= /= %= &= |= ^= <<= >>=`
Incremento/decremento: `++ --`
Ternário: `cond ? a : b`
Acesso: `obj.membro`, `vetor[indice]`

### Baixo nível (subconjunto seguro)

```d
int foo = 51;
int* pt = &foo;
writeln(*pt);   // 51
*pt = 77;
delete pt;      // invalida o alvo

hardware(0x02, "ah", 0x13); // registrador simulado (sem BIOS real na VM)

auto lib = LoadLibraryA("libc.so.6");
auto pid = lib:::getpid();  // chamada C simples (até 4 args)
delete lib;
```

Uso de ponteiro inválido/deletado gera exceção capturável com a mensagem de
segurança do Djavi.

## Documentação

- [Palavras reservadas e palavras-chave](docs/keywords.md)
- [Gramática resumida](docs/grammar.md)
- [Biblioteca embutida: arquivos, sockets, exceções, threads e baixo nível](docs/biblioteca.md)

## Exemplos

Veja a pasta [`examples/`](examples/):

- `helloworld.dj` — o primeiro programa.
- `tour.dj` — passeio pela linguagem (group, global, nops, foreach,
  interpolação e comandos internos).
- `web.dj` — aplicação web para ser servida com `djavi --web 8080`.

## Testes

```sh
make test
```

A suíte compila, executa e compara a saída de vários programas, testa imports
locais e por pasta, arquivos, exceções, variáveis de ambiente, sockets
(básico), MD5, o servidor web (`--web`), mensagens de erro, linkagem
dinâmica/estática e confirma que o Djavi funciona mesmo sem `g++`/`clang++`
disponíveis no `PATH`.

## Estrutura do projeto

```
src/
  common.hpp      definições comuns, erros amigáveis, tokens
  lexer.*         análise léxica
  ast.hpp         árvore sintática abstrata
  parser.*        análise sintática + interpolação
  bytecode.hpp    formato do bytecode e rodapé do executável
  bytegen.*       geração de bytecode
  main.cpp        interface de linha de comando
  web.*           servidor HTTP embutido (`djavi --web <porta>`)
  webapi.hpp      contexto de requisição compartilhado entre compilador e VM
vm/
  vm_main.cpp     máquina virtual embutida no compilador
examples/         programas de exemplo
tests/            casos de teste e script de testes
docs/             documentação da linguagem
```

## Anotações

O Djavi aceita anotações no estilo Java, com `@` seguido de um nome. A primeira
disponível é `@safe`, aplicada à função ou método imediatamente seguinte e com
efeito apenas nele. Ela impõe limites de segurança em operações de entrada,
rede, arquivos e strings.


## Samba (compartilhamentos Windows/Linux)

O Djavi pode navegar em compartilhamentos SMB/CIFS (Samba/Windows) pela classe
`Samba`. Ela usa o cliente `smbclient` do sistema.

```d
import std.stdio;

int main() {
    Samba smb = new Samba("192.168.1.10", "John", "12345678");
    string[] fs = smb.list("/");          // lista compartilhamentos
    writeln(fs[0]);                        // /C$
    string[] etc = smb.list("/C$/Windows/System32/Drivers/etc");
    writeln(etc[0]);                       // .../host
    smb.get("/C$/Windows/System32/Drivers/etc/host"); // baixa para o dir atual
    smb.copy("/tmp/texto.txt", "/C$/temp/");          // envia arquivo local
    smb.delete("/C$/Windows/System32/Drivers/etc/host");
    smb.close();
    return 0;
}
```

## Arquivos de propriedades: `Properties`

O Djavi lê e escreve arquivos de propriedades no estilo `/etc/samba/smb.conf`
(sessões entre `[...]` e pares `chave = valor`), inspirado no
`java.util.Properties`. O construtor recebe o caminho do arquivo (que precisa
existir e ser acessível); `getProperty()` devolve o valor (ou `""` se não
existir) e `setProperty()` altera ou cria a sessão/propriedade e salva o arquivo.

```d
import std.stdio;

int main() {
    Properties props = new Properties("/etc/samba/smb.conf");
    writeln(props.getProperty("sessao2.valor1"));          // guest
    writeln(props.getProperty("'sessao foo'.'os name'"));  // Windows NT
    props.setProperty("sessao1.valor1", "pentagon.gov");
    props.setProperty('sessao foo'.'os name', "Windows NT 6.1");
    props.close();
    return 0;
}
```

Nomes com espaços são escritos entre aspas simples, separados por ponto. Por
segurança: sessões têm de 1 a 64 caracteres, propriedades até 32 e valores até
512; aspas simples, aspas duplas e `=` são proibidos nesses textos (exceção
gerada caso contrário).

## Limitações desta versão (1.2.0)

O Djavi já é útil e gera programas reais, mas ainda é um subconjunto. Ainda
não existem, por exemplo:

- structs definidos pelo usuário;
- templates genéricos, enums e `mixin` (as formas `Typedef!` de `alias` são a
  exceção);
- múltiplos `catch` e classes de exceção personalizadas;
- ponteiros/FFI/`hardware` apenas em subconjunto seguro (sem BIOS real;
  FFI C simples, até 4 args).

Classes e interfaces definidas pelo usuário já existem (campos, métodos,
construtores `this(...)`, herança simples, `super(...)`/`super.metodo()`,
`override` e verificação de métodos de interface). Inicializadores de campo
ainda não são aplicados em tempo de execução.

O `alias` já cria nomes de tipos no escopo do módulo/group, inclusive com as
formas `Typedef!Tipo` e `Typedef!(Tipo, valorPadrao, "nome")`; aliases de
símbolos/funções ainda não existem.

`File`, `TcpSocket`, `Exception`, `MySQL`, `Samba` e `Properties` são objetos
embutidos implementados na VM, não classes genéricas da linguagem. O `import` já carrega arquivos
`.dj` e pastas inteiras, mas as construções acima precisam ser implementadas
no parser, no bytecode e na VM antes de poderem ser importadas. Elas serão
adicionadas em fases, mantendo a filosofia: código-fonte simples, executáveis
autocontidos quando desejado e portabilidade.

## Licença

Djavi é software livre, distribuído sob os termos da **GNU General Public
License versão 2 (GPLv2)**. Veja o arquivo [LICENSE](LICENSE).
