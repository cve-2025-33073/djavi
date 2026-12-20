# Djavi — Palavras reservadas

Esta página documenta as palavras reservadas da linguagem Djavi e o que cada
uma faz. O objetivo é ajudar novos programadores a adotar a linguagem e a
expandir o seu poder.

> Autor: JavaNunes Rosenberg `<javanunes@gmail.com>` — 05/12/2026 — GPLv2

## Resumo

| Palavra | Categoria | Para que serve |
| --- | --- | --- |
| `group` / `module` | namespace | Declara um grupo/namespace (`module` é aceito como sinônimo compatível com D). |
| `import` | módulos | Importa arquivos `.dj` ou pastas inteiras no estilo Java/D. |
| `alias` | tipos | Cria outro nome para um tipo, como `typedef` do C. |
| `class` | tipo | Define uma classe com campos, métodos e construtores. |
| `interface` | tipo | Define uma interface (assinaturas de métodos). |
| `new` | objeto | Cria uma instância de classe ou objeto embutido. |
| `this` | objeto | Referência ao objeto atual; `this(...)` define construtor. |
| `super` | objeto | Acessa construtor/métodos da classe base. |
| `override` | método | Indica que um método sobrescreve um método da base. |
| `@safe` | anotação | Aplica limites de segurança à função ou método seguinte. |
| `try` / `catch` / `finally` | erro | Executa código protegido, trata exceções e faz limpeza. |
| `throw` | erro | Lança um objeto `Exception`. |
| `global` | referência | Passa um parâmetro por referência (no lugar de `ref` do D). |
| `nops` | comando | Instrução que não faz nada, de propósito. |
| `if` / `else` | controle | Decisão condicional. |
| `while` | controle | Repetição enquanto a condição for verdadeira. |
| `do` / `while` | controle | Repetição que executa o corpo ao menos uma vez. |
| `for` | controle | Repetição com inicialização, condição e incremento. |
| `foreach` | controle | Percorre uma coleção (vetor, texto, etc.). |
| `switch` / `case` / `default` | controle | Escolhe um caminho entre vários valores. |
| `break` | controle | Sai imediatamente do laço ou do `switch`. |
| `continue` | controle | Vai para a próxima volta do laço. |
| `return` | controle | Encerra a função e devolve um valor. |
| `true` / `false` | valor | Literais booleanos. |
| `null` | valor | Literal nulo. |
| `auto` | tipo | Tipo deduzido automaticamente pelo compilador. |
| `fifo` | tipo | Buffer textual consumível (máx. 1024 bytes); esvazia ao imprimir/retornar. |
| `quantic` | tipo | Valor ternário (`true`, `false`, `all`) com comportamento quântico/entropia. |
| `all` | valor | Estado quântico que casa com `true` e `false` (só para `quantic`). |

## `import`

Aceita o estilo Java e as formas equivalentes do D:

```d
import java.util.*;          // Java: importa o pacote
import pacote.Classe;        // Java: importa um tipo
import std.stdio;            // D: importa um módulo embutido
import io = std.stdio;       // D: alias
import std.stdio : writeln;  // D: import seletivo
import lib.math;             // carrega lib/math.dj
import lib.pacote.*;         // carrega todos os .dj de lib/pacote
```

Cada ponto representa uma pasta. A busca começa na pasta do arquivo que
contém o `import`, depois usa a pasta atual, `$DJAVI_LIBS` (quando definida),
`/usr/local/share/djavi/libs` e `/usr/share/djavi/libs`. Se o caminho for uma
pasta, todos os arquivos `.dj` dentro dela são incorporados:

```d
import std.stdio;   // carrega std/stdio/*.dj
import minha.util;  // carrega minha/util/*.dj
```

Módulos `std.stdio` e `std.string` também disponibilizam funções embutidas
como `write`, `writeln`, `print`, `println`, `readln`, `strip`, `stripLeft`,
`stripRight`, `toLower`, `toUpper` e `chomp`. Veja
[`biblioteca.md`](biblioteca.md) para arquivos, sockets, exceções e ambiente.

## `alias`

Dá outro nome a um tipo, como o `typedef` do C:

```d
alias Idade = int;
Idade minhaIdade = 30;

alias Metro = Typedef!double;
Metro distancia = 100.0;

alias Segundo = Typedef!(double, 0.0, "segundo");
Segundo tempo = 2.5;
```

As formas `Typedef!Tipo` e `Typedef!(Tipo, valorPadrao, "nome")` do D são
aceitas; o tipo-base é preservado e os metadados extras são ignorados.
Nesta versão, `alias` cria nomes de tipos no escopo do módulo/group; aliases
de símbolos/funções ainda não existem.

## `@safe`

Anotação no estilo Java escrita antes de uma função ou método. Ela afeta
apenas a declaração imediatamente seguinte, impondo limites de segurança em
entradas, rede, arquivos e strings.

```d
@safe
void lerComCuidado() {
    writeln(readln());
}
```

## `new`

Cria os objetos embutidos `TcpSocket`, `File` e `Exception`:

```d
auto sock = new TcpSocket("exemplo.com", 6663);
auto arquivo = File("nomes.txt", "a");
auto erro = new Exception("minha mensagem");
```

## `try` / `catch` / `finally`

```d
try {
    int zero = 0;
    writeln(10 / zero);
} catch (Exception e) {
    writeln("Erro: ", e.message);
} finally {
    writeln("limpeza");
}
```

A mensagem do erro fica em `e.message`. `finally` executa também em `return`,
`break`, `continue` e quando a exceção não é capturada. O `catch` é opcional
quando existe `finally`. Apenas um `catch` por `try` é aceito.

## `throw`

```d
throw new Exception("falha proposital");
```

`throw` espera um objeto `Exception`; a mensagem pode ser lida no `catch` com
`e.message`. Um `finally` pendente executa antes da exceção continuar
subindo.

## `group` / `module`

Cria um namespace. `module` é aceito como sinônimo compatível com D.

```d
// Forma de arquivo: toda a declaração seguinte pertence ao grupo.
group minha.livraria;

int soma(int a, int b) { return a + b; }

int main() {
    writeln(soma(2, 3)); // 5
}
```

```d
// Forma de bloco: cria um namespace explícito.
group util {
    int dobro(int x) { return x * 2; }
}
```

- Nomes com ponto (`a.b.c`) viram namespaces aninhados.
- `main` é sempre colocada no escopo global para o sistema operacional
  conseguir iniciar o programa.

## `global`

Substitui o `ref` do D. Um parâmetro `global` é passado por referência:
a função recebe a própria variável original, e não uma cópia.

```d
void incrementa(global int x) {
    x = x + 1;
}

int main() {
    int n = 5;
    incrementa(n);
    writeln(n); // 6
    return 0;
}
```

Também pode ser usado no `foreach`, para alterar os itens do vetor:

```d
int[] v = [1, 2, 3];
foreach (global x; v) x = x * 10; // v agora é [10, 20, 30]
```

## `nops`

Instrução que não faz nada. É útil em blocos `else` ou de tratamento de erro
onde o programador não quer exibir nem fazer nada.

```d
if (deuCerto) {
    writeln("tudo bem");
} else {
    nops; // nada a fazer aqui
}
```

## `if` / `else`

```d
if (x > 0) {
    writeln("positivo");
} else if (x < 0) {
    writeln("negativo");
} else {
    writeln("zero");
}
```

## `while`

```d
int i = 0;
while (i < 3) {
    writeln(i);
    i++;
}
```

## `for`

```d
for (int i = 0; i < 10; i++) {
    writeln(i);
}
```

## `foreach`

Percorre uma coleção. Pode ou não declarar o tipo e pode usar `global`.

```d
int[] numeros = [10, 20, 30];

foreach (n; numeros) {
    writeln(n);
}

foreach (int n; numeros) {   // tipo explícito
    writeln(n);
}

foreach (global n; numeros) { // por referência
    n = n + 1;
}
```

## `do` / `while`

Executa o corpo pelo menos uma vez e repete enquanto a condição for verdadeira.

```d
int i = 0;
do {
    writeln(i);
    i++;
} while (i < 3);
```

## `switch` / `case` / `default`

Escolhe um caminho entre vários valores. Sem `break`, o controle passa para o
próximo `case`.

```d
switch (opcao) {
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
```

## `assert` (verificação de segurança)

`assert(condicao)` confere uma condição em tempo de execução. Se falhar, o
programa mostra o arquivo e a linha, e para.

```d
assert(idade >= 0);
```

## `break` e `continue`

```d
foreach (n; numeros) {
    if (n == 20) break;      // para o laço
    if (n == 10) continue;   // pula para a próxima volta
    writeln(n);
}
```

## `return`

Encerra a função. Em funções que devolvem valor, `return expr;` devolve esse
valor. Em funções `void`, use `return;`.

```d
int quadrado(int x) {
    return x * x;
}
```

## `true`, `false`, `null`

```d
bool ok = true;
bool errado = false;
string vazio = null; // valor nulo
```

## Comandos internos (não são variáveis)

Estes nomes especiais são reconhecidos pelo compilador e produzem valores:

| Comando | Tipo | Valor |
| --- | --- | --- |
| `__time__` | `string` | Data/hora atual `dd/mm/aaaa hh:mm`. |
| `__os__` | `string` | Nome do sistema operacional hospedeiro. |
| `__cpu__` | `string` | Nome do processador hospedeiro. |
| `__file__` | `string` | Nome do arquivo `.dj`. |
| `__line__` | inteiro | Número da linha atual no `.dj`. |
| `__me__` | `string` | Caminho absoluto do executável em execução. |

```d
writeln("Agora: ", __time__);
writeln("Sistema: ", __os__);
writeln("CPU: ", __cpu__);
writeln("Executável: ", __me__);
```

## Tipos reservados

`void`, `bool`, `char`, `byte`, `ubyte`, `short`, `ushort`, `int`, `uint`,
`long`, `ulong`, `float`, `double`, `real`, `string`, `json`, `size_t`,
`auto`.

Apelidos: `int8`, `int16`, `int32`, `int64`, `uint8`, `uint16`, `uint32`,
`uint64`, `float32`, `float64`.

`ubyte` representa um byte bruto de 0 a 255 e aceita literais hexadecimais,
inclusive em vetores `ubyte[]`:

```d
ubyte a = 0xA4;
ubyte[] bytes = [0x00, 0x7F, 0x80, 0xFF];
```

## Interpolação de texto

Dentro de um texto entre aspas duplas, `{$nome}` é substituído pelo valor da
variável. Para imprimir literalmente, escape com barra invertida: `\{$nome}`.

```d
int idade = 10;
writeln("idade: {$idade}");     // idade: 10
writeln("literal: \{$idade}");  // literal: {$idade}
```

## Saída padrão

`write`, `writeln`, `print` e `println` são funções prontas para imprimir:

```d
write("a", "b");     // ab (sem quebra de linha)
writeln("a", "b");   // ab\n
```

## Entrada, texto e comandos externos

`readln()` lê uma linha da entrada padrão. `strip`, `stripLeft`, `stripRight`,
`toLower`, `toUpper` e `chomp` funcionam como funções ou como métodos.
`indexOf`, `lastIndexOf`, `canFind`, `replace`, `split` e `substring` também
estão disponíveis:

```d
string nome = readln().strip();
writeln(nome.toUpper());
writeln("255.255.255.0".lastIndexOf('.')); // 11
string[] partes = "maca,banana".split(",");
writeln(partes[1]); // banana
```

`uniform(x, y)` devolve um inteiro aleatório entre `x` e `y`, inclusive.
`encrypt(chave, texto)` devolve um `ubyte[]` cifrado com AES-128 e
`decrypt(chave, cifrado)` devolve o texto original:

```d
int dado = uniform(1, 6);
ubyte[] cifrado = encrypt("senha12345", "texto secreto");
string claro = decrypt("senha12345", cifrado);
```

`md5(valor)` devolve o hash MD5 do texto como 32 caracteres hexadecimais,
igual ao `md5()` do PHP:

```d
writeln(md5("abc")); // 900150983cd24fb0d6963f7d28e17f72
```

`system` executa um comando do sistema operacional e devolve sua saída padrão
como texto. Se o comando não existir, devolve `""` sem imprimir erros:

```d
string saida = system("echo ola");
writeln(saida.strip());
```

`getJson(url, caminho)` consulta um JSON remoto e devolve o valor indicado
pelo caminho (`root.campo[0]`). O valor guarda o código HTTP, consultável com
`.status()`:

```d
string nome = getJson("http://servidor/json", "root.nome");
auto idade = getJson("http://servidor/json", "root.idade");
writeln(nome, " ", idade.status());
```

## Modo web (`djavi --web <porta>`)

O compilador pode virar um servidor HTTP que lista o diretório atual e executa
`index.dj` (ou outro `.dj` pedido) na VM. Ao navegador só chega o que
`write`/`writeln` imprimir; o código `.dj` nunca é servido. Funções exclusivas
do modo web:

| Função | Para que serve |
| --- | --- |
| `webGet(campo)` | Valor de um campo GET (URL) ou POST (formulário), ou `""`. |
| `setCookie(nome, valor, prazoSegundos)` | Envia um cookie com validade em segundos. |
| `getCookie(nome)` | Lê o valor de um cookie enviado pelo navegador. |
| `webGetFile(campo)` | `ubyte[]` com o conteúdo de um arquivo enviado por upload. |

```d
void main(){
   setCookie("sessao", md5("segredo"), 3600);
   string nome = webGet("nome");
   writeln("<h1>Ola {$nome}</h1>");
}
```

`readln()` no modo web lança
`Ops! Para a entrada no modo web apenas use funções que recebam GET e POST!`.

## Operadores

`+ - * / %` · `~` (concatena textos) · `== != < > <= >=` ·
`&& || !` · `& | ^ ~ << >>` · `= += -= *= /= %= &= |= ^= <<= >>=` ·
`++ --` · `? :` · `.` · `[]`

## Vocabulário reservado de D reconhecido

O lexer/parser reconhece o vocabulário reservado de D. Quando um recurso ainda
não tem implementação, o Djavi gera um erro explícito em vez de tratar a
palavra como um identificador comum. Exceções já implementadas nesta lista:
`alias` (apenas nomes de tipos, no escopo do módulo/group).

`abstract`, `alias`, `align`, `asm`, `assert`, `auto`, `body`, `bool`,
`break`, `byte`, `case`, `cast`, `catch`, `cdouble`, `cent`, `cfloat`,
`char`, `class`, `const`, `continue`, `creal`, `dchar`, `debug`, `default`,
`delegate`, `delete`, `deprecated`, `do`, `double`, `else`, `enum`, `export`,
`extern`, `false`, `final`, `finally`, `float`, `for`, `foreach`,
`foreach_reverse`, `function`, `goto`, `idouble`, `if`, `ifloat`, `immutable`,
`import`, `in`, `inout`, `int`, `interface`, `invariant`, `ireal`, `is`,
`lazy`, `long`, `macro`, `mixin`, `module`, `new`, `nothrow`, `null`, `out`,
`override`, `package`, `pragma`, `private`, `protected`, `public`, `pure`,
`real`, `ref`, `return`, `scope`, `shared`, `short`, `static`, `struct`,
`super`, `switch`, `synchronized`, `template`, `this`, `throw`, `true`, `try`,
`typeid`, `typeof`, `ubyte`, `ucent`, `uint`, `ulong`, `union`, `unittest`,
`ushort`, `version`, `void`, `wchar`, `while`, `with`, `__FILE__`,
`__FILE_FULL_PATH__`, `__MODULE__`, `__LINE__`, `__FUNCTION__`,
`__PRETTY_FUNCTION__`, `__traits`, `__gshared`, `__vector`, `__parameters`,
`__DATE__`, `__TIME__`, `__TIMESTAMP__`, `__VENDOR__`, `__VERSION__`,
`__EOF__`.
