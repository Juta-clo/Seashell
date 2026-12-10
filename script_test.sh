#!/bin/sh

xmake -q || exit 1

cleanup() {
    rm -f "$tmpfile"
    rm -f "$valfile"
}

fail() {
    printf '%s\n' "$1"
    exit 1
}

trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 131' QUIT
trap 'exit 143' TERM

tmpfile="$(mktemp)" || { echo "mktemp failed"; fail; }
valfile="$(mktemp)" || { echo "mktemp failed"; fail; }
alias val="valgrind --leak-check=full --error-exitcode=99 \
    --log-file=\"$valfile\""

printf 'SCRIPT TESTS: '

for testfile in ./test/script/*.test; do
    name=${testfile##*/}
    name=${name%.test}
    expected=${testfile%.test}.expected

    [ -f "$testfile" ] || continue

    if [ "$1" = "-m" ]; then
        val ./sea --clean -C 'ulimit -t 5' "$testfile" >"$tmpfile" 2>&1 || {
            exit_status=$?
            if [ $exit_status = 99 ]; then
                fail "$(cat "$valfile")"
            else
                fail "seashell exited with $exit_status"
            fi
        }
    else
        ./sea --clean -C 'ulimit -t 5' "$testfile" >"$tmpfile" 2>&1 || {
            echo ": unexpected exit status: $?"
            fail "$(cat "$tmpfile")"
        }
    fi

    delta --paging=never "$expected" "$tmpfile" || {
        fail "$(printf '\n\033[31mFAIL\033[0m: %s\n' "$name")"
    }

    printf $name' '
done

printf '\n\033[42mOK\033[0m\n'

exit 0
