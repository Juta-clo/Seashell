# Coming from a POSIX shell?

**Note:** This page is a work in progress.

---

One of the main ways Sea script differs from POSIX is the consistent use of
brace delimited bodies for compound commands. There is no need to remember
backward keyword delimiters or special reserved words (don't get me started on
the POSIX switch statement). If you are familiar with a brace delimited
programming language like Rust or C then it should be quite familiar.

```sh
if true {
    ...
}

while true {
    ...
}

for i in a b c {
    ...
}

foo() {
    ...
}
```

As a result of the consistent use of `{` and `}` they were chosen to not be
reserved words but first class lexical tokens. That allows ommision of a
terminating semicolon as well as white space separating the first word from the
opening brace or the last word from the closing brace.

```sh
# this is ok; in a POSIX shell '{echo' is treated as a single word
{echo hello from a brace group!}
```

Seashell does not support `${VAR}` style variable expansion. This is instead
interpreted as a main shell command substitution, similar to Bash's `${ cmd;
}`. Also due to seashell not supporting `${VAR}` a space after `${` as with
bash is not necessary.

Like fish there is no special variable asignemnt syntax. simply use the `set`
builtin which expects two [shell words](shell_words.md) for the name and value.

```sh
set foo bar # sets foo to 'bar'
```
