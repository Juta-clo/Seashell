# Commands

## Subshells and Bracegroups

A subshell does what you expect and executes its list in a separate execution
environment than the interactive shell. Consequently any environment changes
you make will not persist once you return to the interactive shell, such as
variable asignments, working directory changes, etc.

```sh
$ (cd /tmp; pwd); pwd
/tmp
/original/dir
```

A bracegroup is functionally identicle to a subshell except for the fact that its execution runs in the interactive shell potentially affecting its environment.

```sh
$ {cd /tmp; pwd}; pwd
/tmp
/tmp
```

This pattern will be useful to remember as it is consistent across all of Seashell compound commands. If you see a list enclosed within braces, it executes in the interactive shell. If it’s enclosed in parenthesis then it executes in a subshell.

```sh
cat $(echo /tmp/foo) # subshell capture
cat ${echo /tmp/bar} # mainshell capture
```
