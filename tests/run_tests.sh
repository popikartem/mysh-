#!/usr/bin/env bash
set -u

MYSH="${1:-./mysh}"
TMPDIR="$(mktemp -d)"
trap 'rm -rf "$TMPDIR"' EXIT

PASS=0
FAIL=0

assert_eq() {
    local name="$1"
    local expected="$2"
    local actual="$3"
    if [ "$expected" = "$actual" ]; then
        echo "[PASS] $name"
        PASS=$((PASS + 1))
    else
        echo "[FAIL] $name"
        echo "  Expected: $(printf '%q' "$expected")"
        echo "  Actual:   $(printf '%q' "$actual")"
        FAIL=$((FAIL + 1))
    fi
}

assert_status() {
    local name="$1"
    local expected="$2"
    local actual="$3"
    if [ "$expected" -eq "$actual" ]; then
        echo "[PASS] $name (status=$actual)"
        PASS=$((PASS + 1))
    else
        echo "[FAIL] $name: expected status $expected, got $actual"
        FAIL=$((FAIL + 1))
    fi
}

# 1. Базовые внешние команды и echo
out="$("$MYSH" -c 'echo hello world')"
assert_eq "echo basic" "hello world" "$out"

out="$("$MYSH" -c 'echo -n no_newline')"
assert_eq "echo -n" "no_newline" "$out"

# 2. Кавычки и экранирование
out="$("$MYSH" -c 'echo "a   b" '\''c   d'\'' e\ f')"
assert_eq "quotes and escapes" "a   b c   d e f" "$out"

# 3. Перенаправления (<, >, >>, включая префиксное)
"$MYSH" -c "> $TMPDIR/out.txt echo first"
"$MYSH" -c "echo second >> $TMPDIR/out.txt"
out="$("$MYSH" -c "cat < $TMPDIR/out.txt")"
assert_eq "redirections <, >, >>" $'first\nsecond' "$out"

# Ошибка перенаправления
"$MYSH" -c "cat < $TMPDIR/nonexistent_file_xyz" 2>/dev/null
assert_status "redir error status" 1 "$?"

# 4. Конвейеры (pipe)
out="$("$MYSH" -c 'printf "b\na\nc\n" | sort | tr a-z A-Z')"
assert_eq "multi-stage pipeline" $'A\nB\nC' "$out"

# Код возврата конвейера = код последней команды
"$MYSH" -c 'true | false'
assert_status "pipeline exit status false" 1 "$?"

"$MYSH" -c 'false | true'
assert_status "pipeline exit status true" 0 "$?"

# 5. Списки команд (;, &&, ||, &)
out="$("$MYSH" -c 'true && echo yes || echo no')"
assert_eq "and_or success" "yes" "$out"

out="$("$MYSH" -c 'false && echo yes || echo no')"
assert_eq "and_or failure" "no" "$out"

out="$("$MYSH" -c 'echo one; echo two;')"
assert_eq "semicolon list" $'one\ntwo' "$out"

# 6. Подоболочки (subshell)
out="$("$MYSH" -c "(cd /tmp && pwd); pwd")"
expected_pwd="$(pwd)"
assert_eq "subshell isolation" $'/tmp\n'"$expected_pwd" "$out"

# 7. Встроенные команды (cd, pwd, exit, help)
"$MYSH" -c 'exit 42'
assert_status "exit code" 42 "$?"

out="$("$MYSH" -c 'cd /tmp && pwd')"
assert_eq "cd and pwd" "/tmp" "$out"

# 8. Фоновое выполнение и wait
"$MYSH" -c 'sleep 0.1 & wait' >/dev/null
assert_status "background & and wait" 0 "$?"

# 9. Неподдерживаемые конструкции (ошибка синтаксиса, отсутствие частичного исполнения)
"$MYSH" -c 'cat << EOF' 2>/dev/null
assert_status "reject heredoc" 2 "$?"

"$MYSH" -c 'echo ok &> /dev/null' 2>/dev/null
assert_status "reject &>" 2 "$?"

# 10. Режимы --dump-tokens и --dump-ast
tok_out="$("$MYSH" --dump-tokens -c 'echo hi | wc -l')"
if echo "$tok_out" | grep -q "PIPE"; then
    echo "[PASS] --dump-tokens"
    PASS=$((PASS + 1))
else
    echo "[FAIL] --dump-tokens"
    FAIL=$((FAIL + 1))
fi

ast_out="$("$MYSH" --dump-ast -c 'echo hi | wc -l')"
if echo "$ast_out" | grep -q "Pipeline(2)"; then
    echo "[PASS] --dump-ast"
    PASS=$((PASS + 1))
else
    echo "[FAIL] --dump-ast"
    FAIL=$((FAIL + 1))
fi

echo "--------------------------------------"
echo "Passed: $PASS, Failed: $FAIL"
[ "$FAIL" -eq 0 ]
