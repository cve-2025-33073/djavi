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

printf 'class Pessoa {}\nint main() { return 0; }\n' >"$OUT/classe_d.dj"
expect_error "palavra reservada D reconhecida com erro claro" \
    "$DJAVI" "$OUT/classe_d.dj" -o "$OUT/x"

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

echo
echo "Resultado: $pass passaram, $fail falharam."
if [ "$fail" -ne 0 ]; then
    exit 1
fi
exit 0
