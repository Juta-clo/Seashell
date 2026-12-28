# Change Log

This file includes release logs as well as items not yet completed and features
anticipated for future releases. Probably should refactor the todo stuff out
eventaully.

---

### Scratch

- **Next** visitor for ast string construction

- pty tests for input continuation
- Invariants: On PS_OK no nested source afte returning an ast, no alias
  expansion or input requests if spans are required, NON CONTINGUOUS
- If in input_request, C-c should cancel the parse
- remove pend_hdoc from ps_parse->ps_ast
- bundle reference counting in ps_free :( lol
- Store source in ps_parse to enforce required ast<->parser relationship
- Combination of dynamic ast visitation + custom parse word under cursor function
- Tests for multi line aliases
- parse error and input request both need prebuffer for highlighting
- Indention in input request? Query latest prompt length
- Finish switch statement interactive input request handling
- Decouple token advancement from token requests.

- Allow C-d eof?
- $(\n echo\n )\n is bugged. Perhaps remove word and part span tracking
- assert on `tok_advance_ws()` when already on EOF? (yes)
- HDOC, unquoted delimiter, expand variables + cmdsub
- Peek tok in a *specific* mode. based
- Highlighting should expand aliases, to ascribe error tokens accurately
- Decouple syntax highlighting and `ibuf` from the input module?
- Reuse parse_word function, with lexer mode that recognizes variables, escapes
  and command substitutions, but don't treat word parsing as fatal in the
  context of hdoc body parsing. This lets you build the hdoc, but then at
  expansion, the expander can see that a cmdsub atom is an error token, and
  then take the appropriate action. That lets the parse routine be the same
  regardless.
- alias expansion in hdoc word body parsing?
- fix: echo ~// -> /home/name/ (expect /home/name//)
- Write a syntax diagnostic script test
- Test for diagnostic from error in alias, and error out of alias containing alias

- Sigint or other signal while in pending hdoc
- tok_advance_from_to(from, to) ?
- Make the lexer/parser life times not suck. Maybe just let ps_parse allocate

- AST VISITOR CUSTOMERS: Completion, Highlighting, debug dump, string creation
- Use the `ast_visitor()` function for ast string construction and debug dump

- Add length info to text and variable atoms
- Add span information to atoms

- Figure out who needs allo, ps_chains or ps_ast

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

### 0.5.0 - Input

- [ ] Unicode handling and rendering (*See 2026-10-14 and 2026-10-13*)
- [ ] Buffer abstraction; store raw utf8 bytes, then decode on the fly?
- [ ] Maintain smarter understanding of if a redraw is necessary
- [ ] Text editor builtin using shared buffer abstraction
- [ ] Real multi-line editing
- [ ] Syntax highlighting and completion for cmd/proc substitution
- [ ] Many more Vim features and `bind` builtin
- [ ] Shift-Tab for reverse history cycling
- [ ] API to support automated completion sources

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

### 0.2.0 Language

This release focuses on the native Seashell scripting language, core execution
semantics, and an initial implementation of interactive features like syntax
highlighting and persistent history.

**WIP**

- [ ] Proper Arrays
- [ ] Expressions; expansion token type; separate RD expression parser

- [ ] Make test file for read and history builtins
- [ ] Ast parse tree dump builtin; node callback plus depth tracking?
- [ ] Parser should take ownership of lexer tokens
- [ ] Make case statements only expand when checking
- [ ] /\[TAB\] is busted again
- [ ] completion with variable expansion is bugged.
- [ ] ~ should should be expanded more smartly; reference bash tests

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

**Redirections**

- [x] Arbitrary file descriptor redirections
- [x] File descriptor duplication (`<&` and `>&`)
- [x] Main shell redirections
- [x] Noclobber redirections
- [x] Input output redirections (`<>`)
- [x] Conditionally save main shell stdio fds

**Builtins**

- [x] Added `source`, `break`, `continue`, `return`, `wait`, `true`, `false`,
  `ulimit`, `umask`, `history`, `read`, `exec`, `trap`, `eval`, `type`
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
