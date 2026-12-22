# Direction and roadmap

Where this project is going, why, and what comes next. Read this before starting
new work, and update it when a decision changes. The [guide](guide.md) says how
the library behaves today; this page says what we want it to become.

Last reviewed 2026-12-22, against v0.11.0 plus the rename to schema-cpp.

## What this library is for

One plain C++ declaration gives you a JSON Schema, a strict decoder, errors that
a model can act on, and a callable tool. No macros, no code generation, nothing
to keep in sync.

It is a personal project, built to be used in other personal projects, and a
place to enjoy C++26. Three things follow:

- **C++26 reflection is the point.** Narrow compiler support is accepted. Don't
  trade it away for reach.
- **The best features are ones only reflection can offer**, above all mistakes
  caught at compile time with a message that names the member and the fix.
- **Real use decides what to build.** An idea with no project behind it waits.

## Rules for choosing work

1. **Name the user.** A feature or an optimization starts from a project that hit
   the problem. "A service might need" is not enough.
2. **Schemas and errors before nanoseconds.** A model takes seconds to answer. A
   wrong or badly ordered schema costs far more than 100 ns of decoding.
3. **One implementation of each rule.** Don't add a second decoder, parser or
   constraint check for speed. Every new annotation would need both.
4. **A performance claim needs a guard.** Land the benchmark with the change, and
   a test that fails if the fast path silently stops being used.
5. **Prefer an option to a new name.** Extend an options struct before adding
   another function or overload.
6. **Experiments live on branches** until they meet these rules.

## Next, in order

### 1. Publish properties in declaration order: done

`properties` and `required` list members as they are declared, so a `Verdict`
with `reasoning` before `answer` is published that way round. Models generally
write structured output in schema order. What was decided:

- **Schemas only.** `encode` still sorts keys, and `keys_v` and `fields_v` keep
  that order. The schema writer puts the codec's cached fields back in
  declaration order by their `declared_index`.
- **A variant's tag comes first**, also under `default_tag`, where it is not
  required. The model picks the alternative before filling it in, and a model
  that has passed over an optional key may not go back to it.
- **Nothing else moved.** Keywords, `$defs`, `dependentRequired` and the value of
  a `default` are sorted as before.
- **A host can still lose the order**, by embedding a schema with plain `encode`.
  Step 5 has the decision.

### 2. Close the known test gaps: done

- **Fractional bounds against integer input.** `constraint_tests.cpp` compares
  integers with bounds that fall between two of them, on both sides of zero, and
  with bounds that a `double` would round them onto. Rounding, or getting a
  negative wrong, used to fail no test. `multiple_of` was covered already.
- **Round trip of the reflected codec.** `round_trip_tests.cpp` generates values
  through reflection, so a member added to its models is covered without more
  code. It also damages the documents and checks that each is refused with a
  reason or read as a value that encodes again. It cannot notice a decoder that
  accepts too much, or a rule that `validate` and `decode` both get wrong.
- **The JSON fuzzer runs.** `scripts/fuzz.sh` runs it for as long as you like. CI
  tries a million inputs, the same ones for the same code, so a pull request
  cannot fail for a bug it did not touch. In return CI finds nothing new while the
  core stays the same: run the script for longer after changing `src/json/`.
- **The seeds stay as they are.** Eighteen million inputs found no bug. Those
  worth keeping reach 16% more code than the seeds do, but they are 604 files, and
  the golden fixtures in `tests/fixtures/json/` already reach most of that code.
- **One mismatch turned up**, in how a `float` meets its bound, and is fixed. A `float`
  is checked as the number that `encode` writes for it, its shortest decimal, and a
  bound that is a `float` is published and compared as that number too. So
  `range{.min = 0.1f}` publishes `"minimum":0.1`, and `encode_checked` cannot write a
  value that `decode` refuses. The compiler works the decimal out, at about 35 ms for
  each such bound. A `float` default can now be published as well.

### 3. Strict schemas for model providers: done

`SchemaMode::strict` writes a schema that the strict modes of both Claude and OpenAI
take, by their documents of 2026-12-22. The [guide](guide.md#strict-schemas) lists
what it keeps, says in a description and refuses. **It has not been sent to either
API**, see step 4. What was decided:

- **One form for both.** It takes the narrower rule each time. A second form for
  OpenAI alone would allow recursion and numeric bounds. A second one for Claude
  alone could leave optional members out of `required`, which matters for its models
  up to 5.5: they take 16 `anyOf` parameters in a request, and every `std::optional`
  is one. Add either when a real model needs it.
- **One wording for each rule.** `keyword_rule` words a rule from the keyword and value
  that publish it, for the decoder and for the descriptions alike. So a description
  says "Must be at least 1. Must be at most 50.", not "from 1 to 50". The error for a
  fixed-size array now gives the count for the same reason.
- **The model always supplies a member that has a default**, and the description says
  what the default is. `null` does not stand for the default: it would mean something
  else for an optional member, and `decode` would need a rule of its own.
- **A default argument is refused**, because reflection cannot read its value and so the
  model could not be told of it. That goes for a `std::optional` too: `limit = 10` looks
  the same as `limit = std::nullopt`, and a model that sends `null` never gets the 10.
  The other choice was to require the argument and say nothing. Step 4 confirmed the
  rule.
- **Refused rather than approximated:** maps, `extra`, raw `Json`, recursion, tuples,
  patches, a root that is not an object. An array of key and value objects would
  express a map, but `decode` would then have to read a second shape of the same type.
- **Every object is written where it is used**, because OpenAI allows nothing beside a
  `$ref`, where a member's own description goes. The standard form does the same, so a
  strict schema is no larger for it. If a real model outgrows this, allow a `$ref`
  where a member has no description.
- **A user's `keyword` goes into the description** by name and value. Claude models after
  5.5 return an error for most keywords they do not know.
- **Output schemas stay standard.** The host writes a result.
- **Limits:** only nesting deeper than 10 objects is refused. The others depend on the
  model or on the whole request, and the API reports them.
- **`strict_schema_tests.cpp` checks the promise, not only strings.** It walks schemas for
  a keyword outside the providers' lists, and writes documents from the schemas to see
  that `decode` refuses one only for a rule its schema states.

Property order: every member is `required`, so OpenAI and the structured outputs of
recent Claude models keep the declared order, by the same documents. The members of a
strict tool input may come from Claude in any order.

### 4. Build something real on it: done

[`apps/docs-server`](../apps/docs-server/README.md) is an MCP server over stdio that
lets a model search and read a folder of Markdown files. It is a project of its own
that uses only the public headers, and the official Python client has run against it in
MCP 2025-11-25 and 2026-07-28. What was decided:

- **Scalars are not wrapped, by the library or by the host.** MCP 2026-07-28 takes any
  JSON value as a structured result. For 2025-11-25, which wants an object, the server
  leaves the output schema out and sends the value as JSON text, which is what the model
  reads. A host could not wrap safely anyway: a recursive schema refers to itself as
  `"$ref":"#"`, and in a wrapper that is the wrong object.
- **A string result goes out as text alone.** As structured content too, the model could
  get it twice, the second time with every line end escaped.
- **Refusing default arguments in strict mode is the right rule.** Every first draft of a
  tool had one and was refused, and the form that the message asks for, a struct with
  initializers, was better in the standard schema too. See the first item below.
- **CI builds the server and runs its tests** in the `package` job, as a second consumer.
  The run with the official client stays a script to start by hand, because it needs a
  network and nearly 30 packages. Run it before and after step 5.
- **It is not an agent loop, so no strict schema has been sent to a provider yet.** The
  first project that uses strict mode should begin with that: one tool and one structured
  output with everything a strict schema may contain, such as a `pattern`, each `format`,
  a `title`, an `anyOf` and an empty argument object.

The server has 376 lines of protocol, 285 of tools and 274 that read Markdown, without
comments and blank lines. Its `tools/list` is 3.9 KB. A first build takes 10 seconds on
four cores.

**What got in the way**, the most useful to fix first. Those marked (5) change the
public API or a published schema, so they belong in step 5.

1. **Default arguments make a schema that nobody would write.** (5)
   `read(document, section = "", from_line = 1, max_lines = 200)` publishes no default,
   and `dependentRequired` tells a model that wants 20 lines to supply a section and a
   first line as well. It compiles without a word, and only reading the schema showed
   it. Consider refusing a second default argument in every mode, with the message that
   strict mode has.
2. **No spelling keeps the order of an embedded `Json` and drops its whitespace.** (5)
   Every message goes through `encode_verbatim`, because plain `encode` would sort the
   schemas. That also copies line ends, and in a protocol with one message a line, a tool
   that returns indented `Json` breaks the connection. The server runs `compact_json`
   over each finished message.
3. **An absent `title` is an empty string, and an absent output schema is an optional.**
   (5) So a host converts the first one. The obvious conditional expression, assigned to
   an optional `string_view`, compiled without a warning and published ten NUL bytes. Make
   `BoundTool::title` an optional.
4. **An output schema does not promise a member that has an initializer.** (5) `encode`
   writes it, but the schema leaves it out of `required` and gives it a default, while
   GCC's `-Wmissing-field-initializers` pushes the same struct towards initializers. An
   output schema could require every member that is always written.
5. **After a call, the host works out again what the library knew.** (5) It looks the tool
   up a second time to see its output schema, parses that schema to learn whether the
   result is an object or a string, and decodes the string that was just encoded. A
   result that says what kind of value it is would replace all three.
6. **Exceptions pass through `invoke`.** (5) The guide, the example and now the server
   have the same `try` block. Consider catching by default, with a stage of its own and
   an empty `model_message`.
7. **"May be left out, but not null" cannot be said.** A `std::optional` always takes
   null. So `"id":null` looks like a JSON-RPC notification until the host searches the
   message for the key, and each optional argument publishes an `anyOf` with a null that
   no caller needs.
8. **`invoke` takes no `JsonObject`.** (5) That is the natural type for the `arguments` of
   a request. The server passes its `.text`.
9. **The rule for failures is longer than it needs to be.** The guide names four stages to
   check before a `model_message` goes out. Sending it whenever it is not empty was enough,
   and only `unknown_tool` needed a branch, to become a protocol error.
10. **A wrong enumerator is explained in C++ words:** "is not a declared enumerator; must
    be one of: words, phrase". The second half is enough for a model.
11. **"If left out" is wrong in strict mode**, where the model has to send null. One
    description serves both forms if it says "Null for all documents". The guide should
    say so.
12. **`clang-format` tears annotations from what they annotate**, so the headers with the
    tools and the messages switch it off. The guide could warn of it.

### 5. Shrink the public API before 1.0

The items marked (5) above belong here as well. The server of step 4 is the test for
each change: its host code should get shorter, and its client script should still pass.

- **Encoding.** Seven names (`encode`, `encode_pretty`, `encode_verbatim`,
  `encode_checked`, `encode_verbatim_checked`, `encode_into`,
  `encode_verbatim_into`) could be `encode` and `encode_into` with
  `EncodeOptions`. The server used `encode_verbatim` and none of the others.
- **Embedded `Json`.** By default `encode` sorts the keys of a `Json` it embeds.
  A host that puts a tool's `input_schema` in a struct and calls `encode` gets
  valid JSON with the properties back in alphabetical order, and nothing says so.
  The guide warns about it and `declaration_order_tests.cpp` pins it. Decide
  whether verbatim should be the default. The cost is that equal values with
  differently spelled `Json` would no longer encode to equal bytes. Whatever the
  default, `encode_pretty` needs `EncodeOptions`: today it cannot keep the order. The
  server found a third form that a host wants: the order kept, the whitespace gone.
- **Checked output.** `encode` does not check constraints unless asked. Decide
  whether that is the right default for a library about strictness.
- **Tools.** `ToolSet::invoke` has six overloads. See whether fewer will do. The
  server used one, with the name and the arguments as text.
- **Names.** The project is `schema-cpp`; the namespace, headers and original
  targets are `schemacpp`. Decide before 1.0 how long both spellings of the
  package and targets stay.

## Along the way

Cleanup worth doing when nearby work touches it, not as a project of its own:

- **Compile time is the performance number that matters.** A file with one small
  model takes 4 to 5 seconds at `-O2`, and including the header alone took 2.5
  seconds on the reverted `main`. Measure before and after any change to the
  reflection code.
- Split `tests/codec/codec_tests.cpp` (3,669 lines) by feature. Its longer version
  on the reverted `main` took 87 seconds and 1.9 GB to compile.
- Split the guide into a short tutorial and a reference. It is one 2,800-line
  page.
- `clang-tidy` reports nothing in a header. `HeaderFilterRegex` wants a slash before
  `include/` or `src/`, and `scripts/lint.sh` passes relative paths. With absolute ones,
  one source file alone brings up 11 findings.
- Prefer tests through the public API to tests that reach into `detail::`.

## What to protect

- Compile-time diagnostics that name the member and suggest the fix.
- Every decoding problem reported in one pass, with paths, and with a message
  that is safe to show a model kept apart from the host's.
- The boundary between the C++23 JSON core and the reflected layer.
- What let the server declare its messages as plain structs: `flatten` in a class
  template, members that are references or views, results without any annotation, and
  schemas that can be passed on as they are.
- Tests that catch real bugs. In a trial with 34 bugs seeded into the reverted
  `main`, its suite caught 29. Of the five it missed, only two were seen to change
  a result: the fractional bound, which step 2 covered, and one in code that is
  now gone.

## Decisions

### 2026-12-21: return to v0.11.0

Four performance pull requests (#213 to #216) were merged within an hour of each
other after v0.11.0, and reverted before any release.

| | v0.11.0 | Reverted `main` |
|---|---|---|
| Library lines | 15,545 | 21,935 |
| `detail/decode.hpp` lines | 1,177 | 3,133 |
| `ToolSet` call with small arguments | 145 ns | 144 ns |
| Decode a 49-byte object | 235 ns | 47 to 68 ns |
| Decode a 34 KB page | 172 µs | 66 to 98 µs |
| Encode the same page | 162 µs | 93 µs |

Why:

- The largest part was a second, streaming decoder. It gave correct results, but
  tool calls never used it, and a struct holding a `std::map` or `std::set`
  silently fell back to the old path with no test to notice.
- None of the issues reviewed named a project that needed the speed.
- Both versions gave the same values, errors, paths and locations on 120,000
  mutated inputs, so the revert lost no known fix.

If a real project ever needs faster decoding, start from the `perf/*` branches.
Git treats them as merged, so cherry-pick from them or revert the revert. To
come back, the streaming decoder must serve tool calls, cover maps and sets, share
its constraint checks with the main decoder, and have a test for which types take
the fast path.

These small additions went with it. Bring one back when something needs it:

- `patch_diagnostic` (`c897c00`) and the lighter `bound_tool.hpp` (`0cbfd6b`).
  Together they applied cleanly to v0.11.0 and passed a debug build's tests.
- `ToolSet::size`, `empty` and `contains`; `decode` from a `JsonRef`; `==` on
  `Error`; and `to_string` for the public enums.
