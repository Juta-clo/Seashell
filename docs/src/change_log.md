# Change Log

This file includes release logs as well as items not yet completed and features
anticipated for future releases. Probably should refactor the todo stuff out
eventaully.

---

### Scratch

- Xmake completion integration
- Test harness should optionally ignore text with shadow attributes
- Make () and {} consistent accross subs and funcs and other compounds
- `bashbug`, `$(sleep 100) | echo foo` then C-c
- Look into the `val_sigtstp_bug.c` repro
- Allow empty functions, loops, if, etc?
- Write man page documentation once features start stabilizing
- Should we add coprocesses? Looks pretty cool
- Should we implement process groups as a doubly linked list with the process
  group leader as the sentinal? Seems to fit the domain particularly well. A
  process group leader is just another process, but with the unique
  characteristic that pgid == pgrp.
- Pty harness nvim-dap attach to process mode? (`--debug-attach`)
- Remove redundant pview structure?
- Preformance tests for input subsystem and interpretor
- Remove any quadratic time algorithms
- Detailed parse erorr diagnostics
- Allow recursive alias expansion (-g flag)
- Switch to libghostty-vt, stable api! [grid traversal example](lib.ghostty.org/vt/c-vt-grid-traverse_2src_2main_8c-example.html)
- Use `let` instead of set, reduce negative POSIX knowledge transfer
- Try to abide by 0 negative knowledge transfer from posix shells?
- How shall we implement fuzz testing?

### 0.5.0 - Input

- [ ] Unicode handling and rendering (*See 2026-10-14 and 2026-10-13*)
- [ ] Buffer abstraction; store raw utf8 bytes, then decode on the fly?
- [ ] Maintain smarter understanding of if a redraw is necessary
- [ ] Text editor builtin using shared buffer abstraction
- [ ] Real multi-line editing
- [ ] Syntax highlighting and completion for cmd/proc substitution
- [ ] Many more Vim features and `bind` builtin

### 0.4.0 - Builtins

- [ ] Add `type`, `string`, `echo`, `pwd`, and `expr`
- [ ] Flesh out existing builtins, adding missing options and functionality
- [ ] `umask` should accept symbolic input not just output it
- [ ] `cd` should support a saved last current working directory
- [ ] Active job concept for job control builtins

### 0.3.0 - Portability

- [ ] Make `sea`, `Printty` and tests ISO C99 + POSIX.1-2008 portable
- [ ] Remove `Printty`s `unibilium` dependency by passing sequence data
- [ ] Remove the `Linc` dependency
- [ ] `args.c` can be implemented inside `sea` then exposed as a builtin

### 0.2.0 Language

This release focuses on the native Seashell scripting language, core execution
semantics, and an initial implementation of interactive features like syntax
highlighting and persistent history.

**WIP**

- [ ] Recursively parse command/proc substitutions?
- [ ] Parser owns error tokens?
- [ ] Parser owns lex toks; can parse after error; parse one top level list;
      terporarily remove input modules parser knowledge
- [ ] Parse code line by line, not file by file so aliases on diff lines work
- [ ] Make parser report the line when a syntax error is detected
- [ ] Newlines should contexually replace semicolons
- [ ] Traps (atexit()/signal handlers)
- [ ] Fix Printty bug, doesn't check `start_timerfd()` failure

- [ ] Reference bash's tilde, redir, dollar-at-star, func, tests
- [ ] Adopt similar script test behaviour as bash's `.sub` pattern
- [ ] Rewrite the pty test harness in Rust
- [ ] Support multiple virtual terminal api backends
- [ ] Decouple test running from debugging `./pty_test || ./pty_debug latest`
- [ ] Merge config.c & shell.c, and jobs.c and wait_stat.c

- [ ] Arrays
- [ ] Expressions; expansion token type; separate RD expression parser
- [ ] Here document support `<<`
- [ ] Make case statements only expand when checking
- [ ] Fix read builtin signal race
- [ ] Make test file for read and history builtins
- [ ] only expand ~ if its a single path component
- [ ] /\[TAB\] is busted again
- [ ] completion with variable expansion is bugged.
- [ ] ~ should should be expanded more smartly

**Shell language and scripting**

- [x] Native Sea scripting language
- [x] Recursive subshells (`(...)`)
- [x] Brace groups (`{ ... }`)
- [x] `if` / `else`, `while`, `for ... in ...`, `switch` / `case`
- [x] `return`, `break` and `continue` statements
- [x] Breaking out of multiple nested loops
- [x] Shell comments (`#`)
- [x] Shell script file execution
- [x] Inline script execution with `-c`
- [x] Recursive shell functions with positional parameters
- [x] Pipeline negation (`!`)
- [x] Compound statements executing in the main shell

**Expansion**

- [x] Command (`$(...)`) and process (`<(...)`) substitution
- [x] Word splitting
- [x] Use system globbing with `glob(3)`
- [x] Main shell output captures

**Redirections**

- [x] Arbitrary file descriptor redirections
- [x] File descriptor duplication (`<&` and `>&`)
- [x] Main shell redirections
- [x] Noclobber redirections
- [x] Input output redirections (`<>`)
- [x] Conditionally save main shell stdio fds

**Builtins**

- [x] Builtin additions: `source`, `break`, `continue`, `return`, `wait`, `true`,
  `false`, `ulimit`, `umask`, `history`, `read`, `exec`
- `cd`: No argument defaults to `HOME`; Update `PWD`
- [x] Positional parameters for sourced scripts
- [x] Shell function removal through `unset`

**Interactive features**

- [x] Persistent command history
- [x] Inline history shadow suggestions
- [x] Tab completion
- [x] Syntax highlighting
- [x] Syntax highlighted job messages

**Configuration**

- [x] Native Sea configuration scripts
- [x] Configuration through `~/.searc`
- [x] Prompt customization through a function (`sea_prompt`)

### [0.1.0](https://github.com/Juta-clo/Seashell/releases/tag/v0.1.0)

First milestone release of Seashell. Includes core shell functionality, job
control, a native line editor, and external configuration through lua.
