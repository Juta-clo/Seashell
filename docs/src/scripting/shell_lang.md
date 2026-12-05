# Shell Language

**Note:** This chapter is a work in progress.

---

Seashell takes inspiration from many different shells and programming languages
such as Fish, zsh, and C.

The goal is to implement a simple and intuitive language while maintaing the
composable execution semantics of tranditional Unix shells.

Like many shells Seashell uses the exit status of programs as the main
conditional evaluator across all of its control structures.

```sh
# The exit status of 'true' is used as the condition
if true {
    echo foo;
}
```

<small>**Note:** Newlines are treated identically to white space. There is no
conditional interpretation, so semicolons are usually explicitly required, even
in scripts.</small>
