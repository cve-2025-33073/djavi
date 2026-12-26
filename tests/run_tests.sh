#!/usr/bin/env bash
# ============================================================================
#  Djavi - suite de testes
#  Autor: JavaNunes Rosenberg <javanunes@gmail.com> - 05/12/2026 - GPLv2
#
#  Compila cada caso em tests/cases/*.dj, executa e compara com o arquivo
#  .out correspondente. Tambem testa mensagens de erro, o modo --static e a
#  compilacao sem nenhum compilador externo no PATH.
# ============================================================================
set -u

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DJAVI="$ROOT/djavi"
OUT="$ROOT/tests/out"
mkdir -p "$OUT"
export DJAVI_LIBS="$ROOT/tests/libs${DJAVI_LIBS:+:$DJAVI_LIBS}"

pass=0
fail=0

if [ ! -x "$DJAVI" ]; then
    echo "Erro: o compilador '$DJAVI' nao foi encontrado. Rode 'make' antes."
    exit 1
fi

echo "== Testes de compilacao e execucao =="
for src in "$ROOT"/tests/cases/*.dj; do
    name="$(basename "$src" .dj)"
    bin="$OUT/$name"
    expected="$ROOT/tests/cases/$name.out"

    if ! "$DJAVI" "$src" -o "$bin" >"$OUT/$name.build.log" 2>&1; then
        echo "FALHOU (compilacao): $name"
        cat "$OUT/$name.build.log"
        fail=$((fail + 1))
        continue
    fi

    actual="$OUT/$name.actual"
    if ! "$bin" >"$actual" 2>&1; then
        echo "FALHOU (execucao): $name"
        fail=$((fail + 1))
        continue
    fi

    if diff -u "$expected" "$actual" >"$OUT/$name.diff"; then
        echo "  ok: $name"
        pass=$((pass + 1))
    else
        echo "FALHOU (saida diferente): $name"
        cat "$OUT/$name.diff"
        fail=$((fail + 1))
    fi
done

echo "== Testes de mensagens de erro =="

expect_error() {
    desc="$1"
    shift
    if "$@" >/dev/null 2>"$OUT/last_error.log"; then
        echo "  FALHOU (deveria dar erro): $desc"
        fail=$((fail + 1))
    else
        echo "  ok (erro esperado): $desc"
        pass=$((pass + 1))
    fi
}

echo 'int main() { return 0; }' >"$OUT/arquivo.txt"
expect_error "arquivo sem extensao .dj" "$DJAVI" "$OUT/arquivo.txt" -o "$OUT/x"

printf 'int main() {\n    writeln("oi")\n    return 0;\n}\n' >"$OUT/sem_ponto_virgula.dj"
expect_error "falta de ponto e virgula" "$DJAVI" "$OUT/sem_ponto_virgula.dj" -o "$OUT/x"

printf 'int main() {\n    string s = "sem fim;\n}\n' >"$OUT/texto_aberto.dj"
expect_error "texto sem aspas de fechamento" "$DJAVI" "$OUT/texto_aberto.dj" -o "$OUT/x"

printf 'int main() {\n    writeln("{$foo");\n}\n' >"$OUT/interp_aberta.dj"
expect_error "interpolacao sem fechar" "$DJAVI" "$OUT/interp_aberta.dj" -o "$OUT/x"

printf 'struct Pessoa { int x; }\nint main() { return 0; }\n' >"$OUT/struct_d.dj"
expect_error "palavra reservada D reconhecida com erro claro" \
    "$DJAVI" "$OUT/struct_d.dj" -o "$OUT/x"

printf '@safe2\nint main() { return 0; }\n' >"$OUT/anotacao_numero.dj"
expect_error "nome de anotacao com numero" \
    "$DJAVI" "$OUT/anotacao_numero.dj" -o "$OUT/x"

printf '@foo\nint main() { return 0; }\n' >"$OUT/anotacao_desconhecida.dj"
expect_error "anotacao desconhecida" \
    "$DJAVI" "$OUT/anotacao_desconhecida.dj" -o "$OUT/x"

printf 'int foo() {\n    int i = 1;\n    nops;\n}\nint main() { return 0; }\n' >"$OUT/sem_return.dj"
expect_error "funcao com retorno declarado sem return" \
    "$DJAVI" "$OUT/sem_return.dj" -o "$OUT/x"
if grep -qF "O método específico foi projetado para retornar alguma coisa e você não o fez retornar!" "$OUT/last_error.log"; then
    echo "  ok: mensagem exata de return ausente"
    pass=$((pass + 1))
else
    echo "  FALHOU: mensagem de return ausente diferente"
    cat "$OUT/last_error.log"
    fail=$((fail + 1))
fi

printf 'int main() {\n    string nome = "";\n    nome == "Ricardo";\n    return 0;\n}\n' >"$OUT/comparacao_atribuicao.dj"
expect_error "comparacao usada como atribuicao" \
    "$DJAVI" "$OUT/comparacao_atribuicao.dj" -o "$OUT/x"

echo "== Testes de linkagem dinamica/estatica =="
if "$DJAVI" "$ROOT/tests/cases/hello.dj" -o "$OUT/hello_dynamic" \
    >"$OUT/dynamic.log" 2>&1; then
    if "$OUT/hello_dynamic" | grep -q "Ola, Mundo!" &&
        file "$OUT/hello_dynamic" | grep -q "dynamically linked"; then
        echo "  ok: padrao gera executavel dinamico e executa"
        pass=$((pass + 1))
    else
        echo "  FALHOU: padrao nao gerou um executavel dinamico correto"
        fail=$((fail + 1))
    fi
else
    echo "  FALHOU: padrao nao conseguiu compilar"
    cat "$OUT/dynamic.log"
    fail=$((fail + 1))
fi

if "$DJAVI" "$ROOT/tests/cases/hello.dj" --static -o "$OUT/hello_static" \
    >"$OUT/static.log" 2>&1; then
    if "$OUT/hello_static" | grep -q "Ola, Mundo!" &&
        file "$OUT/hello_static" | grep -q "statically linked"; then
        echo "  ok: --static gera executavel estatico e executa"
        pass=$((pass + 1))
    else
        echo "  FALHOU: --static gerou binario, mas a saida/linkagem esta errada"
        fail=$((fail + 1))
    fi
else
    echo "  FALHOU: --static nao conseguiu compilar"
    cat "$OUT/static.log"
    fail=$((fail + 1))
fi

echo "== Teste sem compilador externo =="
no_compiler="$OUT/sem_compilador"
if env -i PATH=/nonexistent "$DJAVI" "$ROOT/tests/cases/hello.dj" \
    -o "$no_compiler" >"$OUT/no_compiler.log" 2>&1; then
    if "$no_compiler" | grep -q "Ola, Mundo!"; then
        echo "  ok: compila e executa sem g++/clang++ no PATH"
        pass=$((pass + 1))
    else
        echo "  FALHOU: executavel gerado sem compilador, mas a saida esta errada"
        fail=$((fail + 1))
    fi
else
    echo "  FALHOU: o Djavi ainda depende de um compilador externo"
    cat "$OUT/no_compiler.log"
    fail=$((fail + 1))
fi

echo "== Teste do servidor web (--web) =="
webdir="$OUT/web"
rm -rf "$webdir"
mkdir -p "$webdir"
cat >"$webdir/index.dj" <<'DJDOC'
void main(){
    setCookie("sessao", "abc123", 60);
    writeln("Ola web ", webGet("nome"));
    ubyte[] dados = webGetFile("arquivo");
    writeln("bytes ", dados.length);
}
DJDOC
printf 'Servidor de teste 0.9.0\n' >"$webdir/.djavi"
printf 'ESTATICO' >"$webdir/arquivo.txt"
printf 'nao exponha' >"$webdir/segredo.djbc"
webport=58291
( cd "$webdir" && exec "$DJAVI" --web "$webport" >"$OUT/web_server.log" 2>&1 ) &
webpid=$!
webok=1
sleep 0.5

http_req() {
    { exec 7<>"/dev/tcp/127.0.0.1/$webport"; } 2>/dev/null || return 1
    printf '%s' "$1" >&7
    cat <&7
    exec 7>&- 7<&-
}

get_req() {
    local request
    printf -v request 'GET %s HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n' "$1"
    http_req "$request"
}

boundary="----djaviboundary"
mpbody="$(printf -- '--%s\r\nContent-Disposition: form-data; name="nome"\r\n\r\ncarlos\r\n--%s\r\nContent-Disposition: form-data; name="arquivo"; filename="a.txt"\r\nContent-Type: text/plain\r\n\r\nDjavi\r\n--%s--\r\n' "$boundary" "$boundary" "$boundary")"
mplen=$(printf '%s' "$mpbody" | wc -c | tr -d '[:space:]')

resp_index=""
for _ in 1 2 3 4 5 6 7 8 9 10; do
    resp_index="$(get_req '/index.dj?nome=carlos')" && break
    sleep 0.3
done
case "$resp_index" in
    *"Ola web carlos"*) ;;
    *) webok=0 ;;
esac
case "$resp_index" in
    *"Set-Cookie: sessao=abc123"*) ;;
    *) webok=0 ;;
esac

post_req=
printf -v post_req 'POST /index.dj HTTP/1.1\r\nHost: localhost\r\nContent-Type: multipart/form-data; boundary=%s\r\nContent-Length: %s\r\nConnection: close\r\n\r\n%s' "$boundary" "$mplen" "$mpbody"
resp_upload="$(http_req "$post_req")"
case "$resp_upload" in
    *"Ola web carlos"*"bytes 5"*) ;;
    *) webok=0 ;;
esac

resp_static="$(get_req '/arquivo.txt')"
case "$resp_static" in
    *ESTATICO*) ;;
    *) webok=0 ;;
esac

resp_block="$(get_req '/segredo.djbc')"
case "$resp_block" in
    *"403 Forbidden"*) ;;
    *) webok=0 ;;
esac

kill "$webpid" 2>/dev/null
wait "$webpid" 2>/dev/null
if [ "$webok" -eq 1 ]; then
    echo "  ok: --web executa index.dj, cookies, upload, estaticos e bloqueia .djbc"
    pass=$((pass + 1))
else
    echo "  FALHOU: --web nao respondeu como esperado"
    cat "$OUT/web_server.log" 2>/dev/null
    fail=$((fail + 1))
fi

echo
echo "Resultado: $pass passaram, $fail falharam."
if [ "$fail" -ne 0 ]; then
    exit 1
fi
exit 0
