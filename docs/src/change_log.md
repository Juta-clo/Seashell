# Change Log

This file includes release logs as well as items not yet completed and features
anticipated for future releases. Probably should refactor the todo stuff out
eventaully.

---

### Next

- [ ] Make () and {} consistent accross subs and funcs and other compounds
- [ ] Syntax highlighting and completion for cmd/proc substitution
- [ ] `string` builtin, general string manipulation
- [ ] Active job concept
- [ ] umask should accept symbolic input not just output
- [ ] Test harness should optionally ignore text with shadow attributes
- [ ] Make Printty posix portable by using pselect with variable timeout
- [ ] Make Seashell and the test harness posix portable
- [ ] Conditionally save main shell stdio fds
- [ ] Detailed parse erorr diagnostics
- [ ] Allow recursive alias expansion (-g flag)
- [ ] Real multi-line editing
- [ ] Text editor builtin
- [ ] Unicode handling and rendering (*See 2026-10-14 and 2026-10-13*)
- [ ] Xmake completion integration
- [ ] Many more Vim features and binds
- [ ] Preformance tests for input subsystem and interpretor

### Scratch

- `bashbug`, `$(sleep 100) | echo foo` then C-c
- Allow empty functions, loops, if, etc?
- Write man page documentation once features start stabilizing
- Parse code line by line, not file by file. then aliases on diff lines work
- Should we add coprocesses? Looks pretty cool
- Should we implement process groups as a doubly linked list with the process
  group leader as the sentinal? Seems to fit the domain particularly well. A
  process group leader is just another process, but with the unique
  characteristic that pgid == pgrp.
- Buffer abstraction; store raw utf8 bytes, then decode on the fly?
- Maintain smarter understanding of if a redraw is necessary?
- Pty harness nvim-dap attach to process mode? (`--debug-attach`)
- Make lua script that generates test runners
- Remove redundant pview structure?
- Look into the `val_sigtstp_bug.c` repro
- Switch to libghostty-vt, stable api! [grid traversal example](lib.ghostty.org/vt/c-vt-grid-traverse_2src_2main_8c-example.html)

### 0.2.0 "Seashell is an actual language interpretor?"

This release focuses on the native Seashell scripting language, core execution
semantics, and an initial implementation of interactive features like syntax
highlighting and persistent history.

**WIP**

- [ ] Lighter sea script based test harness
- [ ] Here document support `<<`
- [ ] Make case statements only expand when checking
- [ ] Remove unibilium dependency by passing seq data. unibilium is just a provider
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
- [x] Expansion of file descriptor duplication targets
- [x] Main shell redirections
- [x] Builtin command redirections
- [x] Subshell redirections
- [x] Noclobber redirection support
- [x] Bidirectional input/output redirections (`<>`)

**Builtins**

- [x] Builtin additions: `source`, `break`, `continue`, `return`, `wait`, `true`,
  `false`, `ulimit`, `umask`, `history`, `read`, `exec`
- `cd`: No argument defaults to `HOME`; Update `PWD`
- [x] Positional parameters for sourced scripts
- [x] Shell function removal through `unset`

**Interactive features**

- [x] Persistent command history
- [x] History-based shadow suggestions
- [x] Parser-aware tab completion with cycling
- [x] File completion fallback at command positions
- [x] Tab completion after parser errors
- [x] Preservation of path prefixes during completion
- [x] Syntax highlighting
- [x] Command, builtin, alias, and function highlighting
- [x] Quotation highlighting
- [x] Redirection highlighting
- [x] Subshell highlighting
- [x] Syntax error highlighting
- [x] Colored job control messages
- [x] Preservation of redirections and subshells in job messages

**Configuration**

- [x] Native Sea configuration scripts
- [x] Configuration through `~/.searc`
- [x] Prompt customization through a native function (`sea_prompt`)

**Execution and infrastructure**

- [x] Recursive descent parser
- [x] Parser token span tracking
- [x] Consistent parser error reporting
- [x] Explicit execution status representation
- [x] Recursive execution of compound commands
- [x] Internal file descriptor isolation
- [x] Terminal restoration on abnormal signal exit
- [x] CPU time limits for the test harness
- [x] Shortened executable name (`sea`)
- [x] Terminal rendering and attribute assertions in tests

### [0.1.0](https://github.com/Juta-clo/Seashell/releases/tag/v0.1.0) "Seashell can execute and manage processes"

First milestone release of Seashell. Includes core shell functionality, job
control, a native line editor, and external configuration through lua.
