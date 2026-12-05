# Shell Words

Words are one of the most fundamental building blocks of a shell language and
they are can be deceptively complex. The most important thing to know is that
each word is made up of `N` quoted segments. For example you could have the
double quoted text `foo` followed by the single quoted text `bar` followed by the
unquoted text `baz`.

```sh
"foo"'bar'baz
```

Seashell interprets this as a single word while storing the quote information
of each quoted segment for future expansion.

## Quote level

Quote level effects various things including globbing, variable expansion, and
special character recognition.

```sh
$ echo *.txt
foo.txt bar.txt
echo '*'.txt
*.txt
```

A useful thing to remember is that single quotes disable all special
processing. The text within single quotes is always interpreted literally by
the shell. This is useful if you are passing an argument to a program that has
its own special character processing such as printf.

```sh
$ printf %s\n foo # '\' is interpreted as an escape
foon%
$ printf '%s\n' foo
foo
```

Double quotes are a middle ground. They disable some processing but still
preform others. For example, variable and command substitution are preformed
within double quotes.

```sh
$ set foo bar
$ echo "$foo"
bar
$ echo "$(echo baz)"
baz
```

Unquoted text participates in all of the special processing as double quotes
while additionally participating in globbing

## Reserved Words

Seashell implements things like compound commands and control structures which
require special keywords. Seashell could implement each of these as a top level
lexical token but that can quickly become unwieldly. Consider someone wanting
to run echo The tides wait for no one.

That should be fine right? But wait, Seashell implements a for loop and that’s
an unquoted for in the argument list. If Seashell treated it as a lexical token
then this would be a syntax error. You would have to do something ugly like
escape it or quote it.

This is the reason for reserved words. Instead of making every keyword a
lexical token, all words are parsed normally and then evaluated at the syntatic
layer. If an unquoted for appears in command position it can be treated as the
beginning of a for loop but your echo statement can remain without escapes.

```sh
$ for ...  # interpreted as a for loop
$ echo for # not in command posistion so just a word
```
