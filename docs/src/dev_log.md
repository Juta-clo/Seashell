# Development Log

This is an informal smattering of thoughts I decided to log while developing
Seashell. Most of it is probably useless to you, but there might be some useful
insights into certain architectural decisions buried within. I make no promises
about the accuracy or up to date-ness of the information.

---

## 2026-1-1

New year, new visitor api. And it's pretty nice too.

Highlighting is now basically back to how it was, but with full recursive word
highlighting, and a much strong foundation for more highlighting features. The
input module is the main pain point, it definitely needs some architectural
work. Highlighting needs to store directives instead of just the raw ansii
escape sequneces. Those can be applied at the end. That lets coalescing of
attributes work better.

Currently whenever we parse a word we reset a attribute bit mask stored in
the visitors user pointer, then when a word is found to be a file path we OR
the underline attribute into it. This gives every successive token underneath
it underline highlighting.

The reason we have to do this is because each highlight we add creates a start
and end highlight CSI which results in something like this:

```
[UNDER] "/bin"echo [~UNDER]
...
[UNDER] [~STRING] "/bin" [~] echo [CSI OFF]
```

As you can see we would lose highlighting for echo. That's the reason behind
the attrs member in `hl_visitor_ctx`. Will need to improve this.

The visitor itself is a pretty light abstraction. Im stil figuring out what
should or should not belong inside of it. Keywords for example might not, but
it seemed simple enough to add, just needed to flag `tok_advance()` on keyword
tokens which seems like the right place for it. More descriptive too.

The visitor controlled descent made command name highlighting natural. If we
can expand the text (currently that means no command or process substutions
because we can't reasonably evaluate those statically) then the name either
gets highlighted red or green if a name was found, and underlined if it is a
path. Then we simply return the `AST_SKIP` directive, and none of the lower
down tokens need to run.

If we can't expand the word statically then we simply recursively highlight it
like normal. That gives pretty natural highlighting, for example if you open
with a command substitution, it doesn't just highlight the entire argument red.

```zsh
$(echo foo) # Highlighted like an arg
echo"foo"   # Highlighted entirely red; can be statically expanded
```

Also decided to switch to ast slices for job control messages. It fits the
architecture better, is simpler, and might even be more intuitive. We are
starting to rely on immutable source for a lot of things so it seems like a
natural simplification. The visitor for string creation might not need to exist
though as it basically just returns the span and doesn't descend at all.

One nice thing about using the visitor api for string creation is that we can
reuse the `ast_node_type` generic dispatch switch. That lets the api simply be
a single function that takes a `void *` and the node type.

```c
vs_str_span vs_str_builder(ast_node_type type, void *node);
```

---

## 2026-12-31

Good progress today. Error recovery and spans are fully instremented. Each
parse func now just declares its synchronization points and instrumentation
handles error recovery. That simplified the word part parsing considerably, as
they can now just early return.

The last thing before the visitor implementation is going to be tokens. It
should be pretty simple. We'll just need to store an array on each ps_*
structure and push every token that was advanced in a given context into it.

---

## 2026-12-30

A parse failing because the precondition is false is not the same thing as a
parse failing during a valid parse. I think thats a good invariant to maintain
espeically with instrumentation.

What this means is that there will be no calling of parse functions as a way to
validate the precondtion. All parse functions will assume that the precondtion
is valid, and assert if it's not.

When centralizing error handling, an unexpected word in a compound command
should not fail in the `parse_word` instrumentation context. It should fail in
the outer commands context.

With generic error diagnostics and the current instrumentation, our current
implementation would product the output `error while parsing word: unexpected
token 'x'`

```
/* in parse_switch() */

if (get_special(p) != LX_SP_SWITCH)
    return -1;

tok_advance(p, 0);

if (parse_word(&cmd->switch_st.expr, p) == -1)
    return -1;
```

This is becuase we are entering the `parse_word()` context, so when
`parse_word()` fails on the precondition, the generic diagnostic would have to
interpret that as a word parsing failure. But that's confusing, the word is
perfectly valid, it's the outer switch's grammer rule that forbids it.

Instead we should do the following, which would correctly product the diagnostic
`error while parsing switch: unexpected token 'x'`

```
if (!lx_is_word(PEEK(p).kind))
    return -1;

/* Parse word asserts on invalid precondition */
if (parse_word(&cmd->switch_st.expr, p) == -1)
    return -1;
```

This would also be more natural for more sophisticated context dependent
failure messages.

```
if (!lx_is_word(PEEK(p).kind))
    return (ps_result){ .status = -1, .expected = "switch pattern" };
```

We could even centralize this at the instrumentation boundary. Instead of
having every parse function do this instrumentation could preface every attempt
to enter a parse function with a validation. Trying to parse a word? First let
me check the precondtion. If it's false, well, we know the earlier context
because we haven't changed it yet, and I know what was expected versus what it
actually was.

Another simplification is that span tracking can be handled entirely by
instrumentation. Every construct has a start and end token. As long as we
define clear rules on how token advancement at the boundaries works, it can be
fully delegated to an external observer.

## 2026-12-29

An invariant I think is useful is limiting the ast data to stuff that
references source. So structural information, source refernces, but nohting
more processed then that. I was concatenating hdocs in the parser and it was
fine but really thats an expansion concern and we techincally lose the source
reference to those body lines. If we wanted to highlight it we would have to
somehow find it. So instead the parser now just makes an array of the text
tokens that lexer produced during hdoc body parsing and stores those. The
expander now has to do the concatenation itself but thats easy and it'll make
highlighting much easier.

Add expansion to hdocs are annoying becuase of the fact that it would be able
to fail. I would either have to propagate the error from `tok_advance()` or
defer the handling of it. Don't want to think about it right now so will handle
later.

Also a potential limitaiton showed up of the lexer tries. If there is a token
that should not be accepted like `$(`, but you don't have it in your lexical
mode but you do have `$`, there is no way for the lexer to reject it. But this
might be rare enough to not need a solution. The reason It came up was I was
trying to just add variable expansion to here docs because parsing those can't
fail, but the final feature would actually includ `$(` anyways so it wouldn't
matter.

---

## 2026-12-27

Long term the goal for parser/src/ast lifetimes should be that each ast owns
the entire source. That means that each parse invocation needs to synchronize
it's state, especially newline counter, cached tokens, lexers etc. This is
trickier then it seems.

I was struggling with the source lifetime design, but I think I landed on
something good. it seems natural to refernce count them. The source for
any ast is always valid as long as any of them reference it. That means all
pointers to the source don't need to be synhrozined on each incremental parse,
and the shell doesn't have to track when no ast references it (fucntions).

The more I think about it the more attractive removing all source modifying
constructs becomes. It's a really nice invariant that after a parse the source
Is immutable. All ranges would be guaranteed to be valid, no substitutions
adding newlines or syntactic structure, and simplified lifetime.

Collecting input is a line editor concern anyways. If the user hits enter and
it's a valid continuation point why would you leave the editor context? Just
use the parser to see if it's incomplete then ask for more. Even here-documents
could be fully implemented like this. The input module wouldn't even need to
know here documents exist. Just parse the input buffer and see that the parser
says something like PS_INCOMPLETE, and query for another line (A smarter line
editor would need to know a bit more, for example indention).

As long as every construct is syntactically defined the entire source file can
be mapped out down to the last character.

I honestly think I'm going to go for it. Imagine, every construct, stores it's
span, start and end pointers, relevant tokens, and all of it without worrying
about how an alias expansion will fuck it up.

The visitor is going to serve highlighting, completion, and job control message
construction. For these a generic ast visitor is sufficient. Really all each of
these need is a type, a span, and the grammatical structure encoded by the
visitor. The big thing is that the visitor controls descension. That's what
makes it flexible. Completion can just descend till it finds the type of node
it wants, if it can't, then it falls back to the grammatical structure.

---

## 2026-12-26

Starting to realize that grammer productions should not initiate responses to
failure, success, recovery, etc. They should just report it, and ideally in a
consistent way. That lets us centralize our response. Starting to do this with
the `parse_enter()` and `parse_exit()` functions. Instead of every single
production function worrying about calling `err_tok()` and traces, we just
define the seams of each parse function. What it returns, how to identify error
tokens during its parsing, etc.

So a much more structured return value is probably in order. Currently the pain
point is recovery. I currently return 0 on failure that recovered so the outer
wrapper doesn't know what happened and subsequently can't mark the token as an
error. So I'm thinking we return a struct with context fields like the
expected/actual token(s), the grammer structre name, and perhaps a context
message if appropriate. Then also a status which would include `OK`, `ERROR`
and `RECOVERY`.

Then once we have that structured data, ideally we don't do any actual
presentation in the parser. We just use a callback that the shell writes.

Eventaully I'm going to focus on real input driven multi line editing but for
now the parser callbacks are simple and are a nice usability boost. It's
probably going to be a bit before the input update anyways. Also the input
module can benefit from the same structured parse status.

---

## 2026-12-25

We've had our first nice showcase of the lexer modes being useful. For HDOC
lexing all I had to do was define a mode that only recognzied newlines. So when
I need to read an HDOC I simply switch to it and parse like normal. Bascially
reading LX_TOK_NL then LX_TOK_TEXT then repeat.

The lexer modes feels like they let you define an invariant on the type of
tokens that should be possible to return, and sometimes even beyond that, what
order those tokens will be in. That seems like a good responsibility for the
lexer.

I decided to do a callback system for HDOC parsing becuase it seems like it
might be a one off kind of feature that requires this back and fourth between
exectuion, input, and parsing. Most stuff will be linear in terms of the parser
being involved.

The callback system is simple and lets the parser not have to maintain state
between parses of the *same* ast, rather then just the same source.

---

## 2026-12-24

I think what we are going to need is an abstraction over parsing delimited
things, in a specific quote mode. Such that there is one place where error
recovery, lexer mode restoration, diagnostics, etc, can live.

Basically I think we can just extend `parse_astd()`. But, instead of only using
it when we have 2 delims, we can use it whenever we need to parse until a given
delim. That lets error recovery and mode restoration happen for any delimited
parse.

I'm also thinking, do I even need to store the mode on the lexers cursor? Each
parse construct knows what mode it needs to be in so couldn't the mode just be
local and applied by each consumer? Then I wouldn't need to worry about a stale
mode, switching at the right time, etc.

---

## 2026-12-23

The refactor is going well! A good sign of the refactor being the right
direction architecturally happend too. When I was reintegrating the shell, and
fixing the failing pty_tests, one of the test failures was actually exersizing
the correct behaviour without even having to think about it!

For a command substitution that ended erroneously on the closing parenthesis
the previous behaviour was this:

```
$ echo $(echo bad; if)
sea: parse error near 'eof',
sea: parse error in command substitution,
```

So when the test failed, but the output was this, I was definitely not annoyed.

```
$ echo $(echo bad; if)
sea: parse error near ')'
```

The new architecture is also going to make containing parse errors inside a
given delimited construct much easier. Now that word construction is in the
parser, if the parser finds that there is a syntax error in a given construct
it can simply parse tokens until it finds the token then start parsing after
it.

Basically the idea is to support error recovery at each recursive parsing
boundary. So now with the addition of words this is a new boundary we will have
to consider.

In fact, that subshell syntax error containment test passed without doing
anything too! What I'm going to do is go over every parse construct and ensure
that at every failure point that makes sense, parsing can try and finish the
construct. then return. That will give much more intuitive highlighting.

Also highlighting within words works now! Now that we have much more granular
word tokens, we basically get highlighting for free. All we have to do is
define more token types in the visitor callback. There's definitely ways to
make it more efficient but I'm pretty stoked how easily it came together after
the architecture changed.

The one thing we still need to add before getting full nested syntax
highlighting is descension into words in `ast_ind_word()`. Currently quoted
text does not get highlighting.

---

## 2026-12-21

Two main places I believe `peek_char()` will be necessary. Between the name of
the variable and the opening `[` and an io-number `123` and a redirection `>`.
It seems to be where there is a lexical boundary that combines more then 1
element.

The `$` and the name of the variable on the other hand should be one lexical
unit becuase it's non ambiguous. Either it's `$[text]*` or for more complicated
parameter expansion it would be `${`, delimited as normal. But arrays are the
annoying one. They combine 2, the `$[text]*` token as well as the opening `[`.

With the io number case, the lexer can't tell if it has already lexed a part
making the number invalid anyways so that should be a parser concern. For
example in `"foo"123>` 123 should not even be considered as an io number but
only the parser knows that.

---

## 2026-12-20

Going to remove the end offset tracking from the parser. This is becuause when
I eventually implement the ast node visitor the highlighter will no longer be a
customer of that api. So the scope shrinks to basically just finding the word
token that the cursor is in. That means we can just compare the start offsets
of each contiguous construct to narrow the search. This reduces a lot of
complexity around recursively tracking end offsets for parser constructs, when
we aren't even using this functionality.

---

## 2026-12-19

*Random math note*

Proving two polynomials can't produce a product with zero terms is surprisingly
tricky! Currently I've established that if it were to be true then the factor
polynomials would have to have the following form (Ignoring coefficients).

```
(a^x + ...)(a^y + ...)
```

This is because if only one factor had a term with variable `a` then it would
always produce a single `a` term (raised to the nth power) in the product So
there must be an `a` term in both polynomials. This means that the following
must be the form of the product.

```
(a^(x + y) + ...)
```

Now I think I started going down the wrong track by separating two cases for
creating the inverse x + y term into a multplication between a pair of
monomials and if a x + y power factor already exits within one of the factors.
But alas, going down the multiplication only side, the factors would have
following form.

```
j + k = x + y
(a^x + a^j + ...)(a^y + a^k + ...)
```

And the product would have the following form.

```
(a^(x + y) + a^(j + k) + a^(x + k) + a^(j + y) + ...)
(a^(x + k) + a^(j + y) + ...)
```

But this feels like its getting unecessarily complicated. Hmm...

*Next day*

Made some progress, found a proof for polynomials in single variables. If
instead of assuming x and y are just arbitrary powers but instead assume that
they are the largest powers of each term polynomial, then it must produce a
power x + y, which is the largest power in the product.

There must only be one x + y term. In order to create another the terms would
be bounded by either x or y, depending on which polynomial they are in. That
means no matter what combination of powers you choose the sum will always be at
least one less then x + y.

The general solution needs some more work. It breaks down when you have
something like the following. In this case the x powers don't need to simplify
so you can have multiple a^x terms in the product and thus multiply a^(x+y)
terms.

```
(a(^x)b + a(^x)c + ...)(a^y + ...)
```

I think the solution might be related to the requirement of adding b and c, two
separate varaibles, in order to create two x + y terms in the product.

*Next day*

I think I came up with a good idea. We can represent any arbitary variable as a
power of `a`. So `abc^2` can just be written as `aaa^2c`. We can prove that
this holds and does not erroneously simplify terms by making an inequality for
the powers of any two monomials. As long as the inequality is not true then
they don't simplify.

Each variable in a monomial raised to the nth power contributes a variable with
`n` as the coefficient to the sum of powers, and `a` contributes a constant. This
means that in order for the inequality to be false all variables have to be
included in both sides and the constant has to be the same. i.e., the two
monomials are simplifiable.

So, if we can show that there are 2 monomials in each polynomial that have the
largest sum of powers, and that after summing them together their largest-ness
is preserved among all product monomials, we will have done it.

I think the ordering can be defind like this. Start by choosing any variable as
the largest among all other variables. Among all the sum terms that have it the
one with the largest coefficient wins. If they all tie, then choose another
variable among the tie breakers (There has to be at least one tie breaker
becuase if not it would have simplified) and repeat the process. This gives you
one definitive largest of any polynomial.

For example with `b > c > d`.

```
  (b+2c+3d) <  (b+3c+2d)
+ (b+3c+4d) +  (b+3c+4d)
 (2b+5c+7d) < (2b+6c+6d)
```

This seems like it should hold for any monomial you add.

*Next day*

For problem 98. "Is it possible that the product of two polynomials contains
fewer monomials than each of the factors?", there's an elegant solution. If you
take the difference of squares you can model `b` as a binomial to get the
following.

```
(a + (b + c))(a - (b + c))
a^2 - (b + c)^2
a^2 - b^2 - 2bc -c^2
```

So now, if you can find any combination of coefficients and powers for `a`,
`b`, and `c` that makes `a^2 - 2bc = 0`, you will have found a solution.

For example:

```
a = 2x^2
b = 2x^3
c = x

(2x^2 + (2x^3 + x))(2x^2 - (2x^3 + x))
(2x^2)^2 - (2x^3 + x)^2
4x^4 - 4x^6 - 4x^4 - x^2
-4x^6 - x^2
```

For problem 97: "Is it possible when multiplying two polynomials
that after the collection of similar terms all terms vanish (have zero
coefficients) except one? (Do not count the case when each of the polynomials
has only one monomial.)" The first thing I want to try and prove is that if
there is only one variable, it is impossible.

Intuitively, I think it's not possible because of how the power offsets of the
product seem to operate. If you imagine the powers of one of the polynomials as
a static set of intervals, then every monomial you multiply it by creates an
identical set, offset by the power of the monomial. Additionally, each offset
you create can only be created once.

This seems to always create at least two powers because it seems impossible to
cancel out a power at each of the far edges. Additionally, I think adding
variables doesn't change this or requires little adaptation, but I'll have to
think about it more.

---

## 2026-12-18

Went back to traditional unity (non fixture) for the lexer and parser unit
tests in order to improve the compilation isolation. This is becuase it's been
annoying trying to change the lexer or parser contract and having to comment
out a bunch of unrelated code in elsewhere due to the unit tests literally
pulling in every single source file when it really just requires a couple.

This lets us make breaking changes to modules while still being able to compile
and run the unit tests for them which is really nice to incrementally integrate
new behaviour.

The parser unit test does rely on the lexer, but that is natural. The parser is
a first class customer of the lexer while the lexer doesn't know about the
parser at all. Usually changes will start in the lexer, then move to the
parser, then the overall shell, so the dependency is not a problem.

Also removed some unit test suites that weren't doing much. I might redisign
them and re-add them but they are already being implicitly enforced pretty
heavily by the existing script and pty tests.

Also thinking more about how arrays should work. I think arrays should be
expanded as part of a dedicated variable lexer mode. This would be activated by
a `$` token and would contain `[` and `]` in the set of recognized tokens.

If you have something like `$arr[1]`, `$` would be returned by the lexer and
the parser would then set the lexer to variable mode. The lexer then sees
`arr[`, and becuase it's in variable mode the opening brace delimits the `arr`
text, so it returns the text token `arr`. Next the parser receives `[` which is
only returned in variable mode so it knows it needs to parse an index followed
by another `]`. It also knows that after the `]` token it should go back to the
mode it was in previously.

If you instead had something like `$arr [` the parser would again see the
dollar sign and go into variable mode, but now the white space delimiting
`arr` matters contexually. The lexer should return a text token not the
`[` token, but the lexer just stores a cursor. It doesn't know, that on its
previous invocation `arr` was delimited by a white space.

Instead of returning white space tokens or attaching delimiter data to every
lexer return, I think I could just expose a `peek_char()` function to
disambiguate these cases. So after getting `$` followed by a text token the
parser would simply peek at the next character. If it's a white space then the
variable is done. If it's `[` then we call `parse_index()`.

The most complex expansion related stuff should operate in nested contexts
that are clearly delimited. Command and process substitutions are obvious
examples but even variable/brace expansion should have their own lexical
contexts witin `{` and `}`. Even the content of the index expression between
`[` and `]` can have one, so splice grammer, negative indexes, etc, can be
stored structurally.

Imagine syntax highlighting an individual syntactic element, from within a
word, from within a variable expansion, from within an array splice, all
benefiting from the same ast node visitor as any other token.

---

## 2026-12-17

The lexer will be simplified substantially. At its core it should have a stored
quote mode (which is settable by the parser) that chooses a particular set of
tokens that will be returned. That's it. No `lx_part`, no `lx_word`. All of
that will move into the parser.

We will need to give the lexer a richer understanding of when certain tokens
are valid in a particular quote mode. Currently we just have the `word` and
`delim` flags which work only because the subsequent expansion lex determines
the validity and meaning of the nested tokens. Now that we are lexing at a more
granular level, that responsibility will have to move to the lexer.

I think this should be achieved by having a set of flags for each token that
decides which quote level(s) they should be returned in. For example, some
tokens like `|`, `*`, and `<(` should only be returned in no quote mode. `$`
and `$(` should be returned in both no quote and double quote modes. Basically
nothing should be returned in single quote mode, except single quotes.

Now the lexer could just return everything uncondtionally, but that would add a
*lot* of parser work. The parser would have to add cases for every token in
every quote mode path, while concatenating tokens that aren't syntactically
valid in a given quote mode to the last text token. Instead the lexer encodes
that and the parser simply handles valid tokens in each path, and text tokens
will never have to be modified after a lex.

---

## 2026-12-16

Updated the test harness's output logs to be more LLM-friendly. It's been a
really nice tool for debugging. I haven't explored the full code generation
side of it, but it really is amazing for analysis, especially with a
structured, deterministic harness.

I initially made the harness entirely for me, as you can probably tell by the
relatively sophisticated interactive mode, but it's basically turned into the
LLM's workshop for finding bugs. The reasoning buff it gives the LLM is
noteworthy.

AI is getting spooky...

Will human engineering even be needed in 5–10 years? I hope so. But times are
really changing. I've been thinking that the most likely place for human
intelligence will be in the foundational systems that AI works upon. We are too
slow, too linear, to compete with how fast AI will be able to pump out ideas,
projects, websites, whatever. But what about the level of maintainability,
predictability, or safety of AI-generated code? That's where I think humans
will stay useful, at least for a bit longer.

Consider video game development. LLMs can spin out games at a pretty shocking
pace, but a considerable amount of that ability is the result of synergy with
mature systems that have predictable APIs, integrated testing, and good
documentation. Those are the areas where a slower, more careful approach, with
a focus on a clear architectural direction, matters. An LLM making a video game
from scratch without an engine becomes a fraction as useful. And that compounds
as the project becomes more complex and starts relying on its own internal
invariants.

The human side of engineering might be making these tasks more efficient,
similarly to how a competent software engineer would recognize that some
algorithm is inefficient. It's just shifted from a lower logical level to a
higher systems-oriented one.

Consider making a POSIX shell. Now theres lots of specifications out there,
massive differential test suites with thousands of cases, so you could imagine
someone without much domain knowledge simply spinning an LLM out until some
set of external tests pass. But how effective would that be?

Someone who has deep knowledge of POSIX shells could set up some intermediary
abstractions and structure that would further amplify and give direction to an
LLM. This could drastically reduce the amount of resources consumed, while at
the same time resulting in a codebase that's better understood and more
maintainable.

I'm not going to starting generating code for Seashell, it's going to remain an
artisanal (in terms of process) work. But I'm going to keep experimenting with
the test harness.

---

## 2026-12-14

Word construction is a parser concern. The lexer can return lexical units like
command substitutions, variables, etc, which lets the parser parse nested asts
immediately and store them in a richer word representation.

Additionally in some combinations a part then a top level token might not
necessarily have to be separate. Because the lexer is not deciding word
boundaries the parser can come up with more sophisticated rules for when a word
is delimited.

This solves recursive parsing inside of command substitutions having synthetic
EOF tokens. For example, if you have a redirect and then a closing parentheses
currently you get something like parse error near 'eof'. If the lexer instead
returns a token for the command substitution starter, the parser can
immediately just start parsing an AST directly. No nesting. Then if you have
the same situation you receive the correct diagnostic of parse error near ')'.

(Also source lines would not need extra work. imagine a substitution with
newlines, currently the lexer skips it and thus we would misreport line number,
although the is particular issue might be better addressed with storing new
line tracking on the lexer cursor itself, again, imagine newlines in a single
quoted string)

In essence, a lexical part is not just a region of text enclosed within
quotations, or the lack of. It is a lexical unit like a command substitution,
process substitution, or variable expansion, within a certain quoted region,
and within the lexing of said quoted region, there can be unique delimiting
tokens that let the parser handle it directly without nesting or loss of
context.

This also simplifies the expansion implementation considerably (which currently
duplicates logic that is already handled by the lexer in the initial pass) by
centralizing parsing logic. The expander can now operate on structured word
representations.

The same goes, and arguably even more so, for syntax highlighting. Source spans
for nested command substitution AST's will have consistent indexes, so there
would be no need to manually track a starting offset and add it. Not to mention
also not having to manage recursively invoking the parser for every command
substitution or nested construct in a word part (which you would have to
locate) just to highlight it.

---

## 2026-12-13

Starting to think that perhaps the lexer should not construct entire words but
return a part at a time. This removes the need for the lexer to have the
dynamic array of pointers to each part, making it zero-alloc, removing the need
to free every token.

When the lexer is returning parts it can also return the type of token that
delimited it so that the parser can move on without prematurely lexing a
token. For example if the lexer returns an unquoted part, it can signal that it
was delimited by the start of a double quoted part which lets the parser know
that the word is not finished. If the part was delimited by a real token or
white space then the parser knows to complete the word and move on without
lexing the next token.

This also fixes the issue I couldn't figure out where the lexer and parser both
have basically the same representation of a dynamic array of parts. I didn't
want to couple the interfaces by making them have a shared type, but I also
needed to preserve the lexical context of multiple parts.

With the lexer only parsing one part at a time, its natural. The lexer produces
a part, and the parser appends to its array of parts. There will still be
overlap with the ps_segment and lx_part types, but I think it might even be
possible to minimize that but having the lexer return information as flags with
some out params isntead of needing an lx_part type.

This would also let me move reserved word classification into the parser where
it arguably belongs. If a parser receives an unquoted part, and the lexer flags
it as being the last part in the word, then it knows its a potential
classification candidate. That simplifies the lexer, which currently has to
maintain the table of reserved word comparisons as well as the lx_special enum.
This would centralizes that knowledge in the parser.

---

## 2026-12-11

I'm realizing that there is clean division between absolute and relative spans.
And only one of them is required for syntax highlighting. Having multiple
lexers in a stack for each type of source, each stores correct relative offsets
but also correct global offsets for their respective source. That lets you
highlight code with aliases, while also aliasing it. The original source
offsets remain correct and used for rendering but you can also examine the
expanded alias tokens for semantic anaylsis. There is no need for the expanded
alias tokens to have a correct global source offset.

In terms of the overall lexer architecture, It seems natural to move towards a
"recursive descent" esque design. Remove state tracking by having dedicated
functions that handle one lexical construct. Instead of having state for
whether a token is active then using that when a delimiter is found, we parse a
word in its entirety not stopping until a delimiter. Even deeper, when lexing a
word, we don't store quote context or if a part is started, we detect a part
starter and then call a function that lexes a full part. That eliminates a lot
of state becuase its localized to the given lex function, just like the parser.

This eliminates the try_add_* and try_end_* functions, which add some
indirection that makes reasoning about control flow annoying. This also of
course fits naturally with incremental lexing because at the top level, the
request is to lex one token. So we should store as much state as is required to
lex one token, nothing more. Just like all the lex functions should.

---

## 2026-12-10

Implementing traps ended up clarifying some architectural decisions. We
generalized signal handling in order to allow arbitrary signal traps, using a
sparse array. Each entry stores it's own volatile signal flag so we don't need
to make like 20 variables. Also realized that the sig argument passed to a
handler can actually be useful! Now that we have a sparse array where the
signal number is the index, we can just create one handler that uses the signal
number paramter to index the array and set the correct flag.

Traps were a bit tricky becuase it can mess with Seashells own signal handling
in weird recursive ways. The fix seems to be to defer running traps until we
are at a point that isn't currently waiting on a pline. For example imagine if
you have a `SIGCHLD` trap. You recieve `SIGCHLD` from a process in a pipeline,
which runs the trap, the trap then spawns more commands, which then are
recursively waited on, which then can generate more sigchlds, etc. Also because
we have one global job queue, a nested wait can consume a outer foreground jobs
event as a background job, leaving the outer wait to hang becuase its job event
will never come.

---

## 2026-12-8

Going to move command and process substitution parsing from the expander. The
main motivation is that it simplifies expansion. With a more structured
representation of words, expansion can simply execute the nested ast(s) without
having to verify parse success. Currently that requires exposing
`ast_acquire()` for captures that fork, then propagating the error, becuase it
should cancel the enclosing ast not just the substitution.

We can now incrementally parse input! Currently we just do it on every
semi-colon unless instructed otherwise but we might want to make that dependent
on newlines instead.

---

## 2026-12-7

Implented the execution frame thing. It definitely gave saving main shell fds a
good home. It also revealed a bug with `source`. I was unconditionally setting
`sourcing` to `false` before returning so if the flag was previously set to
`true`, we would incorrectly clear it. We could fix that with more elaborate
checks inside of `source`, checking first if its already set to `true`, then
conditionally setting it to `false`, but the frame is a natural place to store
it. When pushing a new frame we inherit the current frames `sourcing` flag,
then popping naturally sets it back to the outer frames state.

Added the first iteration of the lighter script based tests. Went for the
simpler "golden" file approach for now. It seems simple enough and we can
always swap to inline comments later if necessary.

I'm definitely going to want parsing to happen line by line becuase I actaully
can't assert errors that fail at the initial parse of the ast. It aborts the
entire file even if It's only one list thats faulty. Also newlines just being
white space is going to change. It's very annoying to have to add newlines
after every single line and control structure. The benefit of multiline
continuation does not seem worth it.

---

## 2026-12-5

I think we are going to need an abstraction that saves execution state in a
logical stack. Currently, when we execute stuff in the main shell, for example,
commands, sourcing files with the `source` builtin, or main shell command
substitutions, we save outer execution context information like the
`saved_jid`. When we run a function, we simularly store positional parameter
state.

This seems like it's asking for a shared abstraction that unifies the semantics
of saving and accessing stack execution state instead of relying on scattered
variables saved in the actual C stack. This would be a good place for the saved
main shell file descriptors to live too. Instead of needing to make yet another
set of local variables, we can store them in the shared abstraction and
centralize cleanup. This would also separates unwinding the logical stack from
unwinding the actual C stack and makes execution state more inspectable.

The initial implementation could be as simple as having an array of `shell_env`
instead of just one globally declared one, with a flag for the type of the
execution context type as cleanup up will probably depend on that. In
`shell_env`, we currently have `saved_fds`, which is basically a mini execution
stack for the main shell file descriptors. So we already have 2 concrete use
cases for the abstraction: `saved_fds` and `saved_jid`.

Additionally, we could have an arena allocation per execution stack frame to
keep memory use contained, although I would want this to be proved as
useful/necessary first.

On another note I'm thinking it might be good to make the virtual terminal
backend for the pty tests swappable. This would be pretty easy to do. Define a
shared api which would include feed and write function pointers, and a way to
fill out a common representation of a terminal cell to assert against. Then we
can essentially do differential tests across the common terminal emulators.
libvterm, libghostty-vt, libtsm, and WezTerm, all support keyboard encoding,
reading, and exposing their screen state so their a good initial set.

I also want to rewrite the harness in Rust. This has a couple benefits beyond
learning Rust. I've had memory issues in the harness before and it's really not
something that you want failing. Its annoying to be debugging Seashell and then
suddenly the test harness segfaults...

A direct benefit is that Alacritty and WezTerm which are both candidates for
the virtual terminal backend, have apis implemented in Rust. That means no C
ABI wrappers to integrate them. We'll of course have to then make wrappers for
libghostty-vt and libvterm back to Rust though.

Additionally, POSIX portability can be a core requirement during the rewrite
instead of adhoc refactoring the C implementation. Process concurrency can also
be a core requirement. Those synchronous valgrind run times are not acceptable.
I can also remove the odd Unity use, as its not really a requirement of the
harness.

For the lighter native script based testing I think I am going to go with an
inline comment approach similar to fish.

```sh
echo foo
# EXPECT: foo

false
# STATUS: 1
```

An interesting benefit of using native scripts for tests is that it naturally
encourages more descriptive parser errors. The harness essentially just runs
script files with Seashell so if there is a test failure and the only
diagnostic I get is `sea: parse error near x` that's going to introduce
friction with a natural solution. Improve the parser diagnostics, not make more
elaborate error reporting in the harness. Kind of like a type of dogfooding.

---

## 2026-12-2

Development is moving fast! Looking back the subshell refactor and the
recursive descent rewrite has made so much, more attainable. A good execution
engine and a good way to parse syntax.

We have basically all the POSIX compound commands now, if, for, while, switch,
brace groups, and subshells. Kind of sad, I could add more pretty easily. But,
I'm sure there lots of bugs and subtle edge cases I haven't discovered yet so
lets get the structures we have solid.

POSIX portability is something I'm going to go for. It buys a lot, namely
support for Mac-OS, but also any other POSIX derivitive. I really don't have to
change much, the test harness is the biggest obstacle with its use of timerfds,
ioctl, etc. For the shell itself its basically just Printty. I need to replace
ppoll with pselect, and find equivelent mechanisms for timerfd and sigfd. Thats
good anyways, Printty probably shouldn't be grabbing file descriptors if it
doesn't have to.

I'm also going to remove the hard unibililium dependency from Printty, that way
Seashell will have zero external dependencies. I'm thinking of a provider
system where you pass in the data to Printty considering it basically just uses
unibilium to initialize its Trie. So Seashell can just target modern
ubiquitious escape sequences without needing to come up with some general term
info database parser. It barely uses any, anyways. Then if any program uses
Printty and wants terminfo aware parsing, it can just provide that itself with
unibilium or however they parse terminfo.

---

## 2026-11-30

After moving captures into the main shell using a tempfile I discovered a
little inconsistency with bash and fish. Once we move the capture into the main
shell we don't have the nice property of the subshell itself guaranteeing us of
a sigint status after a terminal generated interrupt. To get around this the
common strategy appears to be to infer the interrupt from the main shell
recieving sigint. Bcuase we do not create another process group for the command
substitution, we will receive it. This is what bash and fish do. The little
inconsistency is that if the process in the command substitution catches sigint
and exits normally bash sets $? to 130 while fish sets it to the exit status of
the program. This might be intentional but It might be a design oversight from
fish. Fish already catches and infers an interrupt from the main shell
receiving sigint so it seems logical to propgate that. But also you techincally
lose information. As long as you still get the cancellation behvaiour I guess
its fine.

---

## 2026-11-28

Well that was lucky! shebangs just work by default. This is not mostly luck,
shebangs are intended to work without the intpreator knowledge of them of
course there needs to be some expectation of standardization but the nice
thing is I made the lexer ignore lines starting with #. So with that the
lexer ignores the shebang line and it just works fully. Nice!

---

## 2026-11-27

We did it! The old lua configuration file with the custom git prompt, exports,
aliases, etc is now in native Sea script! This substantially simplfied the
config related code, I reduce about 400 lines while keeping functionality the
same. It seems like a very nice separation of concerns to leave prompt styling
entirely to the scripting language. Now the C core does not have to care about
git, ansii colors, or any other domain specific prompt features. All it needs
to know is that there is a function called `sea_prompt` and it provides text.

This is also making me think, just becuase we are keeping the C core pretty
naive to presentation/policy stuff that does not mean we have to have a bare
userspace. We can actaully write a little Seashell standard libarary in Sea
script. Stuff like git utilities and domain specific stuff that comes up to be
useful. Another benefit of that is that it stress tests the scripting langauge.
Trying to add a utility but its hard to express? That's a sign that the
scripting language could improve. So it starts evolving based on real life pain
points not imagined improvements.

---

## 2026-11-25

Memory architecture is going to change. Currently we store the entire ast in
one arena allocation, and thats generally fine. But we also curretnly store all
expansion results in the ast as well, which is sort of fine for what we
currently use it for but with the addition of functions and potentially large
large long running asts (script files) this is not going to work. Obviously the
first change will need to be separating expansion results into its own
structure so that they can be freed as soon as they are done without affecting
the ast. For example a function may be invoked many times, and its ast must
never be freed while it is active. With the current model that is an effective
leak.

The next change will concern functions. A function needs access to part of an
ast, and it is long lived so the asts life time must correspond to that of the
function. Additionally there may be multiple functions in a single ast so its
not a simple 1 to 1. There are 2 options, first would be to make a copy copy of
the functions subtree. Second is to implement reference, counting. Reference
counting seems simpler, its not for any particular part of the ast, just the
entire ast arena allocation, so we can jsut keep the entire ast alive as long
as one function references it. The downside is small, a potentially higher
memory usage becuase a single function could keep a large ast alive. But its
goes much nicer with the current storage setup we have so thats the one I will
go for.

For reference counting I'm just going to store a poitner to the enclosing
ast inside of the ps_func. That way theres very little book keeping needed
for the reference counting. Just a pair of functions that checks the ref
coutn after each release.

Also thinking about the expansion propogation we have. There might be something
in having multiple intermediary forms and making each stage as dumb as possible.
For example currently expansion does the whole shebang, it interates over
parts, expands varaibles, substutitions, constructs the argv, etc. But that
has the slightly unergonomic feature that reactions to certain failures or
events need to be sent up the chain. For example if a subshell exits because
of an interrupt.

---

## 2026-11-21

Two architectural problems are becoming obvious. First, the life time of the
ast being tied to the expansion result requires recursive descent into the ast
structure in order to clea all the "expanded" flags. This is not too bad but it
probably is part of a larger set of features that would probably like the
parsed ast to be separate from the execution data. The ast can act as the
recipe, which fits naturally with loops and functions where expansion must
occur per invocation of the body asts. If the ast is not tied to the expansion
results, then the execution data can be freed without destroying the ast (using
arena). This is especially important for functions which can be long lived, if
we have to keep the ast alive and keep allocating into its arena thats
basically storing memory for every expansion result until the function is
unregistered.

Another thing is how im currently launching commands. I think there needs
to be some sort of unification between launching a job in the main shell and
launching a job in a pipe subshell. Or at least factor out the launch code,
becuase with the additional control structures we are adding a lot of
duplication is being added in each case. For example in the main shell and in a
pipeline subshell, if, while, for, do while, and functions can all execute.
Really the only difference is that the main shell launches a single command
pipeline. So this should be merged, maybe just in the exec loop, don't fork and
return right after the child pid = 0 path.

Recrusive descent parsing is beautiful. It's self documenting, way easier to
understand, and keeps grammer rules contained to the function that defines
them. Beautiful.

---

## 2026-11-20

Starting to think if, while, for structures are actually doable. Just going
to jot my thoughts. while, for, if, done etc, these tokens can be classified
by the lexer simularly to the is_num classificaiton. The lexer notices that
its potentially special but doesn't try to do any syntactic classification.
Just marks it if it fits some keyword map. Then the parser can quickly check
the flag and then determine if in the syntactic context its actually relevant.

```
$ echo while  # this would be flagged but the parser knows its just an arg
while
```

The parser basically goes over tokens, determines if its a keyword, in
the correct spot, then starts a parsing mode where it expects the syntax
to align with whatever it should be fore the given construct. So token
interpretation changes. For example while loop could be the following.

```
WORD[while], '(', list, ')', '{', list, '}'
```

The "list" is really the highest executional unit so that should be the
first thing I tackle. Thats the thing that makes up the higher level
constructs. That'll be relatively simple. One more token type, move
the bg flag into a "list item" or just move it into the andor list,
because an ast will now have N andor lists, and bam, gucci.

Lets design syntax!

```zsh
$ greet() { printf "hello $1" }
$ greet $(whoami)
```
```
hello Juta
```

---

## 2026-11-19

Process and command substitution! Its pretty neat. Especially process
substitution process group semantics. I was thinking I would need some
weird tracking for process substitutions to always be in the process
group of the pipeline, but apparently the method I currently have is
basically how bash does it. I have this check, which I currently label
as a job being runnable in the main shell, which bash calls a simple
job. Basically execution context determines it and its not the end of
the world if the process substitution is in the main shells process
group.

```
$ /bin/echo <(sleep 100)
/dev/fd/69
$ ps
    PID TTY          TIME CMD
 910447 pts/5    00:00:00 bash
 910479 pts/5    00:00:00 sleep
$ ^C
$ ps
    PID TTY          TIME CMD
 910447 pts/5    00:00:00 bash
```

As you can see sleep stayed in bash's process group and then the subsequent
sigint by the pty driver killed it even after /bin/echo returned.

Another interesting hiccup with -c mode is process groups. Should pipelines
launched in script mode join their own process group like normal?

```
$ ./seashell -c 'sleep 100'
```

If Seashell puts sleep in its own process group what do you think happens if we
then try to interrupt sleep with ^C? Seashell dies but sleep keeps running.
This is beacause the shell (bash in this case) already puts Seashell into its
own process group and tracks that. Seashell then puts sleep in its own process
group (and also does not take the foreground becuase job control is disabled).
So after hitting ^C `SIGINT` simply kills Seashell but leaves sleep running.

---

## 2026-11-14

Parser errors were pretty easy! Restructured the main highlighting loop to
just lex and parse once and now before highlighting a token I just check
if its matched in the err_toks list in the parser, if so higlight as an
error, if not highlight normally.

---

## 2026-11-13

Syntax highlighting is going well. The cell architecture is actually quite
nice, we can add a lot of virtual text stuff thats render only. History
completion was a natural addition.

---

## 2026-11-8

Added arbitrary io number parsing! And fd duplication too cause why not.
Now we can do stuff like this:

```
$ echo "Hello, World!" 2>file 1>&2
$ cat file
Hello, World!
```

Syntax highlighting and better completion logic is going to require some
lexer parser changes. Basically going back to source span offsets. If the
parser stores spans it naturally retains the information necessary for
syntax highlighting, not to mention being zero-copy. The interesting thing
is that the parser would just organize existing spans created entirely by
the lexer into the ast. It would not have to copy anything.

The lexer will also have to not fail fast, It should always return what it
could lex, even on failure. Reporting the failure can store meta data in the
tokens for example for no terminating quote the part can have a flag that
identifies itself.

The first action step is simply preserving spans for all token types in the
lexer. No need to change the entire ownership model at the same time. After
that we can decide to store pointers into the line if we want.

---

## 2026-11-5

Huge progress! Forgot to write these... Just kind of committed to the subshell
refactor and got it done. Don't procrastinate or try to find weird optimiation
or abstractions, I think it just makes things worse. Just tacke it head on.
Don't be afraid to break stuff, you'll progress much faster. And now that it
is done, things are looking good.

Recursive parsing was surprisingly simple, just needed to nest an ast in the
ps_cmd structure and let it have an alternate mode where it's simply a nested
ast + redirections. That supports a lot. After getting the execution logic up
we know have stuff like this.

```
$ (echo x && echo y) | cat
x
y
```

You can basically create subshells that act like 1 process in terms of
redirections and pipelines but are arbitrarily complex shell commands. And of
course state is isolated so you can modify it during subshell execution without
affecting the main shell.

```
$ (set FOO bar && echo $FOO)
bar
$ echo $FOO

$
```

In terms of setting up the execution its quite elegant. My existing pipeline
creation function basically didn't have to change. Its just like another
execution option, like traditional commands and builtins. If the command type
is a subshell, call the same shell_run_andor function that the main shell or
async subshell would. The main shell doesn't care and the same redirect,
stdin/stdout setup applies exactly the same. This is going to make captures
pretty easy because that child process stdin/stdout path is the natural place.

---

## 2026-10-31

This subshell refactor is going to be more difficult then I thought. Not just a
peel of the bandaid kind of ordeal. The limits of my systems understandings is
showing. Particularly in a systemic process of modeling a complex system. I
really have just been winging it, and that works when the system is relatively
simple, but now I have a concrete goal, but one that challenges a lot of the
assumptions of the code base so winging it wont cut it. I have a couple ideas with how to proceed.

First, in order to understand the current code base better It may be wise to do
a little bit of an expiriment. Recreate the smallest possible end to end
version of the shell, using only the modular parts. That will really define the
boundaries of the shell and show where the connective tissue of the code base
really lives. In particualr defining the job table module more explicitly will
be good. With the new synchronous design the job table can take on much more
responsibility.

Second is to do study on a mature shell implementation. I'm at the point where
I am having so many questions about other implementations that a dedicated
study is probably worth it. When I'm implementing a feature and 15 queestions
come to mind about how another established shell solves this, I think thats a
sign that going through another implementation holistically might be
beneficial.

Maybe going through each subsystem in Seashell and just challenging the design
could be good to. Seeing what could be made simpler, comparing it to an
existing abstraction, etc. A bunch of small local improvements/simplifications
may make it easier to do the refactor.

---

## 2026-10-30

Lots of architectural thoughts today. One of the big questions is if an
async andor chain should have a delegator process managing it. That has a few
good upsides and some downsides.

- **Consistent process group**

Because the delegator process runs for the lifetime of the andor chain, the
process group stays valid. Currently, Seashell creates a new process group for
each pipeline stage of an andor chain, foreground or background.

- **Simpler job control implementation**

There would be no need for a plan list. All andor chains would be handled
synchronously. The delegator process would synchronously execute each
pipeline, and the main shell would just treat it as a normal background job
with one process.

- **Natural execution of async andor chains in command mode**

In command mode, the following is expected to return immediately but eventually
print x.

```
$ ./seashell -c 'sleep 5 && echo x &'
$ x   -- prints x after sleep finishes
```

Currently, Seashell needs to take a special path and fork manually due to the
main shell tracking async andor chains. If the main path used a delegator
process, then Seashell could take the existing synchronous path.

- **More difficult per-process job control reporting**

Seashell currently receives all wait statuses for every individual process,
allowing it to report detailed per-process messages. For example, this:

```
$ sleep 1 && false || true &
[1] 1137808
```

Produces this:

```
[1] done             sleep 1 &&
    exit 1           false ||
    done             true
```

Bash, which uses a delegator process produced the following from the same
command. Notice that it reports on the job as a whole.

```
[1]+  Done   sleep 1 && false || true
```

With the delegator process forking for each command, Seashell loses access to
the wait statuses. Getting that information from the delegator seems like an
easy fix, but this has difficulties.

For one, the delegator process itself can be killed, stopped, or continued by
job control signals. It can't report the wait statuses it receives if it's been
stopped or killed.

It also removes the nice property that the main shell can treat the async
andor chain like any other job. There would need to be extra metadata
associated with a job that happens to be an async andor chain.

This missing abstraction seems to be forking an intermediary subshell to carry
out certain tasks. It's a separate question on how much Seashell should rely on
it, but it definitely should exist. This makes command mode, captures, and
certain types of async execution considerably simpler.

**Interesting side note about suspending andor chains.**

Initially Bash launches the first pipeline in the interactive shell but if it
is stopped it is treated as if it failed in terms of the andor operators.

```
$ sleep 5 || echo failed
$ ^Z
[12345]
failed
$   -- sleep is still stopped!
```

In order to get the expected behaviour you explicitly request a subshell. That
moves the entire andor chain to the intemediary subshell path so stopping and
starting it beahves as you would expect.

```
$ (sleep 5 || echo failed)
$ ^Z
[12345]
$ bg %1
failed   -- waits for sleep
$
```

We will need flags for subshells in order to disable job control messages
particularly when its partaking in command substitution (`<()`/`$()`).
This is becuase job control messaging is expected when we use a subshell
internally for async andor chains and with `(cmd)` syntax in a command.
But for something like `echo $(sleep 1 &)` it does not make sense to
report on the inner subshells status.

For the delegator subshell for async andor chains, I will need a version of the
waitpid/job table loop that disables job control. That effectively means that
continue/stop events will be discarded. That may be as simple as changing the
flags passed to waitpid, and having an early return in the print function.

Bash uses the following. So instead of sh_env.subshell being a simple boolean
it stores more information with a value of 0 meaning not a subshell. Then the
additional job_control for explicit disabling of job control semantics when
necessary.

```c
waitpid_flags = (job_control && subshell_environment == 0)
                  ? (WUNTRACED | WCONTINUED)
                  : 0;
```

subshell_environment is a integer bit mask with the following flags:

```c
#define SUB_ASYNC   0x001 // Asynchronous command, e.g. cmd &
#define SUB_PAREN   0x002 // Parenthesized command group, e.g. (cmd)
#define SUB_COMSUB  0x004 // Command substitution, e.g. $(cmd) or backticks
#define SUB_FORK    0x008 // Forked child executing an external command
#define SUB_PIPE    0x010 // Subshell executing a pipeline element
#define SUB_PROCSUB 0x020 // Process substitution, e.g. <(cmd) or >(cmd)
```

For command substutition the process should be suprisingly simple.

- **Lexer changes**

Add a simple iterative parser that detects an opening parenthesis and finds the
matching closing one. Simply count how many you have and stop when the count
reaches 0, with some quoting rules so quoted parenthesis don't affect the
count.

- **Subshell execution**

If you are executing the command synchronously set up the subshell so that it
writes to a pipe you own, and wait for it. Then when it finishes you exec the
command. This can be done directly in the main shell if its a simple command
(single cmd, not async).

If its asynchronous or a multi command pipeline the subshell must manages the
expansion before execing. For async the reason is simple, the shell can't block
on \$() while launching the async job.

For pipelines the expectation is that each pipeline child runs concurrently, so
to avoid the situtation where the main shell blocks waiting for an expansion to
complete before having started each pipeline process, the subshell manages
expansion.

---

## 2026-10-29

A couple of good additions today. We're almost ready for 1.0!

Tab completion now uses expand_seg(), so expansion is variable aware. That
allows ~ based completion, and also any shell varaibles you define can
participate in completion.

```zsh
$ cd ~/[TAB] -> $ cd ~/Pictures
$ cd $HOME/[TAB] -> $ cd ~/Pictures
```

Added alias expansion that happens at the parser level. That means aliases can
contain arbitrary shell contructs like pipelines, redirects, etc.

```zsh
$ alias p 'echo -n abc |'
$ alias count 'wc -c'
$ p count
3
```

```zsh
$ alias p 'echo 123 >file'
$ p
$ cat file
123
```

Aliases expansion is restricted to words with a single unquoted segment in
command position.

```zsh
$ alias greet 'hello, world'
$ echo greet # No expansion
$ gr'ee'"t" # No expansion; execs greet
```

Added a table for variable exports to the configuration file, which can now be
hot-reloaded with the new `reload` builtin. Reloading is usually additive. If
you remove an export it wont actually be removed until you restart, but if you
add one or modify an export it is reflected immediately.

---

## 2026-10-26

Realized that prompt styling, color, attributes etc can be done quiet easily
without changing the byte editor model. Becuase the prompt part is immutable
anyways, I never edit it, I can just render verbaitem what they give and not
worry about it.

There might be some interesting possibilities with writing a test harness with
C + embedded lua. I should check out Criterion, apparently it does all the cool
auto registration stuff that Fixtures do and its all in C. It has process
isolation by default. A test harness could be a next project, and something I
will actively use. Getting rid of the Unity dependency will be nice.

In particular I think starting with the Pty tests is a good place to start.
Its the most useful, and plays well with lua. Its a pretty tight api, with
well defined methods, but its a bit painful to work with in C. So I keep the
vterm assertions, polling, test data collection for the debugger in C but
use lua for test writing and the fixtures.

This is basically just C code trying to look like a scripting language:

```c
TEST(shell, prompt_after_launch_bg_cmd) {
    vt_send_str("sleep 100 &\n");

    assert_term(2, PROMPT_LEN,
        PROMPT "sleep 100 &",
        "[1] %d",
        PROMPT
    );
}
```

Instead, we could just have a scripting language...

```lua
test("prompt_after_launch_bg_cmd", function(t)
    t:send("sleep 100 &\n")

    t:expect_screen(2, 2, {
        "> sleep 100 &",
        "[1] %d",
        "> "
    })
end)
```

...and all the benefits that come with it like not having to maintain C
assertion macros, getting dyanmic test registration, no compilation rules or
build targets, and no need to recompile after changing a test.

Meta test writing gets easier too, for example if you want to "fuzz" test
something and send x different strings that should all produce the same output.
You can just generate those tests in a loop becuase lua functions are first
class objects. In C that would require custom logic.

---

## 2026-10-25

Going to go with embedding lua for the configuration file. Don't feel like
making some custom config syntax I have to remember and It'll be nice to see
how embedding lua works. At first I'm just going to define the config as a
single lua file that returns a table. Then I don't need to register any
functions with lua, I just read the config get the table, and then go from
there.

One really nice feature is that prompt customization gets way nicer and also at
the same time simpler. Instead of needing custom C logic for the prompt, I can
move basically all of that into a config option. Such as a lua function that
just returns a string. Then everytime I want to display the prompt I simply
call that function. That allows for dynamic prompts too like cwd, git info, etc
all while keeping the C implementation dead simple.

You can probably expand lua use more broadly for internal use as well. Like
things that are annoying to implement in C can be done in lua. Then eventually
you could write custom lua modules to make certain application specific things.
For example for seashell I could imagine a lua module for git operations, so
that you don't have to reinvent the wheel just to get git info in your prompt
styling.

---

## 2026-10-24

Starting to think about library design more. If a library has global state in a
c file, it raises a quesiton. What happens if 2 dependencies rely on modifying
that state? For example 2 libraries that both depend on the same logging
library. If they both assume they own the libraries state they might overwrite
each others changes. So It may seem sensible that library state is immutable
and you must interact through an instance api if you need custom behaviour. But
then that has its own problems, what if an application wants all of its
dependencies to use the same logging policy? Now you have 3 different potential
logging policies.

Instead It may be the best to rely on a mutable global state but with the
invariant that the top level application be the only that gets to mutate it.
That has 2 nice properties. First, the application does not have to rely on the
instance based api just to get custom behaviour. Second, policy propogates. The
libraries would have the rule that they must never modify library state but
they are allowed to use the configured defaults. Then if the application
changes the log message style, no changes are required for the dependencies to
also inherit that change. They simply keep using the default api but now the
default api uses the application configured state.

---

## 2026-10-23

Thinking about allocators next now that the linc lib is coming together. I
think I'm going to expose a allocator module and interface rather then be
something entirely managed by the library. Then each application can manage the
life time of their special allocators. That makes shared use a lot easier too,
for example multple dynamic arrays all pulling from the same arena and then
being destroyed all together. The application just explicitly models it.

At first I think the goal should be the simplest possible allocator contract.
You don't want to promise too much (calloc, realloc, etc) because then every
allocator now has to provide every mechanism which might be awkward for some.
Really at first I think you just need alloc(size), and free(ptr). Then you can
make wrappers on top of the core contract that implements conveniences if you
need it.

If you request a realloc, the wrapper layer can just check is the allocator
among the ones that have a specialized realloc implementation? If so use it,
if not just alloc-copy-free. The api use to the container is identicle.

---

## 2026-10-22

Xmake has made me 180 on the header only approach for linc_tools. Now that
its much nicer to manage builds, I'm going to go back to the traditional
library layout with sources files when needed. Then each aplication can
simply list it as a static library dependency.

Also learned something about includes. "" basically only changes 1 thing.
The directory that the source that has the #include directive is searched
first before standrd include paths and -I flags. So if you had math.c and
math.h in the same directory you could do #include "math.h" and that would
resolve your own. The benefit of this is if you have a internal use only
header file. You could store that header inside src/ and then include it
with "". Then there is no extra -I flag you need to pass.

Related to includes, for linc_tools, a way to simplify build semantics while
also providing namespacing for files is to use library directory prefixes.
So #include linc_tools/array.h, etc, so if everything requires you to use
that prefix then all you have to provide is -I(path to linc_tools/).

For linc_string I'm going to have an initializer that sets the data poitner to
a "" string literal. Then I can use capacity to determine whether or not I will
need to actuall free the string. That guarantees that the pointer is always a
valid c string literal and no more explicit init call. For consistency I'll
probably do the same for the array even if it just expands to {0}. Something
like this.

```c
linc_string string = LINC_STRING_INIT;
linc_array array = LINC_ARRAY_INIT;
```

---

## 2026-10-21

A build system abstraction could be a cool project. Something like Xmake/Meson
lite. Makefiles are cool and all as long as your projects are simple. Or you
have written very many of them. If it turns out to be untennable I will still
have leraned a lot about the core problems of build systems which is still
beneficial.

The first milestone is literally just collecting C files, compiling, linking,
and then producing a binary. Then dependency tracking, then making it
efficient.

For now im playing with Xmake. It is pretty nice. Just being able to do basic
expression manipulation with a high level language is worht the change alone.
Porting Seashells make files was very easy.

Xmake also can automatically generate compile_commands.json! No more piping
make output through bear, and aliasing, yadda yadda. Xmake can just generate
the file based on the target source and cc info.

Not only nicer to write, 2 pretty big correctness improvements came by simply
porting my existing makefiles. I wasn't even aware of how I was fixing them
while porting it just did after I expressed the old make files in Xmake syntax.
Xmake detects when a compliler flag has changed, which target it depended on,
and recopmiles. My old makefiles simply reported "nothing to be done". Removing
a source triggers relinking. Also becuase Xmake automatically tracks outputted
targets, Xmake clean automatically cleans up the target_bins executables for
free as well.

---

## 2026-10-20

Some really nice architectural improvements came from coalescing andor chain
messages. Initially parent shell builtins weren't being printed properly and I
realized I would need to copy the command argv for the builtin. So in
queue_builtin_exit_event I pushed a pview, copied the argv, and then realized.
There is no special case anymore. It's just a normal job event.

The only reason I even had the distinction before was becuase It seemded like a
simplification by not including it. I didn't need it, and the workaround was
one simple boolean!

That turned out to make things more complicated because now every path that
relied on some memory allocation had to guard against the event being a
builtin. Now that its all normlalized I was able to remove all of those, and
everything goes through the common path. Much nicer.

I feel like the takeaway is that even if a local decision seems simpler, the
actual cost of complexity usually lies with the external effects of it. So, the
builtin boolean was inticing. Just add a little simple piece of state, and move
on without having to copy the argv and pview for no reason. But the external
complexity cost was much higher. Now the system as a whole has to reason about
another piece of possible state. And it turned out I needed that information
anyways. (See c39f82f)

---

## 2026-10-19

Making the executive decision to start going for "1.0". There are a lot of cool
ideas I could still add but I don't want to start feature creeping. We already
went far beyond the initial goal, including a full pty input parser (complete
with utf8 decoding, csi framing and interpreation, and terminfo parsing with
unibilium) for the line editor and resize calculations, a pty test harness with
regex based vterm state assertions and valgrind integration, a 4 panel ncurses
backed debug ui for post test anaylsis (with a custom window splitting engine),
vim binds and context aware PATH and file completion, and not to mention all
the utilities we've collected linc_tools.h.

"1.0" really is just putting a stop to active feature development. I'm going to
switch to bug fixes and small polish over time. I'm actually going to try and
daily drive Seashell becuase suprisingly to me it actually does most of the
shell things I need. So thats a good way to discover bugs and usability
annoyances. And I can still easily pop into zsh from my own shell If I ever
need to.

There are a few final wrap up items.

- Documentation. I may step away from this project for a while so I will thank
  myself If I write some for the me in the future that forgets all of the weird
  conventions I have that I only remember becuase I use them every day. (I will
  surely remember those clean, terse identifiers...)
- A small configuration file for prompt style, some shell options, and command
  aliases.
- A couple more binds for the line editor

---

## 2026-10-16

Apparently nobody supports CPR. I thought the ambiguity problem was kind of
annoying becuase you need to support some sort of CPR pending state where your
parser interprets the Mod+F3/CPR sequences differently but apparently most
people just handle this by not supporting CPRs at all. Libtermkey does this.

Neovim does this too, which is less surprising becuase neovim is a full screen
application so it likely doesn't need CPRs.

Suprisingly even zle doesn't support it. I thought for sure that zle would need
this capability considering that it is not a full screen application but still
seems to know stuff that would require a CPR, for example, knowing that it
needs to draw a newline after a program left the cursor somewhere weird.

Zsh gets around this by using various tricks to never actually require
explicitly asking. For % printing when the prompt is not left on a newline what
it does is to first print % unconditionally, then print as many characters as
there are columns. That gurantees that if the cursor is on any other column
besides the first, it will wrap once. It then simply positions the cursor at
the start of the line. So if the cursor was already at the start it just prints
to the end of the line and returns, clearing the % at the start position in the
process. If it wasn't it causes a wrap leaving the % on the previous line.

Interestingly Nushell basically calculates the new start row after a resize
just like my implementation. It uses a CPR (non DEC) to get the cursor position
after a resize then uses it to calculate the relative amount of rows from the
start position. CrossTerm, the terminal ui library that Nushell uses, doesn't
actually handle the Mod+F3 ambiguity. It goes the opposite route and rejects
Mod+F3.

I really like the simplicty of just not supporting one or the other. No weird
coupling between the parser and the application. The parser shouldn't need to
track whether a CPR is pending. It should just parse bytes based on a fixed
(not including terminfo) grammer.

As to which way I'll go, rejecting CPR or Mod+F3 combos, I'm not sure.

Rejcting CPR seems nice becuase there is a non ambiguous cursor report. The
problem is that it is not nearly as universally supported as CPR. Notably *my*
emulator, foot, does not support DEC style CPRs. So If I go with this approach
I will probably have to remove all cursor position reports from the line editor
and rely on heuristics for calcluting start positions after resizes, and tricks
like zsh's % pattern.

If I go with rejecting Mod+F3, well, I just lose Mod+F3. Personally I don't
even use F keys at all let alone modified variants so this route seems
tempting. I can keep my Nushell like resize handling and still have a
deterministic parser. It does seem a bit rough to just flat out not interpret a
key though. Plus more and more emulators may start supporting the non ambiguous
DEC style CPR.

---

## 2026-10-15

Apparently in unibi the shifted f keys correspond to f13-24 so for now,
until I come up with a better system I think I'll just drop them from
the trie and I can explicitly recognize them If I want. Then my csi
parser can set precedence, for example if a cursor position report
is pending.

This is the table of keys that collide with CPR. Basically every possible
combination of F3.


| Key | Shortcut | Escape Sequence |
|---|---|---|
| `unibi_key_f15` | Shift+F3 | `ESC[1;2R` |
| `unibi_key_f27` | Ctrl+F3 | `ESC[1;5R` |
| `unibi_key_f39` | Ctrl+Shift+F3 | `ESC[1;6R` |
| `unibi_key_f51` | Alt+F3 | `ESC[1;3R` |
| `unibi_key_f63` | Alt+Shift+F3 | `ESC[1;4R` |


Also a thing to remember, If you sleep for too long in a test, a cursor
position report could time out. Thats just because the test code is
sending the acutal cpr bytes to vterm. So if we sleep, yeah, no good.

---

## 2026-10-14

Unicode support is coming! A good architecural change might be to start
centralizing even more. I have scattered references to the invariant that 1
byte is 1 cell, which is annoying. The underlying data respresentation might
change a lot. I might start supporting, multi width glyphs for example so even
later invariants that seem stable might change. the solution should allow
future changes to what ever data representation emerges tonot require changes
in a 100 places.

My idea is to have 3 separate stages. The first is the logical commands layer
where actions are simply queued but don't actually change anything. They simply
describe the operation they want based on the current logical in a high level.
It will have no understanding of the data representation or terminal specific
details. Then all updates will go through the state update layer which takes
the set of queued actions and applies them all. It will update the line byte
buffer, cursor position, editing mode etc. Then once all of the state is
changed the renderer will recieve an immutable reference to the state and
simply refresh the screen, moving the actual terminal cursor, redrawing the
line, etc.

Also suprisingly (to me), the implementation can already handle any utf8 data.
It conversts non printable ascii to a sentinal. So if, for example, you paste
or type the fire emoji (which is 4 bytes) the shell prints ``????``. It is not
codepoint aware so you can still delete arbitrary bytes from it and create
malformed unicode, but it's still fully functional. Just no rendering. If you
then run ``echo ????``, the fire emoji prints normally. Becuase why wouldn't
it? It's just data at the end of the day. Really only the terminal needs to
know how to render it.

```zsh
~ > echo ????
🔥
~ >
```

---

## 2026-10-13

For unicode rendering the problem is not as simple as I made it out to be. Even
with a full UAX #29 implementation with full unicode property data lookup
tables the actual render width of that grapheme is still not determinable.
Gross! Zsh straight up doesn't work with some graphemes and Neovim basically
guesses, accepts it might be wrong, then offers a way to actually validate.

A possible solution would be to have some sort of initialization probe. It
rapidly writes various categories of grapheme that are known to be rendered
inconsistently and stores a table. Then you can query it based on grapheme
to determine what cell witdh the terminal actually renders.

The two real solutions to this problem are the Unicode text terminal working
group (TTWG), and the kitty text sizing protocol (OSC 66). Each takes a
different direction. The TTWG is basically trying to standardize algorithms
and cell widths where OSC 66 lets an application specify to the emulator
how many cells given text should take.

Regardless I think I still want to write a full UAX #29 algorithm. It'll be
good to learn it, and should be fun. I can always just use utf8proc after
if it turns out to be a hassle. But the fact that unicode gives you machine
readable property data pinned to a version with the associated conformance
suite makes me want to write it. We can deal with the width problem after
we get there. (unicode.org/Public/)

As for the printty overhaul good progress is being made. We have a basic csi
"recognizer" up. Its pretty naive but it gets the recognition and splitting job
done. Next is going to be writing the decoder for the paramtized section, then
finally we'll integrate it into PrinttyInput. Should be fun!

---

## 2026-10-12

Going to need to revamp Printty's parsing acrhitecture. The biggest discovery
is that I can make a csi parser that can reliably parse arbitrary csi, without
actually knowing the semantic meaning it. That buys a nice separation of
responsibilities. The parser can just recognize and encode the csi and passes
it to another layer which does the actual semantic anaylsis. Unknown csi?
parse it and choose what to do with it. Forms a mouse type? Create a mouse
event at the semantic layer. etc etc etc.

The csi grammer is actually pretty simple! Its core form is:

**CSI P...P I...I F**

Where CSI is the leading prefix, P...P is the paramatized section (which has
its own subgrammer and is optional), I..I is the intermediary section, which
defines the semantic meaning of the sequence, and F is the final byte which
delimits the sequence.

For a first implementation I want to simply implement a csi recognizer and
categorize each section. Something like:

```c
struct csi_data {
    uint8_t *param_str;
    uint8_t *inter_str;
    uint8_t final;
};
```

Then the param_str parsing (the tricky part) can happen separately. Also it's
good to have this separation becuase for kitty keybaord protocol support the
only difference is parameter string decoding. Everything else is the same, like
byte ranges and data sections, so the parser would need no changes. I would
just hand off the parsed param_str to a different parser that is aware of kitty
stuff.

An interesting thing to note is that the intermediary bytes generally are
only length 1 even though the spec allows multiple. And the final byte isn't
just used as a delimitter its actually used primarly as a semantic command
identifier as well.

So you basically have (final byte range) * (intermediary byte range) unique
events with just 1 intermediary byte. In fact a lot of sequences have 0
intermediary bytes. That gives (63) * (16) for each possible intermediary, then
another 63 when you omit the intermediary, giving 1071 possibilities.
libterminfo doesn't even support multi byte intermediary sections!

---

## 2026-10-11

I'd say I'm just about coming to a good place with the line editor. I have
basic completion that is semi-smart about file vs PATH, and also history.
Thats the bare bones I think. I don't want to add too much becuase there
are going to be some big architectural changes once I start adding multi
width unicode support.

The biggest being wcwidth greater then 1. I could go even simpler and not only
reject multi code point graphemes, but also reject ecodepoint singletons if its
wcwidth is not 1. That allows me to still work with the really nice invariant
that 1 byte = 1 character cell. GPT estimates that ~93% of singletons have a
terminal width of 1, when weighted by usage in multilingual web text.

---

## 2026-10-09

Fixed the harness race condition! It turned out to be a stale synchronization
point. The harness was asserting the cursors position that happened to be
correct after the final printf(" \x1b[1G"); call in input_draw. That let the
pty test harness immediately proceed to the resize call before seashell was
actaully done with its redraw. It happend to be in the correct position becuase
the cursor offset was also at the end of the line, so the final move request
to the cursor offset was sent, it was sent to libvterm *after* it had already
resized.

One way to make this come up less is to assert both the temrinal state and
the cursor position at the same time *without* and mfd reads in-between.

But the real fix should be to write the tests in a way that guarantees the
final data written for a given synchronization point changes the state in a way
the assertions need to pass. I definitely do not want to make seashell itself
aware it's being tested so explicit synchronization points are a no.

Also considering switching to libghostty-vt instead of libvterm. Its newer, and
seems to be more actively developed. Some nice benefits are that it direclty
exposes stuff like the wrap pending state and the scrollback line count. It
also doesn't have the \b,\r wrap pending bug we found. Neovim is also switching.

It could be interesting to start experimenting with fuzz testing. A lot of
functions (including the new word object ones im making) are kind of tedious
to write tests for. Fuzzing might make this a lot easier/cleaner.

---

## 2026-10-07

Turns out the sc/rc is really easy. There isn't even a value you have to
unpack like the cursor position request. You just write the capability.
So my new start position calculation for resizes that reflow is basically
just writing unibi_cursor_save in new_start_position(), then when a resize
happens writing unibi_cursor_restore in update_start_position().

But there are now additional things I'm discovering will need to be considered
that are implementation dependent. For example if the restore operation is
reflow aware, what happens if the saved cursor position is pushed into the
emulators scroll back? There are 2 plausible results, the cursor is just set
to the top left, or the emulators scroll back would scroll to facilitate the
request. But now there is additional implementation specific possibilities
beyond just simply, is rc/sc reflow aware.

Learned another emualtor behaviour. The way you write to the emulator actually
effects if it thinks that text should participate in reflow. It has a concept
of "soft wraps" and "hard breaks". If you are in the last column but not the
last row the content will be logically connected as one line if you keep
writing normally. If the next character you print is a control character then
the subsequent text written at the next line will not participate in reflow.
It only does if you keep printing normally.

---

## 2026-10-06

Figured out an interesting quirk of the vterm resizing algo. After a resize the
cursor is not just wrapped based purely on its own row/col. It's based on its
row and column as well as the "content width" of the line that it is currently
on. For example, if the content line is the following, with your cursor as 'O'
and - as whitespace:

xxx---O

And you get a resize to 4 cells, the cursor does *not* wrap around to the next
line because the content was never wrapped. Instead, the cursor is just clamped
to cols - 1, resulting in:

xxxO

So apparently this, and other reflow quirks, makes resize handling impossible.
That's sad. Every emulator can have a different reflow algorithm, so it is
generally not possible to reliably predict the new start position after a
resize based on the post-resize terminal state. That example I showed might not
be implemented like that on every emulator! Some may wrap the cursor anyways!
Some may not!

Zsh solves this by simply not attempting to calculate the new start position
based on any post-resize state. It just uses the old vertical line delta to
recalculate the new start row.

The con of Zsh's approach is obvious: you are going to be undercalculating the
prompt's start position any time a reflow occurs which leaves the previously
rendered line data above you.

The benefit is that you will never (I think) overwrite previously drawn
terminal state that was not part of your output. The max start position you can
calculate is limited to what the difference was before the resize. This also
has the cool side effect that if the terminal is unresized back to the original
position, you will re-render the line from the very first start position, thus
undoing the visual error. Of course, it will come right back every time a reflow
occurs.

I'm going to go with Zsh's approach. I think it's much better to be
deterministically ugly but safe, then prettier most of the time but randomly
corrupting.

Apparently there is a proposed fix that could deterministically calculate the
new start position (zsh.org/mla/workers/2019/msg00561.html). The idea is to use
the sc/rc capabilities which allow you to save and restore a cell as a
reflow-aware anchor, so you would always save your initial prompt position,
then after a resize simply ask the emulator for it back and render from there.
Of course, because emulators are annoying, they all implement it differently.
Some do implement it with reflow awareness, others don't.

Apparently, a good amount of the modern emulators do though. foot, kitty,
Wezterm, ghostty all implement it the nice way. Notably Alacritty doesn't.
Interestingly there isn't much discussion about this and the existing
implementation could allow it, so maybe it could be a PR. That would be a cool
contribution, though probably very difficult. Also there was actually one
issue bringing exactly this up, (github.com/alacritty/alacritty/issues/5214)
and it was closed pretty quickly so maybe its unwanted.

Because I do use foot, I will actually try out the sc/rc method and see how it
feels. The Zsh method also has the additional benefit of simplicity, but if
it's as simple as unpacking rc in Printty, why not? Though I should have some
kind of warning.

Also on another note, Mike Wielaard commented on my valgrind bug report
(bugs.kde.org/show_bug.cgi?id=526648) which is pretty cool.

---

## 2026-10-05

A signal no longer cancels an entire and or chain. It simply sets the success
boolean to false. Overall a job being signaled (at least one process terminated
by a signal other then sigint) has changed from generally fatal for the andor
plan to simply causing a job control notification. We also additionally print a
job control notification after a pipeline is signaled even if we subsequently
continue the andor plan.

Rolled the prompt into the line editors buffer. Now redraws are simpler,
especially handling resizes. Instead of having to remember the prompt len,
then calculate how many times the prompt len is longer then the current
terminal size and add that to the rows, we simply calculate the new start
position based on the lin length, and just draw the entire thing in one shot.
Also redrawing after an async job control message needs less coordination.
Becuase the line editor owns the prompt, all the shell needs to report is
that it needs a new prompt and the line editor draws it.

---

## 2026-10-04

Fixed the bug. Turned out it was all the pty test harnesses fault lol! My
old assumption of just simply blocking for the shell to write any remaning
shennanigans to the mfd was wrong. It was actually waiting on a dsr response
and then subsequently failing. That was a headache becuase the symptoms of 
it were so weird. First all tests show as passing but some take 1 second.
Then I realize its becuase printty_get_cursor_pos is failing so I start
interigating that code. But it turns out its failing because of a timeout.
Now I start thinking its vterm not sending the response back correctly.
Then I start wondering why the test still shows as passed even if its
failing, etc etc.

The solution is to change the delete_shell function to poll on the mfd,
and in fact in any place we sleep for an assertion. We always need to be
polling the mfd in order to facilitate the dsr communication. A multi
threaded approach might be simpler but for now this model seems to be
good enough.

Also apparently valgrind has an option to track linux file descriptors.
Wow! thats really useful. See --track-fds.

Also something interesting to think about. If I make a test that runs
a builtin that is not run in the shell, if that builtin has any valgrind
errors it will actually change the exit status of the subshell to 99
when run under valgrind. That can cause a test failure even if it was
supposed to just be a leak failure. This is actually not necessarily
a bad thing becuase if it didn't change the exit code the test might
just silently pass without seeing that the subshell leaked.

---

## 2026-10-03

The pty test harness buys some nice testing capability. For example for line
wrapping stuff, resizes etc, I can set the vterm emulator size itself instead
of just the pty. Then my vterm state assertions can directly assert expected
terminal state after wrapping/resize/redraw.

Surprised with how smooth line wrapping turned out. The fact that I only ever
have 1 line in my buffer and nothing further down the emulator makes for a nice
invariant. I can just work purely in the semantics of a single line, rely on
the emulators autmatic wrapping of text and just simply compute cursor position
after each edit based on the terminal size and its offset from the initial pos.

---

## 2026-10-02

Partial lines are now redrawn, it wasn't too bad. But I definitely feel like
the architecture needs to be more unified. I currently have 2 sources of truth
for prompt drawing and output. The process signals function which has some
newline prints, printing of job control messages and prompt printing. I think
the model can be made simpler If the input module owns more of the state relating
when to redraw prompts or if the prompt has been upset.

For vim style line editing we'll need to do a couple things. First will be
figuring out which non standardized terminfo capabilities correspond to changing
the cursor style to beam/block and adding a Printty wrapper function for it. Then
its mostly just logical stuff like making the word boundary detector adding normal
and insert mode, and some binds. Nothing crazy just the basics like w,b,f/F\[n\],
x,dd, and perhaps diw/daw. Insert mode itself is easy, just basically what we
already have.

Going to need to enforce a different max cursor position in normal mode.

---

## 2026-10-01

Realized we do not need to track the prompt being dirtied anymore which
is really really nice. Now that we have printty to query the cursor position
when we reclaim the terminal (and even while we have it, think background
jobs printing to the terminal) we can simply check at the time of prompt
drawing whether or not we need to print a newline. Amazing. That simplifies
job tracking logic a lot although unifying the model to include Printty will
probably be a bit challenging.

Fixing lots of little annoying things today. I accidentally capped vterm cols
at the size rows should be so tests were failing seemingly randomly. The tests
were comparing against a fixed assumption of line length so when the emulator
wrapped they of course failed.

This todo item:

- [ ] Why does having an instance of seashell running cause test failures?

Now makes sense (I use a tiling window manager)...

Also finally fixed that weird redirection leak. I was simply not handling
redirection properly. I was passing in a compound literal for argv, and
basically filling it out and returning it, causing a leak. Debugging that also
lead to a realization that If builtins have any redirections then they should
not run in the main shell because we'd have to modify the main shells file
descriptors. Added that extra condition in launch_jobs builtin path.

Next up should be having the line_editor state persist so we can redraw if
we are interupted by a signal. That'll involve moving line_editor global or
into sh_env becuase we don't always want to keep it. For example on sigint
we do want to clear it so we'll need to have access to the line_editor state
within the process_signals function.

---

## 2026-09-30

So far so good with Printty. Defining the boundaries of the event loop
code and the core input parser is a bit tricky but I think its important
for it to be well defined. Testing is also another thing that is going to
be good to set up right. Because Printty is very involved with the terminal
it is definitely going to make sense to set up a pty test harness similar
to seashells. With a proper pty and vterm I can test pretty much anything.

The only snag is that I use unibilium and vterm doesn't really expose a
terminfo capability file that I can initialize Printty against but as long
as I use the bog standard sequences I should get away with unibi_from_env
with foot. foot is pretty minimal anyways I don't think its exposing too
many exotic sequences.

Also if it does become a problem or I need proper termino support later
It shouldn't actually require rewriting the tests, just changing how the
setup fixture initializes Printty.

---

## 2026-09-29

The trie data structure is going to need to be made more specialized. In order
to centralize vt data payloads + regular static sequences I need a trie that
can have a node type that corresponds to a data type so I can match against
digits. For example ESC [ %d ; %d R, could have nodes \x1b, [, DIGIT+, ;,
DIGIT+, R. This makes everything goes through one parsing structure rather then
needing a separate regex matcher.

Another cool consequence of setting up terminal requests is that becuase we
can ask for stuff like cursor position we can actually react based on the state
of the terminal when a foreground process returns. For example normally if
something runs like echo -n, seashell currently has no idea. It just assumes
that when a program exits it leaves the cursor on a newline at column 0 and
redraws the prompt. Once we own the line editor we can actaully ask where it
was left so no matter where it was left we can redraw the prompt nicely.

Here are some architectural questions I had with seashell and my eventual
answers. (I want to move this out of the repo)

- What happens if an interactive termianal program (that modifies termios) is
  suspended via SIGSTOP or doesn't handle SIGTSTP?
    - We save the initial state and restore it. vice versa for the shell.
- Should job_state manage job id assignments?
    - No need for now. A andor chain asks for the same id immediately and
      synchrnously after the last job in the chain has ended so it will always
      be available.
- Should we allow $ to show up inside of variable key/values?
    - Hell no.
- Should we enforce encapsulation using opaque pointers?
    - Forgot what this was in reference too. But thats more of an api decision.
      Just don't access state when you shouldn't, easy!
- Should we enforce obj init failing means its ok to call obj free?
    - Yes. But for types where it makes sense. For example the dynamic array.
      It's already super simple and has the very nice of property of it being
      zeroed out is valid state.
- Should functions that mutate state revert the changes on failure?
    - Currently not really worth it. For most errors they are fatal which
      brings EVERYTHING down so why bother? If that ever changes we would need
      to think about this.
- Should we make a light emulation layer so pty tests don't just compare raw
  bytes? For exmpale converting bytes into operations like mv_curs_up(1),
  erase_line(), etc. Then comparing the actual screen state rather then just
  raw bytes being identicle. The pty test harness could then interact with the
  emulator instead for example feed(...) -> cells\[x,y\] = "..." See libvterm.
    - Not make, but yes! vterm.h is awesome and buys basically exactly this
      without having to actaully build the thing.
- Is fg_jid enough to replace the subshell boolean?
    - No! Definitely no! Even if there wasn't any cases where they diverged
      they are semantically different enough that its worth keeping them
      separate.
- Is the simpler void * dyn array strictly just better?
    - For this project and the data structures I use (lots of nested dynamic
      arrays, no arenas) I think the generated typed ones are better. If not
      everysingle time I needed to do nested access I would first have to
      define a variable, then from there do access. Even just doing that once
      is a pain.
- Should we make some read/write wrappers? to alleviate potential mixing of C
  streams and linux fd's as well as buffering issues.
    - Yes! Its a todo item in the linc_tools library.
- Should we expand 1 andor chain at a time?
    - We could but I don't think it buys much. Its cheap as hell to expand the
      entire and or chain at once so even if we don't use it its whatever. It
      buys simplicity.
- Should we allow add_jobs to free pline_data
    - This is now a thing. Mostly because we actaully pass in pline_data in
      order to get the command names for richer job builtin output.
- Should we make x-funcs err_exit directly on failure
    - This is now handled by the xfuncs module from linc_tools.

---

## 2026-09-27

Need to redo tests. Vterm tests should be the main way to test unless I want
to do a lot of work comparing unibilium sequences which seems not nice.

Also I need my parser to recognize cursor requests. Maybe other report style
sequences we'll see. Going to need to make the parser aware of report style
payloads. Fun.

Look into signalfd. It might be a nicer way to handle the ppoll problem.

---

## 2026-09-23

- [x] #undef or aggresively prefix implementation macros and identifiers in
  linc_tools.
- [x] In hda_free, have the users pointer be set to NULL
- [x] Write a program or script to concatenate all the headers, or some core
  set, into a single linc_tools.h header. Include generated info like commit
  hash, and no modify warning.
- [x] Write an integration test of 2 separate translation units including
  serveral modules from linc_tools, then compile and linc together.
- [ ] Allow linc_tools common LIB_FATAL function to be a specifiable hook
- [ ] Add config options to the llog and xfatal structs
- [ ] Add user_data * to llog_sink so a sink can be generic

Discrete math is getting fun for the first time! Here's a proof I wrote,
definitely doing too much but meh, lets preserve that reasoning.

**Prove square root of 3 is irrational:

So I'll do it by contradiction. Start with

$\sqrt{3} = \frac{a}{b}$

where $\frac{a}{b}$ is in lowest terms, so we are assuming it is rational. So

$3 = \frac{a^2}{b^2}.$

And

$3b^2 = a^2.$

So $a^2$ is a multiple of $3$.

Let's prove that if $x^2$ is multiple of 3 then $x$ is multiple of $3$, so
let's do contrapositive. Assume $x$ is not multiple of $3$,

$x = 3k+1$ or $x = 3k+2.$

For the first case,

$x^2 = 9k^2+6k+1$

so

$x^2 = 3(3k^2+2k)+1.$

For the second case,

$x = 3k+2,$
$x^2 = 9k^2 + 12k + 4,$
$x^2 = 3(3k^2 + 4k) + 4.$

Now prove that multiple of 3 plus a non-multiple of 3 is not a multiple of 3.

$(3k) + (3m+1) = 3(k + m) + 1$

and

$(3k) + (3m + 2) = 3(k + m) + 2,$

so yes, in both cases a multiple of 3 plus a non-multiple of three is not a
multiple of three.

We can then rewrite 4 to be $3m + 1$, where $m$ is equal to 1. So:

$x^2 = 3(3k^2 + 4k) + (3m + 1).$

Now we know that a non-multiple of three plus a multiple of three is a
non-multiple of three. So the contrapositive is true and thus the original
implication that if $x^2$ is a multiple of three then $x$ is a multiple of
three is true.

Therefore because $a^2$ is a multiple of three, $a$ is a multiple of three, so

$a = 3k$

and

$a^2 = 9k^2,$

so:

$b^2 = a^2(1/3),$
$b^2 = 9k^2(1/3),$
$b^2 = 3k^2.$

Therefore $b^2$ is a multiple of three. And we can use our earlier proof to
know that $b$ must also be a multiple of three. So $a$ and $b$ are both
multiples of three.

that contradicts our assumption that $\frac{a}{b}$ is in lowest terms so:

the original statement that $\sqrt3$ is irrational is true.

---

## 2026-09-22

Going to make linc_tools header-only. This will massively reduce the complexity
that currently exists with including libraries with dependencies that include
linc tools. I.e., managing multiple includes of linc tools per project without
needing to track building it and ensuring you build it only once.

The main things I will have to change are llog and xfuncs. args has a small
state, but that's just one bool and not even necessary. For llog I need to pass
in the sink explicitly per call. That has the obvious downside of needing to
pass the sink object in per call and have that sink object visible in every
translation unit that includes llog.

A simple fix is to define a getter function declaration inside of linc_tools.h
and have that be defined by the calling application. Then the application can
just define that function to return their global sink object and then the log
macros will just call that function and pass the returned value to the llog
function. That allows every translation unit to simply include linc_tools.h and
then they can just log like normal. For xfuncs, exact same idea. Nice!

Something like this in the application code:

```c
static llog app_log = {
    .sink = app_sink,
};

llog *llog_default(void) {
    return &app_log;
}
```

And then linc_tools.h provides:

```c
#define LOG_INFO(fmt, ...) \
    LLOG_INFO(llog_default(), fmt __VA_OPT__(,) __VA_ARGS__)
```

Also applications that don't want to use the global sink can just call the
explicit llog functions and pass in the state manually. That buys better
flexibility for multiple sinks per project.

For example, instead of this (which is gross):

```c
llog_set_sink(file_sink);
LOG_INFO("...");
llog_set_sink(stderr_sink);
LOG_INFO("...");
```

You can just do:

```c
LLOG_INFO(&file_llog, "...");
LLOG_INFO(&stderr_llog, "...");
```

This also creates an obvious place for configuration data. No extra global
state; you can just pack it into the llog object.

```c
typedef struct {
    llog_sink *sink;
    void *userdata;

    bool escape_special;
    uint64_t collect_flags; /* LLOG_SITE_FUNC, LLOG_SITE_PID ... */
} llog;
```

Another thing I will need to make is a header generator. That makes it easier
to update to the latest version of linc_tools. Just regenerate the single header
file and replace it in the project. It will probably be wise to also add info
to the top of the generated header, such as which commit of the linc_tools repo
generated it. And maybe make a rule of never modifying it, so that changes can
never diverge.

---

## 2026-09-21

Came up with an idea for an initial rendering implementation. The idea is
simple. We make a unicode renderer that just rejects multi code point
graphemes.

Assume every code point is a singleton grapheme and render it immediately using
wcwidth for cell calculations. Then implement UAX #29 in order to determine
whether the next codepoint creates a break relative to the current state. If it
does, great it is supported. If not, then its a grapheme and we relpace the
rendered character with our "unsupported" placeholder char.

This fits the grapheme model nicely. Real graphemes are like this, the first
codepoint is rendered, then if its part of a grapheme and the next code point
arrives the emulator updates it to the richer glyph. We are updating it too
except just to our unsupported character instead.

The benefit is simplicity. We don't have to implement a whole mess of unicode
conventions but we can still render a lot of glyphs. And width calculations are
dead simple with wcwidth.

In the spec go over these sections for the UAX #29 algorithm implementation:

§1.1 Notation — important because the rules use ÷ for “break” and × for “no
break,” and the rules are ordered top-to-bottom.

§3 Grapheme Cluster Boundaries §3.1 Default Grapheme Cluster Boundary
Specification

§3.1.1 Grapheme Cluster Boundary Rules — this is the actual algorithm you want.
The spec explicitly recommends extended grapheme clusters, not legacy ones.

§6.3 State Machines — particularly relevant to your streaming architecture;
Unicode explicitly says the grapheme rules can be converted straightforwardly
into a state machine.

§7 Testing — use the official segmentation test data to validate your
implementation. Unicode specifically warns there that looking at only two
adjacent characters is not always sufficient to determine a boundary.

---

## 2026-09-20

Started moving over the map implementation. Way to generic currently. Also
doesn't really work with structs cause of the aggregate initialization.
Going to need to rework it. I think probably just type safe is the play
with a macro call to build out a certain key and data type combo.

For the trie structure, I think the basic idea is simply, a tree like structure
where each node stores an array of children. So you start at the root, matching
until you hit a root with no children, with children, or no match.

It should be generic too, it doesn't really matter what the element type is,
it can be int, char, float, even a struct type. As long as you can do an
element by element comparison.

I could even use the trie as the backend for kval. Instead of going down
the hash table route. It seems natural for characters, and numbers can work
too. For example you could compare against each digit.

---

## 2026-09-15

Dynamic arrays with hidden headers are so much better then the way I've
been doing it, it's insane. So much simpler, and so much nicer to use.
Just look at the 2d array test (test_headarr.c).

Going to build a trie lib next. Going to need that for escape sequence
parsing. And probably code point stuff down the line.

trie's basically give you 4 states for a given query.

1. End node is terminal, no children: Unambiguous match
2. End node is terminal, children: Ambiguous match, may need more bytes
3. End node is not terminal, children: Definitely need more bytes

And the last case is when the path could not be found. Thats means the
string is unrecognized by the trie.

Also lets make a hash map! It's really not that complicated. You essentially
just need to turn a seed (string usually) into a number thats decently
distributed. Simple good enough hash function is like 3 lines. The bucket
logic is the cooler part. You basically just use hashing to narrow down
the search, then each bucket is an array of key value pairs which you
manually iterate over to find the element. Ideally there wont be that
many collisions (party depends on bucket count) so iterating will be fast.

---

## 2026-09-15

Turns out the process to go from pty input to rendered unicode at a temrinal 
is its whole friggen pipeline. Looks pretty interesting though! Conceptually
the first part I have down. I don't know how much of it I'm going to hand roll
I think the unicode stuff seems pretty gnarly. Grampheme clusters, terminal
specific rendering protocols, character witdth, yadda yadda.

First I'm going to check out utf8proc, in particular, their
`tf8proc_grapheme_break_stateful`, which ties into my utf8 parser output pretty
well becuase I just have a stream of utf8 code points with no higher level
information or boundaries.

It also turns out that foot, the terminal emualtor I'm using uses utf8proc!
So it seems like a good reference terminal to target. It of course also has
a small clean C code base which is always nice. And clamps cell width to 2
which is a good simplification.

---

## 2026-09-14

For naming my terminal input paser I narrowed it down to pseuparse, pseupar and
partty. All with good pun value. pseuparse seems the most obvious, pseudo
terminal parse, with the reading sparse, psuepar is a bit harder to intuit but
it kind of sounds like super (supar) which is a nice reading. Although it might
feel a bit close to subpar (which isn't wrong...). Partty seems like the best
play. Its not that easy to intuit but once you know, parse tty, its hard to
forget. And it's pronounced party! Also techncially the library is just
processing a byte stream it could be connected to a pty or a realy tty so it
fits in that sense a bit better. Also it has the the letters p, t, and y in
that order within it.

(Look into "trie"'s (prefix tre) for escape sequence prefix matching.)

Big breakthrough in Unicode and UTF-8 understanding. termread does *not* need
to do anything but simply decode the UTF-8 bytes into code points and send them
back as such. Super duper simple. All of the higher level stuff like multiple
code points combining into 1 character, variable terminal width characters, etc
is entirely a higher level concern. All termread needs to do is parse the code
points.

For the decoder, the algorithm is quite simple:

1.  Initialize a binary number with all bits set to 0.  Up to 21 bits
    may be needed.

2.  Determine which bits encode the character number from the number
    of octets in the sequence and the second column of the table
    above (the bits marked x).

3.  Distribute the bits from the sequence to the binary number, first
    the lower-order bits from the last octet of the sequence and
    proceeding to the left until no x bits are left.  The binary
    number is now equal to the character number.

Simply put, discard the prefix bits then concatenate the payload bits.
That new number (while preserving significance) is the codepoint.

For rejecting bad UTF-8 sequences:

1. Overly long sequences. UTF-8 codepoint values should be stored in the least
   amount of UTF-8 bytes as possible. If there are more bytes then needed the
   sequence should be rejected.

2. C0 and C1 (11000000 and 11000001) should both be rejected as they
   are overlong and could have been represented in a ascii byte.

3. Invalid sequence. A leading byte must be followed by its specified
   amount of continuation bytes or the sequence should be rejected.

4. Decoded codepoints must be at most U+10FFFF and must not fall in the range
   U+D800 to U+DFFF

See: [https://www.rfc-editor.org/info/rfc3629]

---

## 2026-09-13

```ti
sgr=%?%p9%t\E(0%e\E(B%;\E[0%?%p6%t;1%;%?%p5%t;2%;%?%p2%t;4%;%?%p1%p3%|%t;7%;%?%p4%t;5%;%?%p7%t;8%;m,
```

Also the pty input parser is going to be much simpler then I thought. Most
of the escape sequences going in the emulator -> terminal program direction
are just simple static sequences. No parameratized strings. So we can just
assume that there is no %s shi.

---

## 2026-09-12

capabilities using unibilium.

Perhaps the program can create binds like a number followed by a space followed
by a number moves the cursor to that position. Or even just a simple arrow key
setup where the user uses the arrow keys to move the terminal's cursor around.

Arrows keys would be nice because it would practice both sides of the ESC
sequence handling. You would have to interpert the arrow keys which are
sent as escape sequences) while disambiguating against the user typing
ESC normally and then convert that into a formatted terminfo capability string
and then write that back to the emulator.

Wrapping some stuff up, made the plan stuff its own module and also have
it own indexing stuff. Simplified the "run next job in plan" function.

I feel like everything I set out to do is done. I have variable expansion,
simple file globbing, pipelines, andor chains, redirections, builtins, and
of course, job control.

The most interesting feature/subsytem I could add next is a line editor.
This is really cool because I could experiment with termkey and unibilium.

The MVP can be ascii only too which simplifies a lot.

Unibilium is cool, its very simple. Parse the terminfo structure corresponding
to your TERM env variable, then query the term structure unibilium returns for
it. At first when you query a capability it just returns the raw string with
format stuff still in it, then you call unibilium_run to fill it out. For
example you may get the string corresponding to cursor_address (cup) but if you
just wrote that directly it would not work out. You first have to supply the
actual parameters, in the case of cup, it would be row and column, both
numbers.

The parser can actually be quite simple. Just read normally until you hit the
ESC character. Then start an escape delay timeout. Now you have a race between
the bytes creating a fully qualified capability string (that you got from
unibilium) or the timer running out. If it qualifies before the timer you
interpret it specially.

ESC sequences are really best thoguht of as a bi-directional communication
mnethod between a terminal program and a terminal emulator. There are even
query-response style interactions.

An interesting assymtry is that the ESC delay trick only has to be done at
the terminal program side. The terminal emulator treats ESC as a function
leader full stop. Kind of weird that this whole timing trick exists because
of an arbitrary design decision. Imagine if they simply made ESC ESC mean
literal user typed ESC, then terminal programs could treat ESC as ESC period
no timing based disambiguation.

---

## 2026-09-11

There is an interesting deviation from the POSIX standard that bash has.

As per the POSIX standard, before a forground job is started the termios
structure should be saved, and (if it exists) the saved foreground job
termios structure should be applied. Conversely when a job is stopped it's
termios structure should be saved and the shells saved termios structure
should be applied.

The rationalle behind this is probably that a stopped job isn't really "done"
so we can't conclude that any terminal state changes it has made were meant to
be persistant. It could just be an interactive program that modifies it's
settings while it is running and then restores them when done. We also can't
conclude that the terminal program handles SIGCONT and therefore wouldn't be
able to determine if it needs to re-update its termios structure.

Bash (and zsh) seem to abstain from the final step of re-establishing the
process's termios state before resuming it in the foreground. They do save the
shell state before launching a new foreground job tho. This doens't really
matter becuase it seems like very interactive program (and non interactivce
ones that still modify termios) handle SIGCONT and reestablish any changes they
need.

It seems like the most important step is saving the shells own state. Becuase
imagine a process stoped with SIGSTOP, you can't catch that guy so you better
hope you have some termios state to fall back too.

---

## 2026-09-9

Another annoying ncurses thing. If you try to render to the last character
cell with mvaddch it will fail if scrolling is not enabled! Even if its a
valid cell! Use mvwaddchnstr...

---

## 2026-09-8

calculate/propogate 4 child rectangles. You can specify a number of gap
cells between each child. The quad node will calculate each child rectangle
and also store geometry for the gaps. It will store a recangle for the
dividing gaps of tl and tr, tl and bl, tr and br, bl and br, and the juntion.

The renderer can request each of these and receive the rectangle for them
to render as needed.

Annoying ncurses bug! Not really a bug but a side effect I didn't realize
was happening. Apparently to accomdate simpler programs that have the
reucrring pattern of prompting for input then getting a character with
getch, getch actaully refreshes the window in question! So if you call

Tommorow I am going to try and implement the generic children idea.

---

## 2026-09-7

The ncurses abstraction work is going well! Going to make a small split
primitive that propagates and manages geeometry of its 2 splits, which
themselves can be splits. That buys a lot for a pretty small amount of work.

---

## 2026-09-6

I want to flatten the control of the ncurses stuff. I've sort of just been
winging it but its starting to get pretty ugly. I noticed I have a lot of,
enter a control flow, enter a nested control flow to open a subwindow, enter
another nested control flow, etc.

Instead It may be nicer to represent that in data with delegator. Each layer
can maintain data corresponding to it and load it into in a centralized
function. If we need to restore a previous context we can just maintain a stack
in memory.

---

## 2026-09-5

- [x] Implement resize handling for ncurses debug ui
- [x] Integrate vterm at the pty test data level for assertions
- [x] Integrate vterm at the curses display level using snapshots

To implement resizing save the dimensions that the tests used for their vterm
state assertions into their test object. Then when rendering a test through the
ncurses display recreate the vterm with the same dimensions. If the ncurses
pane dimensions are larger you render the vterm to fit the pane. If the
dimensions of the pane are smaller, you render a navigatable viewport into the
vterm. The dimensions of the vterm used for display purposes should be exactly
the same as the one used for its corresponding test.

For time (stepping), you can feed test pty data, byte by byte, into a new vterm
and for each time its state updates (cursor change, cell drawn, color changed,
etc) you render it. Stepping backwards can be achieved by simply creating a new
vterm and advancing to the state change before the current one (perhaps caching
states at certain byte counts if preformance is bad).

Single byte state transisions may be too granular though, so, you could also
save "checkpoints" corresponding to the byte sequence that is equal to the
PROMPT of the shell. That would provide a pretty natural traversal of the
tests.

Synchronizing other test data with the vterm state traversal, such as logs
produced by the shell, valgrind output, /proc snapshot, is tricker. Getting
something to work convincingly is not too bad. At every prompt you could drain
the pipes, take a /proc snapshot, etc, and then associate that data with the
current byte index of the pty data (and render it when the byte is reached).
But it would be race prone becuase there is no data arrival guarantee. It can
give you inconsistent results, which can be unexpected/misleading. This may be
worse then simply matching the data manually.

Initially it would be simplest to implement the vterm pane to take up the
entire screen with a keybind to toggle between it and the orignal 4 pane laout.
Then the controls for navigating time and the viewport can be first class. This
also makes it more likely that the screen is larger then the vterm screen which
is probably preferable.

---

## 2026-09-4

- [x] Remake the test_jobs.c unit test file
- [x] WRITE THE SORT MATCHES FUNCTION SO TESTS ARE DETERMINISTIC
- [x] pass arguments to the syscall, to SYSFAIL in xfuncs
- [x] test stopping andor chain with plines left

Signals now cancel and or chains. This makes reporting a lot easier
becuase there is no debate on whether you should report messages on
intermediate pipelines exiting abnormally vs the entire andor chain.
It makes andor chains feel like 1 logical job even though under the
hood they are closer to pgroups/pipe-lines.

This is probably more intuitive becuase if you do kill %1 on a running
foreground andor chain you probably expect it to cancel the entire
operation not just the current running pipeline within it (which would
be hard to query anyways).

Theres still a bit of a distinction between being signaled (last process
terminated by a signal) and being interupted (at least one process receives
SIGINT) which is printing a job control message vs a newline.

---

## 2026-09-3

- [x] Globbing mvp up.

Going to checkout libtermkey, libvterm, and unibilium.

---

## 2026-09-2

- [x] Initial globbing scaffolding

---

## 2026-09-1

- [x] Write variable expansion test suite (in new test file)
- [x] Add tilde expansion

single quotes -> X globbing X expansion.
double quotes -> X globbing O expansion.
no quotes     -> O globbing O expansion

'*' matches 0 or more characters

FOO\*BAR\*BAZ

FOO: optional prefix match
BAR: n ordered substring matches
BAZ: optional suffix match

Consecutive '*' charactrees are compressed (no recursion)

'/' separates path componenets (leading '/' must be handled)

Globbing of redirect target is the same, except expansion should fail
with status "ambiguous redirect" if the glob would result in multiple
argv elements.


---

## 2026-08-31

- [ ] Add tilde expansion
- [ ] Add simple file globbing
- [ ] Remake the test_jobs.c unit test file

- [x] Separate valgrind mode from verbose mode
- [x] Print colored pass/fail text in pty test status bar

---

## 2026-08-30

- [ ] Separate valgrind mode from verbose mode
- [ ] Remake the test_jobs.c unit test file

- [x] Finish moving line data from ncurses wins to pty_test objects
- [x] Debug info is grouped by test and can be cycled
- [x] "Silent mode" for debug panel; only show debug panes if failed
- [x] Can toggle between silent and verbose modes

The segfault on -v turned out to be unity_fixture. It sets the current
test name variable to null for some reason.

Compiling with -DUNITY_REPEAT_TEST_NAME was the fix.

---

## 2026-08-29

- [x] add argv data from pline, into pline_data, to store in jc_job @add_job()
- [x] Use name info to differentiate, process signal death from overall job death
- [x] kill builtin can now specify specific pids to signal
- [x] Use args.c for builtins argument parsing
- [x] Horizontal scrolling/wrapping in ncurses debug pane
- [x] Execed seashells in tests run through valgrind and is displayed in curses

---

## 2026-08-28

- [ ] Use name info to differentiate, process signal death from overall job death

Could be interesting to cache exit events in the jobs builtin so that we can
actaully inspect it one more time. Something like, when a job exits it stays
cached in the jobs builtin until it is invoked and then it is cleared.

---

## 2026-08-27

- [ ] Remove the get_jev_str function()
- [ ] Remove the JTERMINATED/JEXITED distinction at the job level
- [ ] Add test for each case described in the *Notes* section

- [ ] Add 'last' member to psnap

SIGINT on any process causes a newline to be printed. It does NOT have
to be the last process.

SIGTSTP that causes a job to transition to the stopped state causes a
newline to be printed.

The final process exiting determines the job control output message.
- If the final process is terminated by SIGINT then we print nothing.
- If the final process exits normally we print the exit status.
- If the final process terminated by a signal then we print the term sig.

The first process to stop determines the job control output message.
- If the first process is stopped by SIGTSTP then we print nothing
- If the first process is stopped by a signal then we print the stop sig

---

## 2026-08-26

- [ ] Make kill multiple proc job pass (it should be deterministic)
- [ ] Figure out why I can't have ncols number of '-' @test_prompt.c:210
- [ ] Improve child_pstat_snapshot. Include sid, ppid, pgid and state. Also
      make it automatically invoke after every prompt.
- [ ] Auto call child_pstat_snapshot on test failure.
- [ ] Interactive debug display with ncurses (mostly same as test one)

- [x] Write a small scrolling demo in the ncurses_test directory
- [x] Integrate scrolling into pty_test

For the interactive ncurses display, it will attach to a running seashell
instance (or the other way around so we can pass the log fd), then display the
logs as well as the child hierarchy. Could just press like 'c' or something
and it just prints a snap shot.

The current system to determine if a logical job has been signaled is not great.
Just choosing the last process makes it racy. For example if you have a pipeline
a | b, and you kill %1, the order of the signal deliver is not guaranteed. Now
if process b catches SIGPIPE, and then exits normally, you basically report that
the job ended normally even though both were signalled.

A better solution would be to either store more information in each job event,
such as the names of the processes associated with each job, and the stop/term
sig of each process if its an exit or stop event. Then job controll messages can
be much richer and more deterministic.

---

## 2026-08-25

- [ ] Write a small scrolling demo in the ncurses_test directory


- [ ] Start scrolling implementation. Use meta text offset code as reference.

Made some progress on scrolling. I think the bets play will be to handle it
entirely my self. The problem is line truncation. I guess I could do horizontal
scrolling. If we use ncurses printw functions they automatically wrap around
and ovverwrite what's below them. So if we have a simple vector of lines
approach, we can't just render a line if it larger then the horizontal viewport.

We can either truncate (simplest), add horizontal scrolling (more complicated
but reasonble), or do something like divide the line by how many characters the
viewport is and request that many scroll actions so that ncurses can render
it normally with enough space.

---

## 2026-08-24


- [x] Make a "drainage" utility for  draining master fds and pipe fds.

---

## 2026-08-23


Good day today! Felt way better then yesterday. That day was cooked for
some reason. Made some good progress on the debug ui, all 4 main panels
are up. timerfd ended up being a really nice way to get a synchronous design
for handling each fd source.

The problem was spending enough time servicing, seashells logs, raw mfd output
and test execution. timerfd is nice becuase I can add the timer directly to the
pollfds and have that be another event to watch. So when it times out test
exeuction resumes. And becuase test execution is fast, the majority of the time
will be waiting on the timerfd/mfd output anyways so everything should be
serviced.

Felt like scrapping the design yesterday and now today I feel like its got
some really good potential. The present is a fickle bitch, w.

---

## 2026-08-22

Slow day! bad headache for some reason, apparently I didn't get the exact
8.5 hours of sleep I needed. Probably also the fact that It was a run day.

I made some nice automations that should start buying me time back day after
day, simply auto rebooting at 4:50 am every day to get back to linux and then
rebooting into windows at 6:30 pm at the end of the day for the next morning.

Also starting to do 2 wani kani/bunpro sessions a day. They both have 2
intervals, 4, and 8 hours that I've basically been treating like they don't
exist due to only doing reviews every 24 hours. The new routine will be to do
the first session at 5:00am like normal but do another session after my run at
3:00pm (~9 hours later from the time I finish the first session) to catch the
lesson reviews for the day.

Not techncailly perfectly optioaml (doing it 4 hours then 8 hours) but it
should be much better then the massive load every 24 hours. It already feels
nicer, each session feels much easier to show up to, it basically halves the
review load per session.

One day at a time!

---

## 2026-08-21

No entry

---

## 2026-08-20

- [ ] LIB_FATAL needs a way to report source location
- [ ] (Removed) pty tests that support cc, lines, and escape sequences

I don't think llog should own presentation. If its going to be someting
used in a lot of different places a record style logger will probably be
better. It will actually be quite similar to my xfuncs module. The logger
will gather information at the call site, like log level, user msg, saved
errno, site source info, etc, and then call a user registered callback for
presentation.

This makes using it with ncurses much nicer. Ncurses wants to display individual
strings with certain attributes one at a time. It's much nicer to color the
output for example if you receive "INFO", "usermsg", rather then one long
string.

---

## 2026-08-17

- [ ] Add generic allocator interface to linc_tools
- [ ] Add Arena allocater to linc_tools
- [ ] Add linked list module to linc_tools
- [ ] Add map to linc_tools
- [ ] LIB_FATAL needs a way to report source location

- [x] Integrate xfuncs module into seashell
- [x] Create and integrate new darr module into seashell

---

## 2026-08-16

- [ ] Next Add dyn array implementation to linc_tools
- [ ] make an file io utilities lib, for opening files, temps, etc
- [ ] Arena allocater
- [ ] Add linked list module

- [x] Create xfuncs module

Worked on the xfuncs today, no 40mg today so kind of destabalized but
still got some good work done. Made all the new xfuncs in the new xfuncs
module and made a nice generic module. Tommorow we'll integrate it into
seashell.

---

## 2026-08-15

- [ ] make an file io utilities lib, for opening files, temps, etc
- [ ] Arena allocater
- [ ] xfuncs module
- [ ] Add linked list module

- [x] make arg_parse take argc, it just looks nicer
- [x] Figure out the xmacro situation in seashell

Good day today. Those xmacros were annoying as fuck but not too bad after I got
into a flow. Most of them weren't even being used! Now we actually get the
benefit of xmacros besides just simple logging. They actaully exit! The divide
is good and its self docuemnting. if you don't care at all about failure and
just want to quit no matter what you use an xmacro, if you do anything on
failure, you don't use them. Inspecting errno? Explicit handling. Not failing
on an errno value? Explicit handling. You get the picture.

Going to extract the xfuncs into their own module. If the policy is simply if a
sys call fails then we fail, then we could just define a hook and centralize
policy. This makes it generic because each caller can just define their own
hook. We can also populate more info into a structure like pid, backtrace, etc,
that can optionally be used.

Realized that an arena for the parser would be massively simpler. Instead of
recursively freeing through stack frames and allat, we could just use an arena
and free the entire thing in one go. Also way less alloc failure cause it can
be centralized in the allocator. We would need to use a linked list though to
keep the arena simpler. Its that or the arena would need to allocate a new copy
of the array every time and the old space is wasted. Linked list works nicely
with the arena and also recursive descent parsing.

Then if were going that far obviously we need a custom allocater interface. One
for heap, one for arena etc. Lots to do!

---

## 2026-08-14

- [ ] Figure out the xmacro situation in seashell
- [ ] Next Add dyn array implementation to linc_tools
- [ ] make an file io utilities lib, for opening files, temps, etc

- [x] Add short opt processing to args.c

We probably shouldn't have the subshell exit semantics inside
of the err exit utilties. Initialization order becomes finicky.

---

## 2026-08-13


Figured out the issue relating to running the tests under make. It wa bear!

Bear basically intercepts every exec call and injects a "wrapper" process. So
the pid I received was not seahsell itself but the wrapper process. Thats why
child_pstat returned an array of one. I was inspecting the children of the
wrapper not seashell, and the wrapper forks and execs seashell.

The process tree looked like so:

bear
└─ wrapper
    └─ make
    └─ wrapper
        └─ test_all  - the test function
            └─ wrapper - the proc I was inspecting
                └─ seashell

The fix is just making an alias or shell script to run make with bear then
separately running the executable. Don't do process introspection with bear.

Also thinking that lua snips could be really nice for test code. Automatically
creating test files, test cases, test group runners, injected failures, etc.

---

## 2026-08-12

Good progress today! Mostly on build system stuff. Migrating to unity_fixture
for simpler builds becuase it only has 1 binary. Also realized that mirroring
the build structure simplifies dependency hunting massively.

Need to fix the module thing, cause we don't need the LLog file now. It will
all come from linc_tools. See .gitmodules

---

## 2026-08-11

I'm going to change the repository structure for my utilities/tools. Instead
of one submodule per tool, I'm going to create 1 utils repository with all
of them. They are small tools so it will be simpler.

For example the structure could be:

linc_tools/
├── makefile
├── test/
│   ├── test.c
│   └── unity/
│       └── src/
│           ├── unity.c
│           ├── unity.h
│           └── unity_internals.h
├── inc/
│   ├── dynarr.h
│   ├── string.h
│   └── log.h
└── src/
    ├── dynarr.c
    ├── string.c
    └── log.c

Then projects just need to clone the single submodule and compile every src
directly via something like:

```
SRCS   += $(wildcard, $(UTILS_SRC)/%.c)
CFLAGS += -I$(UTILS_INC)
```

This makes dependencies way simpler. If a utility relies on another, no extra
build details need to be added internally or in project code. This also makes
building tests easier. There is no need to manually add the specfic object
files for each test, just build and link them all in.

The only potential downside is global namespace pollution, but for a small libs
with good naming this shouldn't be an issue.

---

## 2026-08-10

Going to use the %m for errno logging. Need to figure out seashell should set
up the fd initially. The control flow feels a bit wonky so I'm going to set up
a small opt parser which will be needed anyways intead of adhoc parsing a
arguemnt. getopt will be nice and simple.

---

## 2026-08-09

Wrote the barebones logging lib. It has a view of an fd (doesn't handle
cleanup either) and just writes formatted output to it. Dead simple.

Tommorow I'll go through the git book submodules chapter then nest the lib into
seashell. Shouldn't have to change many call sites as the macros
have the same identifiers.

---

## 2026-08-08

Tommorow going to implement the logger using TDD. Seems like a good module
to test out the development style. Low dependencies, and pretty deterministic.
It takes some input, applies some formatting, and outputs the data to an fd.

Going to use CppUTest for this, I tried unity_fixture for the Led driver so
itll be good to see the differences. Automatic test registration, really is
nice. But unlike Unity's simplicity CppUTest is a library which I will have
to link which adds of friction.

---

## 2026-08-07

I might switch to CppUTest. The pros over unity_fixture.c are:

- Test cases self register, don't need a separate RUN_TEST_GROUP func.
- Don't have to specify TEST_SETUP and TEST_TEARDOWN everytime

So admitadely not much. But, c++ offers a lot of nice language features
that make test writing easier. I can still write my applications in c if
I want. A big benefit is virtual dispatch for creating test doubles.

---

## 2026-08-06

Pushing up against a lot of build/tooling issues today. My terminal emulator
decided to start bugging the fuck out randomly, artifacting, cursor jumping
around, and more.

Wezterm is nice but I think its wayland implementation might be struggling a
bit. Switched to foot cause not only is it wayalnd first its wayland *only*. No
X11 compatability cruft. It seems much faster on sway, no artifcating at all.
Also unlinke Wezterm foot has really nice man page docs which fit my work flow.

Couple trade offs though, no ligatures, and no more Wezterm copy mode. That
feature really is beautiful. The work around is to use tmux because it has its
own copy mode. Also tmux too has really nice man page docs.

Logging needs some work. The logger shouldn't decide where the logs end up. It
should just write to an fd that the caller passes in. This makes shell pty
tests easier because the pty harness can just open a pipe, fork, and pass in
the fd number refering to the write end to seashell (which is subsequently
passed to the logger). If no fd argument is specified, seashell just defaults
to its own log destination, however it wants to do that.

This makes the logger more generic, and testable. It doesn't care what the fd
is refering to. It also makes it much more testable. Because of this I'm going
to factor it out of the project and create a new repository for it.

Finally I've decided to work on related machinery that has been causing
friction. The execution plan before I return to seashell is as follows:

1. Go through the TDD unity chapters, mainly to learn the api of
   unity_fixtures.c (it offers better test harness capabilities like test
   groupings within a single binary) but also to learn some testing philopsophy
   that I may have been neglecting.
2. Write the Logging library, with a fd first model, tested, and with build
   files to simplify linking into parent projects.
3. Read the git submodules chapter in the git book, and nest the logging
   library as a git submodule into seashell.

The current mental model for the pty harness/debug view is as follows:

```
    pfd[0]-----------------seashell logs-----------------pfd[1]
     |                                                     ^
     v                                                     |
pty_harness<--->mfd<-----terminal io------>sfd<------->seashell
  |     ^
  |   pfd[0]
unity  |
output |
  |    |
  V    |
pfd[1]-|
```

This should give the pty harness and debug view everything it needs from
seashell. Its output from the pty pair, and the logs from the pipe it set up
before execing.

After that all data would be cenrtralized. The pty harness would have data from
its own logs, seashells logs, seashell's pty output, and unity's output (see
UNITY_INCLUDE_CONFIG).

After that the debug view and the predicate functions would simply request
bytes from the buffer maintained by the pty and the debug view could read
directly from the log fd pipes, and the unity pipe.

My plan for now is to tie the life time of the debug view to the unity process.
So for every invocation of unity, it will stream all output (pty transcript,
logs, unity output, /proc based job table) to the ncurses display, and to
log files. This keeps things bounded memory wise. On UNITY_END I'll just
block to allow scrolling through the debug output.

---

## 2026-08-05

- [x] investigate why just '"' has weird prompt ordering
- [x] fix job_plan leak when fully short circuited (eg true || true)
- [x] builtins in first position currenlty short circuit and or chains

Single fg cmd buitlins in an and or chain now use the same logic as normal fg
jobs. This is pretty nice, although I may want to change the shell to not
actually send sigchild to itself cause that seems a bit hacky. Bit it works
pretty well.

---

## 2026-08-04

- [ ] fix job_plan leak when fully short circuited (eg true || true)
- [ ] builtins in first position currenlty short circuit and or chains

- [x] proc_view should not include log.c
- [x] Add a variadic printf style strcat to dynstr
- [x] send last process exit info in job_exited event
- [x] add andor logic

Adding and or stuff back this time felt much easier. Used the same plan
method just a lot simpler. It seems to jive well with the "event" model.

---

## 2026-08-03

- [ ] Go back to simple void * dyn array, its just better...

- [x] Move polling out of verify_read into test_shell file
- [x] remove assertions from pred funcs
- [x] Add poll for waiting for tcgetpgrp
- [x] log file should not use seashell utils
- [x] don't treat partial read/write as fail, try to send/read the rest
- [x] send_tty_cc moved out of pty_test, re-attempts on partial writes
- [x] remove all seashell utils from pty_view.c
- [x] remove log dependency from pty_view.c
- [x] Add wrapper around sh_env.jid == NOFG, not very readable
- [x] add builtins in a pipeline test
- [x] add builtin in the background test
- [ ] (Removed) should we do job->ev with procs?

The tests are pretty fast now, for 300 iterations of pty setup, execing
seashell, sending it a command, and reading its output, it takes about 1.2
seconds. 99% of that is the polling func though. A big preformance improvement
would be to use something like select/poll on the mfd, and wait for input to be
available for reads.

Not going to implement it for now though as the centralized polling with pred
funcs is simpler and its still pretty fast. Also some stuff can't use alternate
io methods like checking a process's children or whteher or not a process group
is in the foreground so I would need to maintain 2 methods when preformance
might never actaully be an issue.

Need to hook valgrind back up. I think it basically requires execing a shell
like sh, then setting up the redirects so we can see the error output. Also
timing stuff might get flaky cause valgrind makes stuff really slow.

---

## 2026-08-02

- [x] Write a function to parse /proc/stat, find last ) in line to parse comm
- [x] Add a lil module for tracking child pids and retriving status values.
- [x] Add wrapper around polling tests

Running into an odd hang. The pipe sychrnonization while pty forking is adding
like 0.33 seconds per test. Remove that, and that alone and it's instant.

Ahh yes, classic. Moved the wait logic in the test_shell file but I'm still
doing a polling wait for verifying output. Should probably move that out.

Also strace seems pretty cool. Thats how I found out it was the old nanosleep
call. Just run the test through strace and you can see the timestamps of how
long every syscall that you trace takes. Cool!

---

## 2026-08-01

- [ ] log file should not use seashell utils

- [x] instead of the weird log + event creation macros, just call a dedicated
      log event function
- [x] separate the pty test harness from the seashell specific test file

Going to need to set up a small process viewer for seashell pty tests. This is
for 2 reasons.

1. Remove some process syncronization issues. For example, lauching a command
   that prints no output followed by sending SIGINT. If SIGINT is sent before
   the command is set to the terminal fg group then seashell will just consume
   the interupt. A process tree will let us check if the new pid is in the
   foreground group of the terminal before moving on.
2. Allow testing of seashell as a process manager. This catches stuff like
   zombies that might languish forever, correct pgid semantics, terminal
   ownership, etc.

This does not mean the pty harness is generic across programs though. You need
to know the forking semantics of the process your testing in order to know what
the correct state should be.

Another limitation is that any program that relies on some setup time at
start-up (for example setting up signal handlers) will still need to be
considered, as just acquiring the fg group of the terminal would not be enough.

Also small meme, just realized that you can't actually reference the commit
in the commit object cause its created based on what the object contains so
all the previous commit hashs are invalid. Oh well, probably just not going
to track the logs in the next project!

---

## 2026-07-31 - 4639811

- [x] make all da_delete and other mem failures fatal
- [x] Change ps_job -> ps_ast
- [x] convert literal \n to str in logs
- [x] (Started) Write a PTY harness for tests and consistant launches
- [ ] (Stale) add an events field to jctl so notis happen after wait returns
- [ ] (Stale) Expand asts as needed; simplifies expander and more efficient
- [ ] (Stale) add a test file for the map structure
- [ ] (Stale) add -p option to show pids of job members in jobs builtin
- [ ] (Stale) change PSTOPPED etc to JSTOPPED etc
- [ ] (Stale) Add a init_proc function and use da_push_init for da_proc
- [ ] (Stale) must flush stderr in child subshell before _exit
- [ ] (Stale) errExit early and use exit handlers to clean up persistant state
- [ ] (Stale) Find out why we get this output from 'exec valgrind ./run_all.sh'
        ```Warning: ignored attempt to set SIGKILL handler in sigaction();
                the SIGKILL signal is uncatchable
        Warning: ignored attempt to set SIGSTOP handler in sigaction();
                the SIGSTOP signal is uncatchable```

---

## 2026-07-30 - b789be3

- [ ] Write regression tests for the prompt redraw logic
- [ ] PTY harness can have an interactive mode

- [x] Make update_job_table take 1 wait event at a time (no dyn array needed)
- [x] Builtins hooked back up in main shell

Really Ironing out the prompt redraw mechanics. Its actually pretty complicated.
My current list of redraw events are as follows:

After...

    Reclaiming terminal -> Yes, test: ls
    Launching a fg command -> No, test: cat
    Launching a bg command -> Yes, test: sleep 1 &
    Running a fg builtin -> Yes, test: jobs

After receiving a signal with...

    No prints, no fg job -> No, test: sleep 1 | sleep 2 &
    No prints, fg job -> No, test: [1] sleep 3 | sleep 6 & [2] sleep 9
    Prints, no fg job -> Yes, test: sleep 1 &
    Prints, fg job -> No, test: [1] sleep 3 & [2] sleep 6

So for signals it can boiled down to this:

```lua
if caught_signal then
    if shell_owns_terminal and noti_printed then
        draw_prompt()
    end
end
```

...or conversely this.

```lua
if caught_signal then
    if not shell_owns_terminal or not noti_printed then
        draw_prompt = false
    end
end
```

Another test: "sleep 5" then C-z

Realizing I need a pty test harness to test end to end behaviour. I kind of
adhoc did this earlier on by forking inside of unity, then execing the shell,
and writing to a pipe and reading the result back. but of course that becomes
untennable when you need to test the actual job control mechanics because it
relies on actual kernel semantics.

A pty test harness will allow me to start doing those full shell tests I had
set up earlier but with full job control testing as well. It would set up
the whole environemtnt, send commands, and verify output. It can even check for
hangs by only waiting a sensible amount for output and then failing.

---

## 2026-07-29 - 08568cd

- [x] Add wevent creation to feed get_wevents in job_state test module
- [x] shouldn't pass "validate_job_events(NULL), assert pop_job_event instead
- [x] Write 2 process job tests

Added more test stuff for the job state function. Feels good for now,
It's not the nicest thing to test with how much input and output is
wrapped but macros make it manageable.

Refactored the main loop. No more nested loop bs. Seems much easier
to parser now. Prompt redrawing really is a circus but most of the happy
pathes seem covered. Hopefully when I add ast's back it wont force me
to re-create all the logic too much.

So far soo good.

---

## 2026-07-28 - 522f3e2

- [x] Write test file for job_state module

Good day today, started the test module for the job table. Ironed out
some edge cases already with potentially malformed pline data input. For
example what happens if pgid isn't in the pid array? That should probably
error.

For tommorow, I'm going to continue writing tests for the job table. Maybe
I'll get some insight on how the wait status collection, main shell, and job
table sholld interact after testing the interfaces.

---

## 2026-07-27 - e492054

- [x] bundle processing of signals with the waiting (ppoll, sigsuspend, etc)
- [ ] (Removed) replace all dyn array init calls with = {0};

Not going to make the same mistake as last time and just keep pushing features.
It feels more expandable but its already getting to the point where I'm having
to verify stuff a lot so I'm going to start writing tests. Going to have to
figure out how to write them but I think the main way is just having scripted
input sequences, then verifying the expected job control state. Will be a bit
wacky becuase of timing stuff.

---

## 2026-07-26 - baa1497

- [x] pline exec added
- [x] Sighup propogation exit handler

The new project state feels good, starting to add back the core functionality.

---

## 2026-07-25 - 1e31bf1

      be purely logical.

Dual logs from different branches. Wacky. Probably shouldn't track the logs
with git. Makes branching time travely.

After thinking about it for a while, decided to start clean implementing
the main shell logic. Got too tangled and hard to reason about. Going to
design the job table as logically as possible and hopefully with tests
before even touching any linux calls. We'll see how it goes.

---

- [x] update the set_job_stat function to make use of a calc_job_stat function.
      This makes it much more readable and makes future events easier to add
      because you can react to changes based on the calculated stat but then
      at the end just simply assign it. No weird branching logic.
- [x] change PSTOPPED etc to JSTOPPED etc
- [x] add notification module and job event system

Job notifcations moved out of the state mutation area.

---

## 2026-07-23 - 118508d

      because you can react to changes based on the calculated stat but then
      at the end just simply assign it. No weird branching logic.
- [ ] change PSTOPPED etc to JSTOPPED etc
- [ ] separate state change from responses to them (events for notis)

- [x] make a map data structure. no more ids/keys in the array of structs
- [ ] (Removed) bring over the job_updated, job_toggled, and job_exited funcs

Kinda wonky day today. Tried to do some huge refactors that ended up being
too big of a change to quick so I ended up reverting it all. Need to go
slower and just focus on smaller actionable changes.

Architecturallly I'm moving toward a more event queue style loop. I already
have a pretty good model for it with the ppoll loop waiting for signals and
sigchild I just need to separate state changes from the responses to those
state changes so everything doesn't feel as nested. For example the recursive
descent of handling ast chains feels gross. Likewise handling, logging, state
changes, and user facing notifications all in the set_job_state function makes
it much harder to reason about.

So a good start for the event style loop is starting with notis/logs. Instead
of logging messages while im updating the job stat (in reponse to wstats) I can
just add an event to the job. Such as JSTOPPED or JRESUMED, then after
jctl_wait returns a notification module can react to those events specifically
and clear them.

I'm going to enforce an invarient that every consumer will have their own event
queue. Even if multiple consumers react to the same event, for example, a job
transitioning from a stopped to running state, they should all have their own
event to consume. No worrying about if all the modules that need to see it
have, or when to clear it. Each one owns their own event queue and after
consuming an event its cleared.

A problem I encountered implementing non recursive job launches was looping
over the job list while launching new ones. Looping over the jobs after
jctl_wait and seeing which ones exited was easy enough but how do you manage
adding new jobs to the end of the array? You also need to remove the old ones
after wards. So it seems I need some sort of queue for launching jobs that is
separate from the list of jobs.

Another smal refactor I will attempt is the waitpid reaping logic. That should
be able to just reap the statuses and update the jctl structure without having
to repond to every implication of those changes. Later down the pipeline things
can react to the new job state.

---

## 2026-07-22 - (subshell_plan)

- [ ] bring over the job_updated, job_toggled, and job_exited funcs
- [ ] change PSTOPPED etc to JSTOPPED etc

- [x] Implement subshell style implementation for andor chains

It felt really intuitive at first but I feel like this implementation
has some pretty big draw backs. Communication is the main thing. You
would have to set up some pretty extensive back and fourth ipc between
the subshell and the main shell. How dou get pids to display in jctl
messages? How do you report per process wtats?

Another issue is builtins. If you want to be able to run builtins like
builtin && builtin, you can't just execute it in the main shell without
writing custom andor builtin execution logic. But even thats brittle
because what if you have something like builtin && cmd? You would need
to somehoe communicate from the subshell that a builtin needs to be run
in the main shell.

I'm not abandoning this implementation entirely but I'm leaning towards
my initial plan style implementation.

---

## 2026-07-21 - 4a5f82f (andor_plan)


There are definitely routines that can be reused, for example the controlling
termianl set up, with pgid. Also we will need a version of exec_pline that does
not believe it is setting up a job. That means no pgrp filling out. It will
still need to return pids so the subshell can reap them though.

- [x] Implement job-plan style implementation for andor chains

Started hooking andors back up by setting up a ast manager like I planned.
Each plan stores the index of the next pline in the ast and with some janky
communication it works out. But I think there is a much cleaner solution.
Currently the main shell process manages the posistion in the andor chain
and handles both background and foreground job continuation by communicating
with the runner.

I think this current method is overly complex and a simpler solution may be to
fork a subshell that manages an andor chain. That way the subshell can
synchrnously sleep on each job in the chain, execing it immediately while the
main shell treats the entire chain as 1 run time job. The main shell will not
have to track index positions. It can simply fork when there are multiple andor
parts, and have the subshell manage the execution path synchrnously.

This also makes the job id assignment problem a non-issue. Currently we would
have to ensure that we reuse the same job id for each successive job in the
andor chain, because calling create_job always picks the lowest one which may
be free by the time the next job needs to be created. With the subshell method
the job can just be associated with the subshell that will exec each job so the
job id will naturally be tied to the life time of the andor chain.

A tradeoff with this approach is that we would have to selectively enable
certain job control features in subshells in order to print job control update
messages in the subshelll relating to specific parts of the andor chain. Any
updates to the coordinater subshell could still be reported, but we would not
have any wstats in regards to the individual pipelines the subshell is
manageing. Instead of selectively enabling job contrl features we could also
set up a method of IPC to communicate individual pipeline statuses back to
the main shell if we need them.

I'm going to implement it to see how it feels but I'm not sure what I'll land
on. Either seems defensible.

Something im noticing thats causing friction is having to store an id var
inside arrays in order to find the index to delete them/identify them.

---

---

## 2026-07-20 - e2515b3

- [x] send kill to a pgrp that is already exited? (ESRCH should be non fatal)
- [x] validate pgid value before callign kill
- [x] reuse job ids and start with the smallest available
- [x] create kill builtin to target entire pgroups
- [x] create fg and bg builtins
- [x] add command text in job control messages

Realized the issue of a pending TTOU/TTIN and the child unblocking is only
actually an issue if I block TTOU/TTIN. If I ignore them then they aren't made
pending so as long as between the time I unignore them and exec I don't call
anything that could potentially send those signals there isn't any race
possible.

Also when I eventually add job control update messages back to stdout I will
need to disable messages when we are waiting on a specific job in jctl_wait. If
we don't then jctl messages will be written even with an active fg job running
which probably isn't good.

The command text creation is not optimal. I should probably store a copy while
lexing with the entirety of the raw text because thats when its naturally
available instead of reverse engineering it from the ast. For now its fine but
when I work on the jctl output module I will update the lexer to store the raw
text instead. Also notice that I didn't even preserve quote info.

---

## 2026-07-19 - 979f44f

- [x] Initial job control implementation
- [x] Simple SIGHUP propogation

Finally pushed all the changes. Got to a pretty nice spot. Waits are handled
in a single function. It turned out the only difference between the wait loop
on a fg job and in response to sigchild is just the break condition. WNOHANG
for SIGCHLD and the job being stopped or exited for a fg job.

In terms of hooking andor chains back up I think it might actually make sense
to handle it in the main loop, or a separate module, not in runner.c. The
runner module really doesn't need to know about the sources of the jobs at all.
It just needs to somehow communicate with another module that handles the
current andor index.

See jctl_demo_1.mkv and job_ctrl_demo.png

---

## 2026-07-18 - N/A

- [ ] jctl should react to sending STOP then CONT to a single proc job

Couple of things will make the job control implementation easier to develop.

First, not attempting to do any printing of job control messages and printing
all info through the logging module will decouple the ui and the semantics of
the actual job control module. A couple times while debugging I had some janky
output which made me think it might be a semantic issue but it turned out the
structure was fine and it was just a printing issue.

Second, handling pipelines first is definitely the play. And or chains are
essentially just another source of jobs, the new ast and the existing ones
so simplifying the run function for now to just do pipelines will make it
much simpler to reason about.

I've been doing the no-no thing where I make like 500 changes and not commit
any of it but it feels like a really exploratory time. I'm going to start
transitioning into more concrete changes now though as I feel like my mental
model of the implementation is starting to form.

Tommorow's plan will be to continue debugging and testing the fg/bg logic.

---

## 2026-07-17 - 31211d8

- [x] add argc validation function for builtins
- [x] handle SIGINT in repl loop
- [ ] (Removed) set up async handling of SIGCHLD.
- [ ] (Removed) unblock SIGTTOU (any blk/ign sigs) before execing
- [ ] (Removed) save initial procmask then apply it before execing in child
- [ ] (Removed) add regression tests for builtins

Realized that my AST model of a job should be different then my runtime
representation. Jobs in the runtime are really just pipelines. When a job
stops, all the processes in the pipeline are stopped *not* the andor chain.

So the jctl structure will only store pipelines as jobs, with something like a
pointer to the next pipeline in the AST andor chain. the AST andor chain should
be immutable launch instructions which can contain many potential jobs with
launch criteria (andor) whearas the jctl would store run time info relating to
a single job (pline)

This is nice because we don't have to store all the extra pgrp info in every
job or duplicate the state. We just run a pline and then optionally launch
another after based on the AST.

I think its good to think of it as the runner taking job launch instructions 2
different ways. From a new AST or from an existing AST. Each AST has a count of
jobs and a progression tracker. The AST is only dropped and removed as a
potential provider of jobs once all the jobs in it are launched.

Also my pipeline exec failure path leaks persistent resources such as fds and
wait statuses. I currently free the dyn arr of pids and return immediately
without closing any remaining pipe fds. Additionally because I free the dyn arr
I don't add the children of the failed pipeline exec into the job control
structure. This means that when those wait statuses are eventually reaped (for
example asynchrounsly by wait_for_all()) the job control structure will see
pids that are not tracked by it, which could be confusing.

For now I am just going to fix the pfd leak issue, and I will return to the
wait status issue once the job control code is further along as the fix is
going to depend on the implementation.

PS you can diff file blobs, for example:

    git diff HEAD~1:src/main.c HEAD:src/main.c

---

## 2026-07-16 - 00eab5a

- [ ] why are we calling fprintf(stderr,...) in the builtins?

- [x] replace use of errExit(false,...) with fatal()
- [x] set builtin should use the passed in sh_env (store var array in sh_env)
- [x] figure out how to reduce generic dyn_arr resolution boilerplate
- [x] make shell_env a global
- [x] remove module_type.h file requirement
- [x] add a waitpid function for bg children exiting
- [ ] (Removed) think about shell life time clean up.

Discovered a way to remove the annoying "module_types.h" files. I just
needed to declare the struct tags in the header while keeping the typedefs
and struct definitions *separate* but defined in the same h file.

I could come up with some system to automate the declaration lines (the
simplest would be to just declare all types added even scaler types and
silence the "Declaration does not declare anything" warning but for the sake of
simplicity I'll just declare them manually. It makes it more explicit too.

See dyn_arr.h(9-18,22-34), parser.h(20-25)

Also changed the format of the logs. The task backlog being duped everyday is
noisy so it's now in a separate todo.md file which can be interogated with git.
The *Next*, *Completed*, and *Notes* section will stay here because they all
change everyday but the task backlog could be the same for many days or only be
slightly different.

To see the state of the backlog for any entry use:

    git show <hash>:path

So for todays todo.md state you would use:

    git show 00eab5a:docs/todo.md

---

## 2026-07-15

- [ ] set builtin should use the passed in sh_env (store var array in sh_env)
- [ ] figure out how to reduce generic dyn_arr resolution boilerplate

- [ ] save initial procmask then apply it before execing in child
- [ ] figure out way to automate test file seeing new modules
- [ ] on exec_pline failure, excess pfds in parent should be closed
- [ ] on init failure, the object should be safe to call free on (zero out)
- [ ] set up async handling of SIGCHLD.
- [ ] add regression tests for builtins
- [ ] why are we calling fprintf(stderr,...) in the builtins?
- [ ] add err_msg to the fail: label and remove them from syscalls in exec_pline
- [ ] think about any life time resources the shell will need to clean up.
- [ ] errExit early and use exit handlers to clean up persistant state
- [ ] Find out why we get this output from 'exec valgrind ./run_all.sh'
        ```Warning: ignored attempt to set SIGKILL handler in sigaction();
                the SIGKILL signal is uncatchable
        Warning: ignored attempt to set SIGSTOP handler in sigaction();
                the SIGSTOP signal is uncatchable```

**Completed**
- [x] use pselect to wait on tty_fd and signal delivery.
- [x] change job->bg to a boolean type
- [x] factor out pipeline execution logic from executor

Starting to implement the cleaner model of the jobctl/runner being the main
driver of the job loop whereas the executor is more of a pipeline execer. Seems
to be the right divide. Job control needs to see everything to manage handles.
The executor just execs a pipeline and optionally puts the pgroup as the
fgroup so it can be pretty naive to the job control state.

Interesting that there is no method of atomically unblocking or unignoring a
signal then execing. There's always a race condition between unblocking it and
and execing.

So for example with SIGTTOU im currently just blocking it but I'll actually
need to set up a dummy handler so that in the child it will be reset to dfl.
and if the parent receives it, it just consumes it and does nothing. I could
still block it and unblock it before execing (with the handler still installed
of course) for preformance reasons but the result should be the same.

---

## 2026-07-14

- [ ] change job->bg to a boolean type

- [ ] set up async handling of SIGCHLD.
- [ ] add regression tests for builtins
- [ ] why are we calling fprintf(stderr,...) in the builtins?
- [ ] add err_msg to the fail: label and remove them from syscalls in exec_pline
- [ ] think about any life time resources the shell will need to clean up.
- [ ] errExit early and use exit handlers to clean up persistant state
- [ ] Find out why we get this output from 'exec valgrind ./run_all.sh'
        ```Warning: ignored attempt to set SIGKILL handler in sigaction();
                the SIGKILL signal is uncatchable
        Warning: ignored attempt to set SIGSTOP handler in sigaction();
                the SIGSTOP signal is uncatchable```

Discovered a couple of nuances with job control today.

First my job control sturcture was off. It was essentially a dynamic array of
pgroups but that only describes pipelines when jobs should be arrays of
pipelines. So I added one level of array nesting.

Second is that It's not going to be as simple as just firing off the job and
returning the prompt when running in the background because the andor chain
still depends on reading the return status from each pipeline. So there needs
to be a sort of back and forth between waiting and execing which has to be
handled asynchrounsly.

This makes me think that job control should actually be a higher level entity
then the executor not the other way around. The executor should honestly just
handle pipeline execs. Job control should manage the list of job asts, track
which pipeline is next to be exected in the andor chain, and then delegate to
the executor to actually execute them. So it essentially becomes a state
tracker for all the jobs you have. andor delegation should not be an executor
concern.

---

## 2026-07-13

- [ ] set up async handling of SIGCHLD.

- [ ] add regression tests for builtins
- [ ] why are we calling fprintf(stderr,...) in the builtins?
- [ ] add err_msg to the fail: label and remove them from syscalls in exec_pline
- [ ] think about any life time resources the shell will need to clean up.
- [ ] errExit early and use exit handlers to clean up persistant state
- [ ] Find out why we get this output from 'exec valgrind ./run_all.sh'
        ```Warning: ignored attempt to set SIGKILL handler in sigaction();
                the SIGKILL signal is uncatchable
        Warning: ignored attempt to set SIGSTOP handler in sigaction();
                the SIGSTOP signal is uncatchable```

**Completed**
- [x] Create helper functions for signal semantics (blocking/ignoring/handlers)
- [x] Split up the shell_state.c function into jobctl and variable modules
- [x] Fix bug related to static variable in header being included to srcs

Mostly conceptual work today. Tommorow I plan to set up the async handling
of SIGCHLD which will be the backbone of the job control loop. Both paths
(fg and bg jobs) should be handled pretty simularly. See *flow.md*

---

## 2026-07-12

- [ ] Use epoll_pwait/ppoll/pselect to wait on tty_fd and signal delivery
- [ ] add err_msg to the fail: label and remove them from syscalls in exec_pline
- [ ] think about any life time resources the shell will need to clean up.
- [ ] errExit early and use exit handlers to clean up persistant state

**Completed**
- [x] Add initial job control structures
- [x] Replace use of C11 getline function with new input module

The semantics around SIGHUP, SIGCHLD, and blocking calls is requiring some
careful thought. I'm going to need 2 separate modes for running a job. One that
is guaranteed to not block (not reap children) and another that does. This is
because if a job is being run in the foreground, the parent does want to block.
Convrsely if the job is run in the background it should be handled async by a
SIGCHLD handler.

I'm going to need to block SIGHUP and SIGCHLD, install handlers for them that
set a global flag, then use a function like epoll_pwait to atomically unblock
and wait on the ttyfd and signal devlivery.

If a job is run in the *foreground* then the shell should exec the pipeline,
move the pipeline pgid to the foreground add the pgroup to the job control
structure, collect the pids and then block on waitpid until it reaps all the
children then return to the epoll_pwait call.

    The reason we still add the pgroup the the job control structure is because
    if the user suspends all the processes in the fgroup such as through C-Z
    then the job would have to be moved to the background and tracked through
    job control.

If the job is run in the *background* then the shell should exec the pipeline,
add the pgroup to the job control structure, and then immediately return to the
epoll_pwait call where any future wait statusus will be reported asynchrounsly.

The interesting case which I don't yet know how I would implement is if you have a background job running with another job in the foreground that runs for a while (such as ping) what happens if the background job has a wait status to report?

One idea: we would already be blocking at the waitpid call (for example waiting
for ping to exit) so we could just wait for *any* pid and report the status
while we are there (while updating the job control structure). Then when we
successfully consume a wait status for all of the children in the job control
flow returns the to shell. That seems like it could work because just reaping
the children wont remove the pending SIGCHLD.

Essentially the invariant should be that every waitpid call is routed through
the job control update function. That allows us to report on statuses that
happen to be available as soon as possible when blocking on a foreground job.

---

## 2026-07-11


- [ ] add err_msg to the fail: label and remove them from syscalls in exec_pline
- [ ] think about any life time resources the shell will need to clean up.
- [ ] errExit early and use exit handlers to clean up persistant state

**Completed**
- [x] block SIGTTOU so that tcsetpgrp() doesn't fail with ENOTTY
- [x] add tcsetpgrp call in child too; same race fix as setpgid
- [x] run the job_mon.c program to verify job control setup

Figured out the bug!

What was happening is I was calling tcsetpgrp from an orphaned bg process
group. So 2 separate rules and one non obvious conversion was happening.

First even with the NOSTOP flag being set there are functions where SIGTTOU is
still generated when called by a bg process group. tcsetpgrp which I was
calling, is one of them.

Next because I was calling it from the sesion leader which is by definition in
an orphaned process group (initially), the orphaned process group rule takes
precedence and the syscall should instead fail and return EIO.

But the final and most confusing part is that tcsetpgrp doesn't actually return
EIO. It instead exposes that failure path through ENOTTY which the man page
description describes as:

    The calling process does not have a controlling terminal, or it has one but
    it is not described by fd, or, for tcsetpgrp(), this controlling terminal
    is no longer associated with the session of the calling process.

and the errno string as:

    tcsetpgrp: Inappropriate ioctl for device

which was quite confusing. The fix is simply blocking or ignoring SIGTTOU which
causes the fuctions like tcsetpgrp to succeed.

---

## 2026-07-10

and then attempt to read from the terminal and see if you still get EIO.

Also see if the tcsetpgrp call returns ENOTTY like in the shell. If it doesn't
then it's definitely my code causing the bug.

- [ ] add err_msg to the fail: label and remove them from syscalls in exec_pline
- [ ] run the job_mon.c program to verify job control setup

**Completed**
- [x] parent should report STOPPED and CONTINUED through waitpid
- [ ] (Removed) handle SIGTTIN in child

Worked through a bad misconception that was causing a lot of confusion. For
some reason when I read that "by defintion a session leaders process group is
orphaned" my brain filled in the blank to be "so the normal orphaned process
group rules don't apply to it". That was making it very confusing as to why in
a test program I wrote when the controlling process is in a background group
and tries to read from the controlling terminal while not having set up a
signal handler for SIGTTIN it was getting EIO after calling read. I thought it
should stop the process no? But no, the rules do apply to it just like any
other process group. So no matter what a session leaders process group will
always be orphaned.

Also relating to that, its not the case that a session leaders process group
will *always* be orphaned. You could have a situation where process A creates a
session, forks B, B moves to a new process group in the same session, B forks
C, then C moves to A's process group. Now the session leader's (A) process
group has another process in it (C) that has a parent (B) in another process
group but the same session.

---

## 2026-07-9


- [ ] handle SIGTTIN in child
- [ ] parent should report STOPPED and CONTINUED through waitpid
- [ ] add err_msg to the fail: label and remove them from syscalls in exec_pline
- [ ] run the job_mon.c program to verify job control setup

**Complete**
- [x] refactor exec_pline

Job control is pretty interesting. Just re-reading some material on it
and testing the waters for now. Already ran into a head scratcher but It
shouldn't be too bad. Why is tcsetpgrp failing... I don't think its the
fd not refering to the controlling terminal but the pgrp thing should also
be right. Good luck tommorow me.

---

## 2026-07-8


Where is everyone?

**Complete**
- [x] err_exit should always exit with EXIT_FAILURE, use _exit where needed
- [x] use statfs to discern pipes from fifos in validate_pfd_count
- [x] add happy path tests for redirections
- [x] set builtin should not allow key to have ' '
- [x] set builtin should not allow key to have any symbols besides _ or -
- [x] add da_delete function for the st_unset_var function
- [x] write unset builtin
- [x] add a separate source file for the builtins.
- [x] move out error checking from buitins into "try run builtin"
- [x] add arg handling to exit builtin
- [x] Use X macros to centralize da_array registration
- [ ] (Removed) set builtin should not allow duplicate key entries
- [ ] (Removed - requires expander overhaul) Expand unquoted ~ with $HOME
- [ ] (Removed) use xda_arr log helpers but for shell modules
- [ ] (Removed) Add logging of file descriptors using proc/pid/fd
- [ ] (Removed) Come up with a system for toggleable tracing.

Lots done today, sort of just checking stuff off. Moving the builtins to
their own source was a nice change, the api it actually needs to expose
turned out to be tiny (just try_run_builtin()) so the executor got a lot
simpler.

I don't think proactively writing trace code makes sense after thinking about
it. It should probably naturaly develop from just debugging areas of code where
you write print statements to check assumptions then over time if those print
statements keep being useful you build some structure around it so that they
stay up and you don't start from zero every time. But the shell is still simple
enough that debugging still feels pretty surface level. No need for permanent
traces yet.

Choosing the boring todo items and just sticking with them seems to pay rent
much more then following interesting little rabbit holes. Going to try and do
that more. I got a suprising amount done today just by choosing a todos.

When you choose a todo and then another good next step arises from working on
it, I think its better to not do it right away. Write it down and finish the
current item even if it would just be deleted/reverted by the next step
anyways. I think its better because you don't want to stack changes, you start
the current todo with some assumptions and if mid way through the todo you move
on to another todo you discovered in the half finished state of the first todo
its as lot easier to forget the initial assumptions and break something. It
feels really tempting to just do it quickly becuase it seems directly related
but its not. Its it's own unique todo that you may or may not want to do after.

---

## 2026-07-7

- [ ] add happy path tests for redirections

**Expander**
- [ ] set builtin should not allow key to have ' '
- [ ] set builtin should not allow key to have any symbols besides _ or -
- [ ] set builtin should not allow duplicate key entries

**Misc**
- [ ] Expand unquoted ~ with $HOME
- [ ] Use X macros to centralize da_array registration
- [ ] Consider recreating the xda_arr log helpers but for shell modules
- [ ] Add logging of file descriptors using /proc/pid/fd...
- [ ] Come up with a system for toggleable tracing.

**Complete**
- [x] Remove all xsyscall macros. logs aren't meant to be hidden
- [x] Add macro wrappers for logs that preserve context macros
- [x] Add a validation func for fd count in exec_pipeline
- [x] Write redir expansion function
- [x] Add initial redirecion implementation in executor

All planned features are done! Except job control of course. But redirections,
variable expansion, pipelines, and andor chains are all implemented. I think I'm
going to spend the next week cleaning up, adding tests, and scoping out how
job control will be implemented.

Also pondering adding a script mode. At the simplest level its as simple as
just swapping the input source from lines from the interactive getline() loop
to a small binary parsing lines from a script file.

Control structures like if statements and loops wouldn't actaully be that hard
to implement at the executor level. It would just be one or multiple andor
chains with meta data describing how many times to run them in order. No need
to make a boolean system either, you can just use the return status of the
commands so if statements and boolean logic is pretty simple too.

---

## 2026-07-6


**Expander**
- [ ] set builtin should not allow key to have ' '
- [ ] set builtin should not allow key to have any symbols besides _ or -
- [ ] set builtin should not allow duplicate key entries

**Misc**
- [ ] Expand unquoted ~ with $HOME
- [ ] Use X macros to centralize da_array registration
- [ ] Consider recreating the xda_arr log helpers but for shell modules

**Complete**
- [x] Add an API func sh_run so valgrind can see memory issues during tests
- [x] Write regression tests for variable logic.
    - [x] $FOO -> 'bar'
    - [x] \$FOO -> '$FOO'
    - [x] $FOOword -> '' (assuming FOOword is not a real key)
    - [x] $FOO zoo -> 'bar zoo'
    - [x] bee$FOO -> 'beebar'
    - [x] $FOO\bee -> 'barbee'
    - [x] $FOO$FOO -> 'barbar' (doesn't work)
    - [x] $FOO\$FOO -> 'bar$FOO' (doesn't work)
- [x] (Done a while ago) Expander removes double quotes based on quote mode
- [x] (Done a while ago) Expander builds arg value for ps_redir
- [ ] (Removed) Write a map data structure.
- [ ] (Removed - scope) Add generic io num tokens

Wen't down a pretty unproductive rabbit hole trying to refactor and simplify
exec_pipeline. Had a whole state structure tracking the saved pfd and
everything but I ended up scrapping it after like 2 hours. Oh well. At least I
understand what doesn't work better.

Made some last minute progress when I actually just stuck to the task list! You
can now specify the input and output fd's for sh_run so valgrind can see them
during tests and we got all the new regression tests for the expander
implemented and passing + no valgrind errors.

---

## 2026-07-5

    - [ ] $FOO -> 'bar'
    - [ ] \$FOO -> '$FOO'
    - [ ] $FOOword -> '' (assuming FOOword is not a real key)
    - [ ] $FOO zoo -> 'bar zoo'
    - [ ] bee$FOO -> 'beebar'
    - [ ] $FOO\bee -> 'barbee'
    - [ ] $FOO$FOO -> 'barbar' (doesn't work)
    - [ ] $FOO\$FOO -> 'bar$FOO' (doesn't work)

**Expander**
- [ ] Expander removes double quotes based on quote mode
- [ ] Expander builds arg value for ps_redir
- [ ] set builtin should not allow key to have ' '
- [ ] set builtin should not allow key to have any symbols besides _ or -
- [ ] set builtin should not allow duplicate key entries

**Misc**
- [ ] Logs don't make line number sense. calling LOG in xclose is bad
- [ ] Write a map data structure. Perhaps using binary tree already wrote
- [ ] Expand unquoted ~ with $HOME
- [ ] Add generic io num tokens so redirects can apply to any fd num
- [ ] Use X macros to centralize da_array registration
- [ ] Consider recreating the xda_arr log helpers but for shell modules

**Complete**
- [x] Create a dynamic string module. s->data\[s->len\] == '\0' invariant

Expansion started. Looking real important to have the executor regression tests
run under valgrind. A whole new suite of funcs which depend pretty heavily on
valgrind (variable expansion tests) are now needed and basically every feature
from here on out will be tested through the executor. So thats the next thing
im doing.

The dynamic string mod was much simpler then I thought. I decided to just
literally figure out exactly what was needed in the expander and just implement
that. It ended up being a dedicated strcat function, and a character push
function. The rest is basically just a copy from the dynamic array module. Of
course it gets more useful if you can do insertions, deletions, appends, and
you can do them with both char * and 2 dynamic strings. Also certain algorithms
as nice to have's like str.reverse(), str.compare(), etc.

One thing I'm unsure of is the "detach behaviour". The c_str is allways
malloc'd and a lot of the time its nice to be able to just return the c_str
from a function but it feels a bit weird to call d_str_init() and not
d_str_free(). It's fine but it might point to needing a dedicated detach
function (which I opted against for now becuase it felt like a whole bunch of
ceramony for no real gain) or just using the dynamic string everywhere. (or
just more places).

---

## 2026-07-4

**Expander**
- [ ] Expander removes double quotes based on quote mode
- [ ] Expander builds arg value for ps_redir
- [ ] set builtin should fail if argv(1) has any whitespace

**Misc**
- [ ] Write a map data structure. Perhaps using binary tree already wrote
- [ ] Add an API func sh_run so valgrind can see memory issues during tests
- [ ] Expand unquoted ~ with $HOME
- [ ] Add generic io num tokens so redirects can apply to any fd num
- [ ] Use X macros to centralize da_array registration
- [ ] Consider recreating the xda_arr log helpers but for shell modules

**Complete**
- [x] Create utils.c/h files for the err(x) funcs and common macros
- [x] Start basic lexer error status return value
- [x] Add shell variable support with set builtin. just storage no usage yet
- [x] Start expander variable parsing
- [ ] (Removed - bad coupling) Lexer/Parser calls err_msg function
- [ ] (Removed - more specific todo added) Add redirection handling

Decided to not add logs to the lexer and parser modules. Seemed like annoying
coupling especially because the api is just 2 functions each and called at only
1 place. I think better to remove the dependency and just return a status code
and have 1 more func to return a static struct with more error information if
needed.

Realized I definitely need a dynamic string module in order to not go crazy
writing the expander. The expander has variable length segments, words, args,
expansions that can result in longer, shorter, equal length strings, it has to
do concats, insertions, deletions.. you get the picture.

I also am going to need a map data structure for shell variables. At least the
set builtin was dead simple to implement becuase the parser already handles
what counts as a word for the 

---

## 2026-07-3


- [ ] Add an API func sh_run so valgrind can see memory issues during tests
- [ ] Add redirection handling
- [ ] Start expander variable parsing
- [ ] Expand unquoted ~ with $HOME
- [ ] Add generic io num tokens so redirects can apply to any fd num
- [ ] Use X macros to centralize da_array registration

**Complete**
- [x] In the fork loop, store and track pids you create and wait specifically
- [x] Factor out wait loop and wait only for the pids you create

Good day today, had those curtains installed so kind of distracted. They
are pretty nice tho.

---

## 2026-07-2

- [ ] Create utils.c/h files for the err(x) funcs and common macros
- [ ] Lexer/Parser calls the err_msg function

- [ ] Add an API func sh_run so valgrind can see memory issues during tests
- [ ] Add redirection handling
- [ ] Start expander variable parsing
- [ ] Expand unquoted ~ with $HOME
- [ ] Add generic io num tokens so redirects can apply to any fd num

**Complete**
- [x] Move argv creation responsibility from executor to expander
- [x] Add -c mode so you can capture shell output for regression tests
- [x] Add andor and pipeline regression tests
- [x] Builtin paths implemented for parent and sub shells
- [x] Refactor sh_run from switch to if statements
- [ ] (Removed) Executor diagnostic module for interacting with the shell
- [ ] (Removed - obvious) Job control
- [ ] (Removed - obvious) Add switch case to the loop based on quote level

Some good simplifications today. Don't need the convoluted sh_return structure,
I just return the exit status of the last pipe or on parent shell failure I
print a errmsg and return -1.

Also after seeing that sh also just nukes the process image and gets lots of
"still reachable" leaks in valgrind I very quickly adopted that method as well.
Much simpler then trying to set up weird exit handlers or pass variables around
just to free something thats going to be nuked anyways.

Last but not least, I think I'm done with switch statements except for very
obvious uses like maps or enum resolution. Everytime I use them for more
logical stuff It ends up being less readable and better implemented with if
statements.

---

## 2026-07-1


**Diagnostics**
- [ ] Lexer/Parser diagnostics for known failure paths at least
- [ ] Executor diagnostic module for interacting with the shell

**Executor**
- [ ] Add redirection handling
- [ ] Job control

**Expander**
- [ ] Add switch case to the loop based on quote level
- [ ] Expand unquoted ~ with $HOME

**Complete**
- [x] Create helper functions for the pipeline wiring logic
- [x] In run_pipeline only create a pipe if there is a next command
- [x] Rename read_fd and pfd to make more sense semantically
- [x] Refactor the pipeline->cmds.size == 1 path

Good day today. Simplified the run_pipeline structure a lot. While working with
the pipeline algo I was recommended to use a truth table and after writing it
out I saw the use pretty clearly. Formalizing this type of logic is probably
pretty good for efficiency so I'm going to start a discrete math text after
geometry!

---

## 2026-06-30

- [ ] Rename read_fd and pfd to make more sense semantically
- [ ] Create helper functions for the pipeline wiring logic
- [ ] Refactor the pipeline->cmds.size == 1 path

Think about what it means logically for the size == 1 case to be handled
generically. It just means its a pipe with no input or output fds.

LOL after looking at it again im pretty it ALREADY handles size == 1 Well this
task should be easy then.

**Diagnostics**
- [ ] Lexer/Parser diagnostics for known failure paths at least
- [ ] Executor diagnostic module for interacting with the shell

**Executor**
- [ ] Add redirection handling
- [ ] Job control

**Expander**
- [ ] Add switch case to the loop based on quote level
- [ ] Expand unquoted ~ with $HOME

**Complete**
- [x] Remove the LOG_EXIT style functions in favor of explicit _exit calls
- [x] Simplify the log_msg function; just use static storage
- [x] exit builtin "proof of concept"

log_msg function way simpler. Just using static storage for the fields
is much more sane.

Starting to sus out the needed structure for builtins. A query function that
can check argv(0) and return some sort of code is going to be my first play.

---

## 2026-06-29

- [ ] Remove the LOG_EXIT style functions in favor of explicit _exit calls

**Diagnostics**
- [ ] Lexer/Parser diagnostics for known failure paths at least
- [ ] Executor diagnostic module for interacting with the shell

**Executor**
- [ ] Add redirection handling
- [ ] Job control

**Expander**
- [ ] Add switch case to the loop based on quote level
- [ ] Expand unquoted ~ with $HOME

**Complete**
- [x] Remove all unnecessary identifier prefixes on static types
- [x] Replace the log_info/err etc functions cause macros do their job
- [x] Add log_exit style functions as a convenience
- [x] (Started) wrap system calls to add trace level log messages automatically
- [ ] (Removed) system call wrappers can have define checks for toggling tracing

Good day today, made some good progress with logging/diagnostics. A big
takeaway for the day would be that after a fork the shell basically treats the
sub shell as any other command in a pipeline. Theres a little pre exec
procedure but regardless of if it fails before the exec, on the exec, or after,
the shell treats it the same.

Failed before the exec? The subshell just prints to stderr (like any other
program) then terminates. The parent shell doesn't care.

Exec failed? The subshell just prints to stderr and exits with 127, again the
parent shell doesn't need to know the details of how you failed just if you did
or not.

Initially I was overcomplicating it becuase I was thinking that if you had a
"shell" error like the subshell exec call failing I thought there would have to
be some special clean up or the shell would need to cancel the rest of the
pipeline or something. But no, even if it does fail before the exec it works
out fine. The next program that tries to read stdin would just see EOF because
the subshell doesn't write anything to the pipe and then closes immediately.

Besides there is no way to differentiate the subshell exiting before the exec
and retruning 127 and the exec suceeding where the execced program returns 127
anyways.

So the subshell basically just becomes another program in the pipeline,
printing to stderr if it encounters any issues.

---

## 2026-06-28

- [ ] Add log_exit style functions as a convenience
- [ ] Add test file for regression tests

**Logging**
- [ ] wrap system calls to add trace level log messages automatically
- [ ] system call wrappers can have define checks for toggling tracing

**Diagnostics**
- [ ] Lexer/Parser diagnostics for known failure paths at least
- [ ] Executor diagnostic module for interacting with the shell

**Executor**
- [ ] Add redirection handling
- [ ] Job control

**Expander**
- [ ] Add switch case to the loop based on quote level
- [ ] Expand unquoted ~ with $HOME

**Complete**
- [x] Record exit status of each pipeline for andor logic
- [x] Implement && and || handling
- [x] run_pipeline reimplemented iteratively
- [x] Simple logging module
- [x] Use tail -F plus a sym link to the latest session log
- [x] The log_msg function should call write once so its atomic
- [x] Remove all unnecessary identifier prefixes on static types
- [ ] (Removed) Investigate very bad clangd performance on test_parser.c
- [ ] (Removed) Use --error-markers option to color valgrind output
- [ ] (Removed) Rewrite the run_all.sh script to use a shell function
- [ ] (Removed) Parse out "PASS" lines from the run_all.sh script
- [ ] (Removed) Block valgrind output if any tests fail
- [ ] (Removed) Write a visualizer for lexer and parser
- [ ] (Removed) Start a diagnostics module
- [ ] (Removed) Parse for $ and expand any relevant env variables
- [ ] (Removed) Replace \n with a real newline in arg
- [ ] (Removed) Change the file names for dyn_arr, maybe dynarr
- [ ] (Removed) Maybe add explicit parenthesis to ALL macro args no matter what

Things are picking up! The data structures I toiled over seem to be proving
their worth. && and || was pretty trivial and redirecitons shouldn't be too
bad.

Moving into a repl style debugging work flow now. Hand crafted tests are too
slow (Will still write regression tests tho). The feed back is much faster with
interactive shell sessions + real time logs.

See pics/first_repl.png for an example repl session at this stage.

The (Removed) items in the task list just means that they either weren't
relevant enough for the current state of the project and they were just adding
noise to the task list or were solved inadvertently and made a non issue.

---

## 2026-06-27


**Logging**
- [ ] The log_msg function should call write once so its atomic
- [ ] Use tail -F plus a sym link to the latest session log
- [ ] Add log_exit equivalents
- [ ] Replace the log_info/err etc functions cause macros do their job
- [ ] investiage why C-d to command 'cat' causes no waitpid logs
- [ ] wrap system calls to add trace level log messages automatically
- [ ] system call wrappers can have define checks for toggling tracing

**Diagnostics**
- [ ] Lexer/Parser diagnostics for known failure paths at least

**Executor**
- [ ] Set up any relevant redirections
- [ ] Add test file for regression tests
- [ ] Record exit status of each pipeline for andor logic

**Expander**
- [ ] Parase for $ and expand any relevant env variables
- [ ] Expand unquoted ~ with $HOME
- [ ] Replace \n with a real newline in arg

**Tooling**
- [ ] Investigate very bad clangd performance on test_parser.c
- [ ] Use --error-markers option to color valgrind output
- [ ] Rewrite the run_all.sh script to use a shell function
- [ ] Parse out "PASS" lines from the run_all.sh script
- [ ] Block valgrind output if any tests fail

**Misc**
- [ ] Remove all unnecessary identifier prefixes on static types
- [ ] Write a tree view helper (Maybe generic?)
- [ ] Start a diagnostics module
- [ ] Maybe add explicit parenthesis to ALL macro args no matter what
- [ ] Change the file names for dyn_arr, maybe dynarr

**Complete**
- [x] Hook up procceses in pipelines before execing

Pipelines now work. Realizing I'm going to need a logging module now that
forking is on the table. Might look into debugging multi process programs.
pics/milestone2.png shows a pipeline exec.

Should forked shells return -1 on failure if they fail before exec?

How can we have diagnostics for forked shells that have already set their fd's
in a pipeline? In other words they don't have access to the terminals stdout
anymore.

Why doesn't ./seashell cat receive C-d?

---

## 2026-06-26


**Executor**
- [ ] Set up any relevant redirections
- [ ] Record exit status of each pipeline for andor logic

**Expander**
- [ ] Parase for $ and expand any relevant env variables
- [ ] Expand unquoted ~ with $HOME

**Tooling**
- [ ] Investigate very bad clangd performance on test_parser.c
- [ ] Use --error-markers option to color valgrind output
- [ ] Rewrite the run_all.sh script to use a shell function
- [ ] Parse out "PASS" lines from the run_all.sh script
- [ ] Block valgrind output if any tests fail

**Misc**
- [ ] Remove all unnecessary identifier prefixes on static types
- [ ] Write a tree view helper (Maybe generic?)
- [ ] Start a diagnostics module
- [ ] Maybe add explicit parenthesis to ALL macro args no matter what
- [ ] Change the file names for dyn_arr, maybe dynarr

**Complete**
- [x] Replace integer boolean with the actual boolean type
- [x] In spec.md write out how redirects should work
- [ ] (Removed) Fill out the rough skeleton of the mod/parser.md contract

MILESTONE! All the layers are created and we can officially go from a shell
command to an execed program! The executor is just running commands and not
doing any pipeline hookups, andor logic, or redirections but its nice to
see the core flow working. See pics/milestone1.png for a test run.

Expander should parse redirects and just apply the fd dup rule naively so
later redirects are the one you end up with if multiple are provided.

---

## 2026-06-25


**Start**: `kind_is_delim()` and `kind_is_double_char_op()` should both return
`true` or `false` not `0` or `1`.

**Context**: Simply better readability.

**Complete**: All appropriate variables changed to bool instead
of int and all literals changed to true and false.

**Tooling**
- [ ] Investigate very bad clangd performance on test_parser.c
- [ ] Use --error-markers option to color valgrind output
- [ ] Rewrite the run_all.sh script to use a shell function
- [ ] Parse out "PASS" lines from the run_all.sh script
- [ ] Block valgrind output if any tests fail

**Documentation**
- [ ] Fill out the rough skeleton of the mod/parser.md contract
- [ ] In spec.md write out how redirects should work

**Misc**
- [ ] Remove all unnecessary identifier prefixes on static types
- [ ] Write a tree view helper (Maybe generic?)
- [ ] Start a diagnostics module
- [ ] Maybe add explicit parenthesis to ALL macro args no matter what
- [ ] Change the file names for dyn_arr, maybe dynarr

**Complete**
- [x] _Generic interface (part 2) used at all call sites
- [x] Make helper macro for the push then init pattern
- [x] Silence the "static function not used in TU" nonsense
- [x] Change `malloc()` for `calloc()` wherever it makes sense

Tried to fix the unused header warning in parser.c due to IWYU seeing that we
only use the typedef from lexer_types.h and incorrectly concluding that the
definition in lexer.h is not needed, even though we preform member access which
does require the full definition.

This is not an architectural problem just a result of IWYU style ownership
being quite opinionated and strict. Going forward I'm just going to silence
warnings of this class.

The flow going forward will be if you only need types you include mod_types.h.
If you only need definitions you include mod.h. If you wanted to be more
explicit you could also include the mod_types.h file when you need definitions
(because you would be using the typedefs regardless) but for the sake of
brevity I won't.

dyn_arr.c is no longer C portable because of the addition of the GNU statement
expression macro.

The da_push_init helper has a nice benefit of enforcing the memory contract.
Any struct that can manage dynamic memory should be set to a known state before
use. This helper combines those 2 operations so its harder to forget.

---

## 2026-06-24

**Start**: Add the second generic macro to call the selected function.

**Context**: We just made the generic interface, its tested and
in a nice spot. We just haven't actually replaced all the typed
calls yet, so this is the easy part!

**Completion**: All relevant calls replaced with the new generic
macro function.

**Dynamic Array**
- [ ] Make helper macro for the `da_push` + init pattern

**Tooling**
- [ ] Investigate very bad clangd performance on test_parser.c
- [ ] Silence the "static function not used in TU" nonsense
- [ ] Use --error-markers option to color valgrind output
- [ ] Rewrite the run_all.sh script to use a shell function
- [ ] Parse out "PASS" lines from the run_all.sh script
- [ ] Block valgrind output if any tests fail

**Documentation**
- [ ] Fill out the rough skeleton of the mod/parser.md contract
- [ ] In spec.md write out how redirects should work

**Misc**
- [ ] Change `malloc()` for `calloc()` wherever it makes sense
- [ ] Replace integer boolean with the actual boolean type
- [ ] Remove all unnecessary identifier prefixes on static types
- [ ] Debug dump tree view helper (Maybe generic?)
- [ ] Start a diagnostics module
- [ ] Centralize clang build flags (like -gnu23 so its easier to change)

**Complete**:
- [x] _Generic interface for da_type functions

Figured out a way to fix the circular dependency (with dyn_arr.h and
the module headers) that arised when I realized that the _Generic selector
needed to see all the declarations and types of the dynamic arrays.

At first the problem was that I was trying to use typedef statements as forward
declarations but that doesn't work cause I had duplicate typedefs in the module
headers.

So my idea was to add only the typedef statements themselves into header files
so that the dyn_arr.h file could include it while the module can still include
the dyn_arr.h file.

As a consequence the new contract is that dyn_arr types are centralized.
Registration requires a DEFINE macro invocation in dyn_arr.c and a DECLARE
macro invocation in dyn_arr.h.

May be worth also creating a dyn_arr_types.h file as well and move the typedef
in the DECLARE macro into something like a DEFINE_DYN_ARR_TYPE macro to be
consistent with the other modules but it seems needless for now.

---

## 2026-06-23

- [ ] _Generic interface for da_type functions

**Start**: Remove all the scattered DEFINE_DYN_ARR macro invocations,
then for each one, add an invocation of DECLARE_DYN_ARR in dyn_arr.h
and DEFINE_DYN_ARR in dyn_arr.c. Then compile and see if the new structure
is working.

**Context**: We're currently in the process of adding the _Generic interface
for the dyn_arr but the current method of defining an array in one shot where
needed (like da_cmd in parser.h) won't work because for a file to call the
generic interface it needs to know about each possible type it can resolve too
as well as the functions declarations.

We created a declare macro that has the declarations for each function as well
as moved the struct definition into it. So the contract going forword will be
for every new dyn arr that's needed we invoke the DECLARE macro in dyn_arr.h
and the DEFINE in dyn_arr.c. That allows each file to invoke the generic
interface without needing to include entire modules.

**Completetion**: Generic dynamic array interface added, tests
added.

**Dynamic Array**
- [ ] Make helper functions for the `da_push` + init pattern

**Tooling**
- [ ] Investigate very bad clangd performance on test_parser.c
- [ ] Silence the "static function not used in TU" nonsense
- [ ] Use --error-markers option to color valgrind output
- [ ] Rewrite the run_all.sh script to use a shell function
- [ ] Parse out "PASS" lines from the run_all.sh script
- [ ] Block valgrind output if any tests fail

**Documentation**
- [ ] Fill out the rough skeleton of the mod/parser.md contract
- [ ] In spec.md write out how redirects should work

**Misc**
- [ ] Change `malloc()` for `calloc()` wherever it makes sense
- [ ] Replace integer boolean with the actual boolean type
- [ ] Remove all unnecessary identifier prefixes on static types
- [ ] Debug dump tree view helper (Maybe generic?)
- [ ] Start a diagnostics module

**Complete**
- [x] Factor out the growth pattern in `da_push()` into `da_reserve()`

The refactor felt clean, the interface seems simpler and theres no longer any
malloc special case after realizing that realloc with a null pointer is just
the same as an equivalent malloc call.

da_init can no longer fail (it just zeroes out the struct) but I will still
check for -1 returns to stay consistent with the rest of the init functions.

Came up with the supposedly good _Generic pattern myself which was cool.
Basically you define 2 macros: One for function selection only and another for
making the actual call with the resolved function. The key takeaway being that
even if a type case is never selected the resolution still has to be valid C.

---

## 2026-06-22

**Start**: Write the `da_reserve()` function. After you do that you can
remove the initial capacity parameter from the da_init functions.

**Context**: Removing the initial capacity paramter is nice because in every
place I call the init function im passing 0 anyways. But I'm not just removing
the functionality the user will still be able to call the `da_reserve()`
function (after `da_init()`) if they need to. The same function that the
`da_push()` will be calling, which seems like good consistency.

**Completion**: `da_reserve()` function written, core unit tests written
and passed, `da_push()` calls it, and initial capacity function in da_init
removed.

**Dynamic Array**
- [ ] _Generic interface for da_type functions
- [ ] Make helper functions for the `da_push` + init pattern

**Tooling**
- [ ] Investigate very bad clangd performance on test_parser.c
- [ ] Silence the "static function not used in TU" nonsense
- [ ] Use --error-markers option to color valgrind output
- [ ] Rewrite the run_all.sh script to use a shell function
- [ ] Parse out "PASS" lines from the run_all.sh script
- [ ] Block valgrind output if any tests fail

**Documentation**
- [ ] Fill out the rough skeleton of the mod/parser.md contract
- [ ] In spec.md write out how redirects should work

**Misc**
- [ ] Change `malloc()` for `calloc()` wherever it makes sense
- [ ] Replace integer boolean with the actual boolean type
- [ ] Remove all unnecessary identifier prefixes on static types
- [ ] Debug dump tree view helper (Maybe generic?)
- [ ] Start a diagnostics module

**Complete**
- [x] Add init and free functions for `lx_part`
- [x] da_init with size 0 should not allocate any memory
- [x] Fix the potential overflow bug in da_push
- [x] Remove direct child pipeline from ps_job

Good progress day, we actually touched some code this time.

Straightened out the memory contract in the lexer and parser and made them more
consistent. Once I implement the _Generic interface for the dynamic arrays
macrotizing the push + init pattern should be much easier as the caller wont
have to pass in the typed push function just its init function. Also its just
cleaner.

Removed the pipeline from ps_job after realizing theres not really a point in
having it there. I already had a PS_NO_IF enum too which is the perfect use for
the first andor in the list. That change seemed to have some positive effects
on my test structure creation macros too. I was able to remove some nesting
that was making it harder to parse. Also I made helper macros with names
indicating the extra functionality that they have instead of just making the
user specify them as a macro arguments. It seems much nicer to just call
JOB_BG(ANDIF(...)) isntead of JOB_BG(ANDIF(...), BG). Its especially noticable
at scale. If they end up having a lot more options of course it might create a
lot of combinations though, we'll see!

I'm also thinking about writing a generic tree view printer. A bunch of times
I've wanted to print a representation of a data structure like a binary tree
PID/PPID relationship graph, or now with the lexer and parser structures and
reimplementing it every time is pretty sucky. This might be a decently big
project though or it could definitely succomb to scope creep. But the core of
it should be pretty simple. To start I could literally just have it print with
indenting, no fancy box characters showing parent child relationships. A nice
touch would be allowing the caller to specify labels for the root and children
at level N of the tree. Also there could be higher level specifications like
saying that child X is an array, which causes it to automatically print out the
children with an array index tag or something.

Starting to feel the pain of running unity tests raw with no script helpers.
Finally started to feel painful enough that I made a little run_all.sh script.
Very simple but its started to open my eyes on how much cleaner I can get the
output and how much easier it can be to parse. Plus it automates the valgrind
checks which can be easy to forget and annoying to do manually. Testing is looking
like something kind of 2 pass. You run your logical test first, if they pass
then you run valgrind if it passes, golden. If logical tests fail, no need to
continue because at least in this case my clean up functions don't run anyways
cause unity asserts immediately so its just noise. So in the script im going to
parse out valgrind output if the unity tests failed.

For readability of the valgrind and unity output i'm definitely going to parse
out PASS lines from unity and also completely silence valgrinds non error
output. For valgrind its easy just pass -q but unity requires a bit more manual
work.

Valgrind has a cool error marker option that might make highlighting relevant
fields easier for example the line numbers in the function stack and file.
Seems like another sidequest though cause I've never liked shell scripting.

Im wondering if making every structures deafult "safe" state a zeroed out
struct could be a good simplification. Instead of always needing explicit
init functions you could simply zero out the struct on declarations and thats
an explicit default state. For example with the dyn array zeroing it out would
set the data pointer to NULL and the size and cap to 0. Thats basically the
empty array state no need to call the init function unless you need a initial
capacity.

The main drawback would be potential inconsistencies with sometimes initializing
by zeroing out the struct or calling init. If a struct for some reason needed
a init call you could run into issues. For now I'm going to stick with explicit
initialization + free calls no matter, seems simpler.
