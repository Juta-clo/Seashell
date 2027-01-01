# Change Log

This file includes release logs as well as items not yet completed and features
anticipated for future releases. Probably should refactor the todo stuff out
eventaully.

---

### Scratch

- **NEXT** Ast visitor completion implementation
- **NEXT** Error recovery highlighting tests
- **NEXT** Recovery to nodes (NODE_CASE and NODE_SWITCH, etc)

- **Test list**
    - Keywords inside strings don't highlight

- Visitor for matching ( and ), { and }, etc
- Visual mode selection *inside* delimited asts
- Visitor that checks for runtime syntax errors? Basically check all the
  `AST_CTX_NAME` nodes and on the first that isn't a name you can format a
  syntax error.
- Add per ps_* error tok validation to parser tests
- Handle async andor chain like ZSH, makes more sense
- Simplify PS_DEF same as AST_DEF
- If the error token is the delimiter, don't mark it as an error
- Give the token preceeding the expected token in err callback
- Add token description information to the lexer token table
- Add unexpected string, for stuff like an erroneous 'else'
- Do we need a null token? using eof for sentinal doesn't seem it
- change for ind and func name to ps_text
- Do we need a node stack or can we use the instrumentation call stack?

- add spans in parser unit tests to cmdsub and procsub atoms
- add run time checking tagged union accessors
- $args needs to expand expand to multiple args (wait for arrays?)
- job control message bug, highlighting pipe like syntax
- While temporarily job control mode in captures, we should *defer* events, not
  consume them in the wrong mode. `echo &` doesn't print background
  notification because sh_get_prompt() consumes the event during its wait

- Make lexer cache some tokens
- Store tokens parsed during a parse function, on the node being parsed
- Use span and tokens to create generic acceptor functions
- Implement a generic visitor api
- Make Completion, Highlighting, debug dump, and string creation use it
- Test file for function redefinitions (builtin query for tracked ast count?)

- Allow C-d eof?
- HDOC, unquoted delimiter, expand variables + cmdsub
- Remove special input expansion functions

- Write a parser diagnostic script test
- fix: echo ~// -> /home/name/ (expect /home/name//)
- Functions should not allow keyword name setting
- Should probably call job_hangup() in the term_sig path in process_signals
- Make test harness script mode by default?
- Use non private range fd, instead of just 0,1,2 for main shell redirects?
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
- Remove any quadratic time algorithms
- Detailed parser erorr diagnostics
- Allow recursive alias expansion (-g flag)
- Switch to libghostty-vt, stable api! [grid traversal example](lib.ghostty.org/vt/c-vt-grid-traverse_2src_2main_8c-example.html)
- Use `let` instead of set, reduce negative POSIX knowledge transfer
- Try to abide by 0 negative knowledge transfer from posix shells?
- How shall we implement fuzz testing?
- Reference bash's tilde, redir, dollar-at-star, func, tests
- Adopt similar script test behaviour as bash's `.sub` pattern
- Parser owns error tokens?
- Recursively parse command/proc substitutions?
- Separate `interactive` from `job_control`. jctl bltin should work in script?
- Parenthesis in filenames should be escaped, same for all tokens
- Why is SIGINT flaky in delivery in a spinning out loop? (infer interrupt from
  catching interrupt in main shell is the probably fix)
- add: ~user -> that users directory
- Potential array syntax
```
# Named member access
$opts.border             # $opts["border"]
set opts.border rounded  # set opts["border"] rounded

# Named $argv arguments
draw file.txt border:rounded color:blue
$argv[1]       # file.txt
$argv.border   # rounded
$argv.color    # blue
```

### 0.5.0 - Input

- [ ] Unicode handling and rendering (*See 2026-10-14 and 2026-10-13*)
- [ ] Buffer abstraction; store raw utf8 bytes, then decode on the fly?
- [ ] Maintain smarter understanding of if a redraw is necessary
- [ ] Real multi-line editing
- [ ] Syntax highlighting and completion for cmd/proc substitution
- [ ] Many more Vim features and `bind` builtin
- [ ] Shift-Tab for reverse history cycling
- [ ] API to support automated completion sources
- [ ] Text editor builtin, with Seashell IDE like features

### 0.4.0 - Builtins

- [ ] `string`, `echo`, `pwd`, `local`, `getopts`
- [ ] Flesh out existing builtins, adding missing options and functionality
- [ ] `umask` should accept symbolic input not just output it
- [ ] `cd` should support a saved last current working directory
- [ ] Active job concept for job control builtins
- [ ] Simplify or use xmacros for ulimit builtin

### 0.3.0 - Portability and Preformance

- [ ] Make `sea`, `Printty` and tests ISO C99 + POSIX.1-2008 portable
- [ ] Remove `Printty`s `unibilium` dependency by passing sequence data
- [ ] `args.c` can be implemented inside `sea` then exposed as a builtin
- [ ] Remove Linc dependency
- [ ] Rewrite the pty test harness in Rust
- [ ] Support multiple virtual terminal api backends
- [ ] Decouple test running from debugging `./pty_test || ./pty_debug latest`
- [ ] Fix Printty bug, doesn't check `start_timerfd()` failure
- [ ] Preformance tests for input and ast construction
- [ ] Each trie node stores 256 indexes into a static node array which can be
      constructed at compile time.
- [ ] Only redraw after the point of a insertion/deletion; full redraw otherwise
- [ ] Remove self sending SIGCHLD, bad for builtins in a hot loop
- [ ] Remove from end of pending here-document array
- [ ] Make case statements only expand when checking

### 0.2.0 Language

This release focuses on the native Seashell scripting language, core execution
semantics, and an initial implementation of interactive features like syntax
highlighting and persistent history.

**WIP**

- [ ] Proper Arrays
- [ ] Expressions; expansion token type; separate RD expression parser
- [ ] /\[TAB\] is busted again
- [ ] completion with variable expansion is bugged.
- [ ] read builtin should work in non interactive mode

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
- [x] Contexual newline parsing
- [x] Here document support `<<`

**Expansion**

- [x] Command (`$(...)`) and process (`<(...)`) substitution
- [x] Word splitting
- [x] Use system globbing with `glob(3)`
- [x] Main shell output captures
- [x] Smarter `~` expansion

**Redirections**

- [x] Arbitrary file descriptor redirections
- [x] File descriptor duplication (`<&` and `>&`)
- [x] Main shell redirections
- [x] Noclobber redirections
- [x] Input output redirections (`<>`)
- [x] Conditionally save main shell stdio fds

**Builtins**

- [x] Added `source`, `break`, `continue`, `return`, `wait`, `true`, `false`,
  `ulimit`, `umask`, `history`, `read`, `exec`, `trap`, `eval`, `type`, `trace`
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
