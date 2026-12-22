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
API.** Step 4 should start there. What was decided:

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
  the same as `limit = std::nullopt`, and a model that sends `null` never gets the 10. Tools
  written for the standard form often have one, so watch in step 4 whether this gets
  in the way. The other choice is to require the argument and say nothing.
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

### 4. Build something real on it

Write a small MCP server over stdio, or an agent loop against a live API, as its
own project. The current example has no network and no model, so it cannot show
where a real host gets stuck. Keep notes on every rough edge. Those notes become
the backlog.

One edge is already known. MCP 2025-11-25 allows only an object at the root of
`outputSchema`, and a tool that returns `int` or `std::string` publishes a scalar
schema. [SEP-2106](https://modelcontextprotocol.io/seps/2106) lifts the
restriction in later versions. Decide whether to wrap scalars once the server
exists.

If it is an agent loop, first send each provider a strict tool and a structured
output that use everything a strict schema may contain: a `pattern`, each `format`, a
`title`, an `anyOf`, an empty argument object. Step 3 rests on their documents alone.

### 5. Shrink the public API before 1.0

- **Encoding.** Seven names (`encode`, `encode_pretty`, `encode_verbatim`,
  `encode_checked`, `encode_verbatim_checked`, `encode_into`,
  `encode_verbatim_into`) could be `encode` and `encode_into` with
  `EncodeOptions`.
- **Embedded `Json`.** By default `encode` sorts the keys of a `Json` it embeds.
  A host that puts a tool's `input_schema` in a struct and calls `encode` gets
  valid JSON with the properties back in alphabetical order, and nothing says so.
  The guide warns about it and `declaration_order_tests.cpp` pins it. Decide
  whether verbatim should be the default. The cost is that equal values with
  differently spelled `Json` would no longer encode to equal bytes. Whatever the
  default, `encode_pretty` needs `EncodeOptions`: today it cannot keep the order.
- **Checked output.** `encode` does not check constraints unless asked. Decide
  whether that is the right default for a library about strictness.
- **Tools.** `ToolSet::invoke` has six overloads. See whether fewer will do.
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
- Split the guide into a short tutorial and a reference. It is one 2,600-line
  page.
- Prefer tests through the public API to tests that reach into `detail::`.

## What to protect

- Compile-time diagnostics that name the member and suggest the fix.
- Every decoding problem reported in one pass, with paths, and with a message
  that is safe to show a model kept apart from the host's.
- The boundary between the C++23 JSON core and the reflected layer.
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
