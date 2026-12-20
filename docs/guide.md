# Scrydantic guide

Include `<scrydantic/scrydantic.hpp>` for all public APIs in the `scrydantic`
namespace. The examples below use qualified names. For specific headers,
compiled examples and upgrades from 0.8.1, see
[Compatibility and migration](compatibility.md).

- [Models](#models)
- [Adapting a domain type](#adapting-a-domain-type)
- [Annotations](#annotations)
- [Schemas](#schemas)
- [Encoding](#encoding)
- [Decoding and errors](#decoding-and-errors)
- [Constraints and validators](#constraints-and-validators)
- [Partial updates](#partial-updates)
- [Tools](#tools)
- [Working with raw JSON](#working-with-raw-json)
- [Field visitation and metadata](#field-visitation-and-metadata)
- [Compile-time errors](#compile-time-errors)
- [For library authors](#for-library-authors)

## Models

A model is a plain aggregate: a struct with public, named members and no
constructors of its own. Its members can be any of these types:

| C++ type | JSON |
|---|---|
| `bool` | `true` or `false` |
| integers, such as `int` or `std::uint64_t` | an integer within the type's range |
| `float`, `double` | a finite number |
| `std::string` | a string |
| `scrydantic::literal<Value>` | a fixed string, integer or boolean |
| a scoped `enum class` | the enumerator's name, as a string: its identifier, or the `name` annotation it carries |
| `std::optional<T>` | `T` or `null` |
| `std::vector<T>` (not `vector<bool>`) | an array |
| `std::inplace_vector<T, N>` | an array of zero to `N` elements, including for `bool` |
| `std::array<T, N>` | an array of exactly `N` elements |
| `std::set<T>`, `std::unordered_set<T>` | an array of distinct elements, sorted on output |
| `std::tuple<Ts...>`, `std::pair<A, B>` | an array with one element of the declared type at each position |
| `std::map<std::string, T>`, `std::unordered_map<std::string, T>`, `std::flat_map<std::string, T>` | an object with any keys, each value a `T` |
| `std::indirect<T>` | whatever `T` is |
| a [class with an adapter](#adapting-a-domain-type) | the adapter's wire type |
| another aggregate | an object |
| `std::variant<A, B, ...>` | the alternative that the value's JSON kind selects; aggregates with a `tag` are objects that also carry the tag, under `"type"` or the key a `tag_key` names |
| `std::monostate`, as a variant alternative | `null` |
| `scrydantic::Json` | any JSON value, held as its source text |

`std::int8_t` and `std::uint8_t` are character types in C++, so they are
rejected. Use `std::int16_t`. `char` and the other character types are rejected
too. Encoding also accepts `std::string_view`, `std::span<T>`,
`std::span<const T>`, and reference members. These borrow data for the
duration of the call. They have no schema and decoding cannot fill them.
A span of either fixed or dynamic extent encodes as an array without copying
its elements into an owning container.

A decoded `Json` member holds the value's source text as written in the input,
without surrounding whitespace. Key order, internal whitespace, duplicate keys,
string escapes, and full number spellings all survive decoding:

```cpp
struct Message { scrydantic::Json payload; };

auto message = scrydantic::decode<Message>(
    R"({"payload": {"id":123456789012345678901234,"b":1,"a":2.50} })");
message->payload.text; // {"id":123456789012345678901234,"b":1,"a":2.50}
```

Pass the decoded value to `encode_verbatim` to keep that payload byte for byte,
or to `encode` (or `JsonView::to_json`) when you want Scrydantic's canonical
form instead.

**Which members are required.** A member without a default member initializer
must be present in the input. A member with one, even `{}`, is optional, and
keeps its default when it is absent:

```cpp
enum class Unit { celsius, fahrenheit };

struct Reading {
  double degrees;                   // required
  Unit unit{Unit::celsius};         // optional: absent means celsius
  std::optional<std::string> label; // required, but may be null
};
```

To make an optional member also optional on input, see `skip_null` below.

**Literal values.** Use `literal<Value>` for a fixed protocol field. A literal
has no mutable state. Its static `value` is the integer, boolean or UTF-8
string (as a `std::string_view`) that it writes. The same type works at the
root, in a patch or as a tool input field or result.

```cpp
struct Envelope {
  scrydantic::literal<"2.0"> jsonrpc;
  scrydantic::literal<2> revision{};
  scrydantic::literal<true> enabled{};
};

auto request = scrydantic::decode<Envelope>(R"({"jsonrpc":"2.0"})");
scrydantic::encode(*request)->text;
// {"enabled":true,"jsonrpc":"2.0","revision":2}
```

`jsonrpc` is required and its schema is `{"const":"2.0","type":"string"}`.
The initializers allow `revision` and `enabled` to be absent. If present, each
value must match its constant. For example, `"1.0"` for `jsonrpc` produces
`$.jsonrpc must equal "2.0"`. A value of another JSON type is a `wrong_type`
issue. Any other value of the right type, however large, is a
`violated_constraint` issue. A variant counts a literal as its JSON kind. In
`std::variant<literal<2>, double>`, only `2` selects the literal. Any other
number decodes as the `double`, as the schema's `anyOf` allows.

**Distinct elements and fixed positions.** A set emits `"uniqueItems":true`.
Decoding inserts elements in input order. A repeated value, as determined
by the set's comparison or equality function, produces an issue at the index
of the repeat. This also applies after coercion. Use `items` to bound the count.

The usual C++ key requirements apply. Supply a strict weak ordering for
`std::set`, or a hash and matching equality for `std::unordered_set`. This
includes adapted types, since the container compares the C++ values.

```cpp
auto ids = scrydantic::decode<std::unordered_set<int>>("[10,2,3]");
scrydantic::encode(*ids)->text; // [2,3,10]
auto repeated = scrydantic::decode<std::set<int>>("[1,2,1]");
repeated.error().message; // $[2] duplicates an earlier item

using Label = std::pair<int, std::string>;
auto label = scrydantic::decode<Label>(R"([1,"one"])");
```

Encoding sorts numbers and booleans by value and strings by their bytes.
Other set elements are sorted by their encoded JSON bytes, so even an
aggregate without `operator<` has a stable output order. Custom comparison
and hash functions do not change that order. If distinct C++ elements would
emit identical JSON bytes, encoding reports the duplicate at its sorted
index. A set of floating-point numbers compares by value instead, as
`uniqueItems` does, so `-0` and `0` are duplicates when decoding and encoding
even if the set's comparison tells them apart. This check uses the actual output bytes, including any spelling
preserved by `encode_verbatim`. When validating a set built in C++, issue
indices follow the container's iteration order.

A pair or tuple requires exactly one element per position. Its schema uses
JSON Schema 2020-12 `prefixItems`, sets both `minItems` and `maxItems` to the
length, and sets `items` to `false`. The empty tuple accepts only `[]` and
omits `prefixItems`. A wrong length is an error on the array itself. An
invalid element of `Label` has a path such as `$[1]`.

**Maps.** Use a map when the input supplies the keys.

```cpp
struct Scores { std::map<std::string, int> by_player; };

scrydantic::encode(Scores{{{"zed", 1}, {"amy", 2}}})->text;
// {"by_player":{"amy":2,"zed":1}}

scrydantic::decode<Scores>(R"({"by_player":{"amy":"two","a b":1.5}})")
    .error().message;
// $.by_player["a b"] must be an integer
// $.by_player.amy must be an integer
```

The key type must be `std::string`. The mapped type can be any type from the
table. For boolean flags use `std::map<std::string, bool>` or specify
`std::deque<bool>` as the fifth template argument of `std::flat_map`. Its
usual `std::vector<bool>` storage cannot supply the references its iterators
require. A custom comparator, hash, or allocator is fine. Encoding writes the
keys in sorted order whatever order the map keeps them in, so an
`unordered_map` is sorted each time it is written. If the input repeats a key,
the last one wins. `std::multimap` is rejected. For a size bound on a map,
use `properties`. The `items` annotation applies to arrays.

```cpp
struct Metadata {
  [[= scrydantic::properties{.min = 1, .max = 8}]]
  std::flat_map<std::string, std::string> labels;
};
```

This emits `"minProperties":1` and `"maxProperties":8`. Decoding checks the
maximum against the parsed object's distinct keys before allocating map
storage or decoding entries. Both `decode` and `validate` check the final
entry count. A `std::flat_map` default can appear in the schema when the
compiler can build it at compile time, including with a custom comparator.

**Recursion.** A model can contain itself through `std::vector<T>`, a map, or
`std::optional<std::indirect<T>>`:

```cpp
struct Comment {
  std::string text;
  std::vector<Comment> replies;
};
```

A type whose default value would be infinite, such as one that holds a plain
`std::indirect` of itself, does not compile.

## Adapting a domain type

Specialize `scrydantic::adapter<T>` for a non-aggregate class with its own
construction rules. The [catalog example](../examples/catalog_id.cpp)
uses a product ID whose constructor is private. Its JSON representation is
a string with a length constraint. A transparent wrapper gives the type
its schema and checks.

```cpp
struct [[= scrydantic::transparent]] ProductCode {
  [[= scrydantic::length{.min = 5, .max = 16}]] std::string text;
};

template <> struct scrydantic::adapter<ProductId> {
  using wire_type = ProductCode;

  static scrydantic::Result<ProductId> from_wire(ProductCode code) {
    auto id = ProductId::parse(std::move(code.text));
    if (!id) {
      return scrydantic::fail("must start with sku-");
    }
    return std::move(*id);
  }

  static scrydantic::Result<ProductCode> to_wire(const ProductId& id) {
    if (id.text().empty()) {
      return scrydantic::fail("must identify a product", "empty product ID");
    }
    return ProductCode{id.text()};
  }
};

static_assert(scrydantic::schema_v<ProductId> == scrydantic::schema_v<ProductCode>);
```

Define the specialization in a shared header after the types are complete,
before querying any concept, schema or operation that uses the type. All
translation units must see the same definition. The wire type must be a
complete, unqualified `SupportedValue`. The two functions must return the
exact `Result` types above. An adapter cannot replace a built-in type,
aggregate, enumeration or transparent wrapper. Cyclic adapter definitions
are rejected.

- Decoding first decodes the wire type with the current options, path and
  constraints. Then `from_wire` receives the value. Return an owning object
  that remains usable after the wire value is destroyed. A refused conversion
  gives a `failed_check` issue at the current path.
- Encoding calls `to_wire` and writes its value with the selected spelling.
  For example, a `Json` representation preserves its source in
  `encode_verbatim`. A failed conversion stops writing with a host error.
- `validate` converts to the wire type and checks its constraints and
  validators. Use `encode_checked` for that check before writing. As with
  bound tool results, checking and writing can each call `to_wire`, so keep
  that conversion deterministic and free of side effects. Errors in tool
  results stay private to the host.

Put representation constraints on the wire type. A member `check` on the
domain value can enforce an application rule after conversion. Scrydantic
does not call converters to generate schema defaults. An initializer still
applies on omission, and `validate_defaults` can check it at runtime.

A decoded domain type must support move construction and assignment. It
can lack a default constructor at the root and in containers such as
`std::vector` and `std::optional`. The containing aggregate still needs
a usable default constructor. Give a member an initializer, or use an
optional when null is meaningful. For a tool parameter that lacks a default
constructor, use such an argument struct or give the parameter a default
argument. Use the same adapted type for results, mapped values and patch
replacements. An omitted patch field leaves the old ID alone, and a null
replacement clears an optional ID. If the representation already uses
`std::optional` or a variant with `std::monostate`, another optional around
the domain value would make JSON null ambiguous and is rejected.

Since `to_wire` and `from_wire` can refuse a value, an adapted field makes its
model checked, like a constraint does. `apply_patch` then checks a copy of the
model before committing it, so the model must be copy-constructible, and each
patch converts its adapted fields again. A move-only domain type can still be
decoded and patch-decoded. Applying the patch to it fails to compile with a
diagnostic.

## Annotations

Annotations are C++26 attributes of the form `[[= value]]`. A member or a
function takes them before its declaration. A class takes them between `struct`
and its name: `struct [[= scrydantic::skip_null]] Profile { ... };`.
Annotation text used in schemas and tool descriptions must be valid UTF-8.

| Annotation | Goes on | What it does |
|---|---|---|
| `description{"..."}` | member, class, enum | Sets `description` in the schema. A member's own description replaces its type's where the two would share a schema. See [Schemas](#schemas). |
| `title{"..."}` | member, class, enum, enumerator | Sets `title` on the member's, class's, or enum's schema, or labels an enumerator in a titled enum's `oneOf` / `items.anyOf` schema. It is written to the schema only. |
| `format{"..."}` | member, class, enum | Sets `format` (e.g. `"date-time"`, `"email"`, `"uri"`) in the schema. Written to the schema only. |
| `deprecated` | member, class, enum | Marks the schema `"deprecated":true`. Written to the schema only. |
| `keyword{"key", "json"}`, `keyword_string{"key", "text"}` | member, class, enum | Adds a keyword of your choosing, such as `examples`, to the schema. It is written to the schema only. Decoding does not check it. |
| `name{"..."}` | member, enumerator, tool | Replaces the member's JSON key, the enumerator's JSON string, or the tool's name. |
| `alias{"..."}` | member | Accepts a legacy spelling on input. Repeat to accept several names for one field. |
| `rename_all{rule}` | class, enum | Derives the JSON key of every member, or the JSON string of every enumerator, from its identifier, by `camel_case`, `pascal_case`, `kebab_case`, or `screaming_snake_case`. A `name` still wins. |
| `tag{"..."}` | class | The class's tag when it is a variant alternative: the value its object carries under `"type"`. |
| `tag_key{"..."}` | class with a `tag` | Names the key that the tag is carried under, in place of `"type"`. |
| `default_tag` | class with a `tag` | Makes the class the alternative that an object without the tag is read as. |
| `skip` | defaulted data member | Keeps internal state out of the JSON contract. |
| `skip_null` | class, optional member | Leaves out an empty optional instead of writing `null`, and lets the input leave it out. On a class, it applies to every optional member. |
| `emit_null` | optional member | Writes `null` again for one member of a `skip_null` class. |
| `extra` | string-keyed map member | Collects unknown properties and emits them at the same object level. |
| `ignore_unknown` | class | Decoding ignores members the class does not declare, instead of rejecting them. |
| `default_on_error` | class, optional-on-input member | Decoding keeps the member's default (or disengaged for a `skip_null` `std::optional`) when decoding its value fails, without reporting an issue. On a class, it applies to every member that is optional on input; required members stay strict. |
| `flatten` | aggregate member | Makes the member's fields fields of the enclosing object. The member has no key of its own. |
| `transparent` | single-member class | Serializes, decodes, validates, and generates schemas for a single-member struct as its sole member directly, with no enclosing JSON object. |
| `tool{"..."}` | function | Makes the function a tool, with this description. |
| `range`, `multiple_of`, `length`, `items`, `properties`, `pattern` | member | Constraints. See [Constraints and validators](#constraints-and-validators). |
| `normalize<&fn>` | member, class, tool parameter | Transforms a supplied value during decoding, before its checks. |
| `check<&fn>` | member, class | Runs a validator after decoding, and in `validate`. |
| `validator` | member function | Marks a public `const` (or `static` / `this const Class&`) member function as a class validator, with no forward declaration needed. |

Where the table says member, a parameter of a tool counts too, when the
parameter becomes a member of the tool's argument object. See
[Tools](#tools).

`description_of<text>()` builds a description from a namespace-scope
`constexpr std::string_view`, for text you keep in one place.

```cpp
struct [[= scrydantic::skip_null]] Profile {
  [[= scrydantic::name{"display_name"}]] std::string name;
  std::optional<std::string> email;                        // omitted when empty
  [[= scrydantic::emit_null]] std::optional<std::string> phone; // null when empty
};

scrydantic::encode(Profile{.name = "Ada"})->text;
// {"display_name":"Ada","phone":null}
```

**Internal state.** Use `skip` for a cache, resource handle or other local
state. Its type need not support JSON. Give the member an initializer and
keep other Scrydantic annotations off that member.

```cpp
struct Session {
  std::string user;
  [[= scrydantic::skip]] std::chrono::steady_clock::time_point last_seen{};
};
```

Decoding keeps the initializer. The member has no JSON key, schema entry,
field descriptor or generated patch member. Both `diff` and `apply_patch`
leave it alone. A matching key in the input follows the model's policy for
unknown keys. Class validators still receive the entire object. Decoding still
constructs the member, so a skipped `std::indirect` of its own class is the
same compile-time error as an unskipped one. Use a `std::optional` around it.

**Extension properties.** Use `extra` to keep properties that a newer
producer added. The map holds exactly the unknown keys in the input, replacing
any initializer. Editing a known field preserves them.

```cpp
struct Record {
  int id;
  [[= scrydantic::extra]] std::map<std::string, scrydantic::Json> extensions;
};

auto record = scrydantic::decode<Record>(R"({"z":[ 1 ],"id":5,"a":true})").value();
record.id = 6;
scrydantic::encode(record)->text;
// {"a":true,"id":6,"z":[1]}
scrydantic::encode_verbatim(record)->text;
// {"a":true,"id":6,"z":[ 1 ]}
```

Use `std::map<std::string, T>`, `std::flat_map<std::string, T>` or
`std::unordered_map<std::string, T>`.
The schema uses the schema of `T` for `additionalProperties`. If the declared
fields have input aliases, `propertyNames` excludes them, as a closed object
would, since an alias names a field rather than an extension. With
`scrydantic::Json` that allows any JSON value, and `encode_verbatim` keeps the
original spelling of each captured value. With a typed model, decoding and
`validate` report its errors at the extension key, such as `$.quota.limit`.
Decoding fails if the map treats two distinct property names as equal.

An object can have one `extra` map across all flattened members. Keep other
Scrydantic annotations off the map and omit `ignore_unknown` on the object.
Encoding combines the declared and dynamic keys in sorted order. A dynamic key
that matches a declared name, input alias or active variant tag fails encoding,
even if `skip_null` would omit that field. Field visitors and descriptors
cover the declared keys. Visit the map directly for extensions.

**Naming rules.** Where the JSON spells its keys in another convention than
the C++ does, `rename_all` on the class derives every key from the member's
identifier, and only the exceptions need a `name`:

```cpp
struct [[= scrydantic::rename_all{scrydantic::camel_case}]] Tool {
  std::string name;
  scrydantic::Json input_schema;                          // "inputSchema"
  std::optional<bool> read_only_hint;                     // "readOnlyHint"
  [[= scrydantic::name{"_meta"}]] scrydantic::Json meta;  // a name still wins
};

Tool tool{
    .name = "search", .input_schema = {"{}"}, .read_only_hint = true, .meta = {"{}"}};
scrydantic::encode(tool)->text;
// {"_meta":{},"inputSchema":{},"name":"search","readOnlyHint":true}
scrydantic::decode<Tool>(
    R"({"_meta":{},"input_schema":{},"name":"search","readOnlyHint":true})")
    .error().model_message;
// $ contains unknown member "input_schema"
// $.inputSchema is a required member
```

The derived key is the member's canonical key in the schema, encoded JSON and
`keys_v`. On a scoped enum the same annotation derives the enumerators' strings.

```cpp
enum class [[= scrydantic::rename_all{scrydantic::screaming_snake_case}]] Level {
  low_water,
  high_water,
  off,
};

scrydantic::schema_v<Level>;
// {"enum":["LOW_WATER","HIGH_WATER","OFF"],"type":"string"}
```

A rule reads an identifier as words separated by underscores:

| Rule | `read_only_hint` | `default_` | `http2_enabled` |
|---|---|---|---|
| `camel_case` | `readOnlyHint` | `default` | `http2Enabled` |
| `pascal_case` | `ReadOnlyHint` | `Default` | `Http2Enabled` |
| `kebab_case` | `read-only-hint` | `default` | `http2-enabled` |
| `screaming_snake_case` | `READ_ONLY_HINT` | `DEFAULT` | `HTTP2_ENABLED` |

Trailing underscores are dropped, so a member named around a keyword gets the
keyword as its key. Leading underscores are kept (`_meta` stays `_meta` under
`camel_case`), and several underscores between two words separate them once. A
capital letter starts no word: `camel_case` and `pascal_case` set each word's
first letter and keep the rest as written, so under `camel_case` `userID` stays
`userID` and `HTTPServer` becomes `hTTPServer`, while `kebab_case` and
`screaming_snake_case` set every letter. Where that is not the key you want,
give the member a `name`.

The rule covers what the class or enum itself declares. A member's type states
its own rule or has none, so a class has the same JSON wherever it is used, and
a field that comes from a flattened member follows the class that declares it.
The keys of a map, a variant alternative's `tag` and `tag_key`, and the
arguments that a tool's parameter list names are never renamed. Two members
that end with the same key do not compile, with or without a rule, and neither
do two rules on one class or enum, or a rule on a member, an enumerator, or a
tool function.

**Legacy input names.** Add one `alias` per old spelling. The names are
literal, even on a class with `rename_all`.

```cpp
struct User {
  [[= scrydantic::alias{"userName"}, = scrydantic::alias{"login"}]]
  std::string username;
};

auto user = scrydantic::decode<User>(R"({"userName":"Ada"})");
scrydantic::encode(*user)->text; // {"username":"Ada"}
```

A patch or tool argument accepts the same spellings. A tool parameter that
becomes a field may carry its own aliases. Schemas advertise the canonical
name, so new callers send it. Field metadata, visits and output also use just
that name. Missing fields use the canonical name in diagnostics. For input
errors and recovery reports the path identifies the spelling that was read.
Rechecking a typed object after a normalizer uses canonical names, since
the function can change fields that did not appear in the input.

Supplying two distinct names for the same field is an error even if the
values agree or the field has `default_on_error`. The decoder reports
`IssueKind::conflicting_member` at the second spelling in sorted key order,
independent of the original input order. Repeating the same spelling follows
the usual duplicate key policy. Aliases must be unique across the expanded
object, including flattened fields and any variant tag key.

**Enumerators.** An enumerator is written as its identifier, or as its enum's
`rename_all` spells that, unless it carries a `name`, which gives an enum a
value that is not a C++ identifier: a keyword, a value with punctuation, or one
in another case convention. The annotation goes after the enumerator's
identifier:

```cpp
enum class Visibility {
  public_ [[= scrydantic::name{"public"}]],
  private_ [[= scrydantic::name{"private"}]],
  internal,
};
struct Post { Visibility visibility; };

scrydantic::schema_v<Visibility>;
// {"enum":["public","private","internal"],"type":"string"}
scrydantic::encode(Post{Visibility::public_})->text;
// {"visibility":"public"}
scrydantic::decode<Post>(R"({"visibility":"public_"})").error().model_message;
// $.visibility is not a declared enumerator; must be one of: public, private, internal
```

An enum with one enumerator is a constant:
`enum class Version { v2 [[= scrydantic::name{"2.0"}]] };` has the schema
`{"enum":["2.0"],"type":"string"}`, and a member of that type decodes from
`"2.0"` and nothing else.

An enumerator can also carry a `title{"..."}` to give its value a display label
in generated schemas. When at least one enumerator of an enum has a `title`,
the schema replaces `"enum"` with `"oneOf"` of `{"const":"...","title":"..."}`
entries (or `{"const":"..."}` for an untitled enumerator) for a single value,
and uses `"anyOf"` in place of `"oneOf"` directly under a sequence's `"items"`
(a vector, fixed array, or set), keeping `"type":"string"` in both:

```cpp
enum class Option : std::uint8_t {
  value1 [[= scrydantic::title{"First option"}]],
  value2 [[= scrydantic::title{"Second option"}]],
};

struct Choice {
  Option one;
  std::vector<Option> many;
};

scrydantic::schema_v<Choice>;
// {"additionalProperties":false,
//  "properties":{
//    "many":{"items":{"anyOf":[{"const":"value1","title":"First option"},
//                              {"const":"value2","title":"Second option"}],
//                     "type":"string"},"type":"array"},
//    "one":{"oneOf":[{"const":"value1","title":"First option"},
//                    {"const":"value2","title":"Second option"}],
//           "type":"string"}},
//  "required":["many","one"],"type":"object"}
```

These are the titled single-select and multi-select enum schemas of MCP
elicitation forms, with a `"type":"string"` under `"items"` that MCP's
multi-select shape leaves out and JSON Schema allows. MCP also requires a
`title` on every entry, so for an MCP form give every enumerator a title: an
untitled one's `{"const":"..."}` entry is valid JSON Schema but not a valid MCP
entry.

The `"const"` string is the enumerator's JSON name (`name` or `rename_all`
still apply), and encoding, decoding, defaults, `enumerators_v`,
`enumerator_name`, and `enumerator_named` are unchanged. Two enumerators of one
enum cannot end with the same name, an enumerator may have at most one `name`
and at most one `title`, and `name` and `title` are the only Scrydantic
annotations an enumerator takes; any other mistake is a compile-time error. The
enum itself takes `rename_all` and the annotations that describe its schema
(`description`, `title`, `format`, `deprecated`, `keyword`, `keyword_string`).
Any other Scrydantic annotation on an enum, such as `transparent` or `tag`, is
a compile-time error too.

**Variants.** A `std::variant` is one of several types, and the JSON value
itself says which. It can say so in two ways, and one variant may use both.

The first is the value's JSON kind. A variant holds at most one alternative of
each kind, and a value is the alternative of its own kind:

| JSON kind | Alternative |
|---|---|
| null | `std::monostate` |
| boolean | `bool` |
| integer | an integer type |
| number | `float` or `double` |
| string | `std::string` or a scoped enum |
| array | `std::vector`, `std::inplace_vector`, `std::array`, `std::set`, `std::unordered_set`, `std::pair`, or `std::tuple` |
| object | an aggregate or a map |

```cpp
struct Item { std::string name; };

struct Request {
  std::variant<std::int64_t, std::string> id;    // 7 or "abc"
  std::variant<Item, std::vector<Item>> items;   // one item or a list of them
};

scrydantic::encode(Request{.id = "abc", .items = Item{.name = "pen"}})->text;
// {"id":"abc","items":{"name":"pen"}}

scrydantic::schema_v<Request>
// {"additionalProperties":false,
//  "properties":{
//    "id":{"anyOf":[{"type":"integer"},{"type":"string"}]},
//    "items":{"anyOf":[{...Item...},{"items":{...Item...},"type":"array"}]}},
//  "required":["id","items"],"type":"object"}
```

An alternative is written exactly as its type is anywhere else, and the schema
is the `anyOf` of the alternatives' schemas, in their order. Decoding reads a
value as the one alternative its kind selects, so an issue inside it has that
alternative's path and reason. A value of a kind that no alternative has is one
`wrong_type` issue that lists the kinds: `$.id must be an integer or a string`.

An integer type and a floating-point type may be alternatives together. A JSON
integer that fits the integer type is the integer, and any other number is the
floating-point one: for `std::variant<std::int32_t, double>`, `1` is the
`int32_t`, and `1.5`, `1e2`, and `3000000000` are the `double`. JSON has only
one `2`, so a `double` holding `2.0` is written `2` and reads back as the
integer.

The second way is a tag. Aggregates are all objects, so several of them in one
variant must each carry a distinct `tag`. The encoded object carries the tag
under the key `"type"`, so a tagged alternative cannot have a member whose key
is `"type"`. The tagged aggregates may stand beside alternatives of other
kinds:

```cpp
struct [[= scrydantic::tag{"circle"}]] Circle { double radius; };
struct [[= scrydantic::tag{"square"}]] Square { double side; };
using Shape = std::variant<Circle, Square>;
// Shape{Circle{1.5}} encodes as {"radius":1.5,"type":"circle"}

using Label = std::variant<std::monostate, std::string, Circle, Square>;
// Label{}          encodes as null
// Label{"unit"}    encodes as "unit"
// Label{Square{2}} encodes as {"side":2,"type":"square"}
```

A variant's only aggregate needs no tag. Without one it is the plain object it
is anywhere, as `Item` is above.

The tag's key is `"type"` unless the alternatives name another with `tag_key`.
The schema, the encoded object, decoding, and the paths of its issues all use
that key, and it is the key that no member of the alternative may have. Every
tagged alternative of one variant names the same key, where one that names none
names `"type"`.

`default_tag` marks the one alternative that an object without the key is.
Decoding reads such an object as that alternative, where it would otherwise
report a missing tag. An object that has the key with a value that is no
alternative's tag is still an error. Encoding writes the tag all the same, and
the alternative's schema keeps the tag's property but does not require it. This
suits a format that gained its discriminator after the fact, where an object
without one is of the kind there was before:

```cpp
struct [[= scrydantic::tag{"form"}, = scrydantic::tag_key{"mode"},
         = scrydantic::default_tag]]
FormRequest { std::string message; };

struct [[= scrydantic::tag{"url"}, = scrydantic::tag_key{"mode"}]]
UrlRequest { std::string message; std::string url; };

using InputRequest = std::variant<FormRequest, UrlRequest>;
// InputRequest{FormRequest{"Name?"}} encodes as {"message":"Name?","mode":"form"}
// {"message":"hi"}                   decodes as a FormRequest
// {"message":"hi","mode":"fax"}      fails: $.mode must be one of: form, url

scrydantic::schema_v<InputRequest>
// {"anyOf":[
//   {"additionalProperties":false,
//    "properties":{"message":{"type":"string"},
//                  "mode":{"enum":["form"],"type":"string"}},
//    "required":["message"],"type":"object"},
//   {"additionalProperties":false,
//    "properties":{"message":{"type":"string"},
//                  "mode":{"enum":["url"],"type":"string"},
//                  "url":{"type":"string"}},
//    "required":["message","mode","url"],"type":"object"}]}
```

Outside a variant `tag_key` and `default_tag` have no effect, as `tag` has
none, and each needs a `tag` on the same class.

A variant that some value would not settle is a compile-time error that names
the two alternatives and the kind they share: a `std::string` beside an enum,
two vectors, two integer types, an aggregate without a tag beside another
aggregate, a map beside an aggregate. So is a variant whose tagged alternatives
name two tag keys, or in which two carry `default_tag`. A `Json`, a
`std::optional`, a `std::indirect`, and another variant have no one kind, so
they cannot be alternatives: use `std::monostate` for null, and list a nested
variant's alternatives in the outer one. `std::optional<std::variant<...>>`
adds `null` as it does for any type, so that variant cannot hold
`std::monostate` too. No constraint annotation applies to a variant member.

**Flattened members.** `flatten` gives an object the fields of one of its
members, so that types which share a set of fields can share its declaration:

```cpp
struct Tool { std::string name; };
struct Page { std::optional<std::string> next_cursor; };

struct ToolList {
  std::vector<Tool> tools;
  [[= scrydantic::flatten]] Page page;
};

ToolList list{.tools = {{.name = "search"}}, .page = {.next_cursor = "abc"}};
scrydantic::encode(list)->text;
// {"next_cursor":"abc","tools":[{"name":"search"}]}
```

`next_cursor` is a field of `ToolList` everywhere: in the schema's `properties`
and `required`, in decoding, where an issue in it is reported at
`$.next_cursor`, and in `keys_v<ToolList>`. A flattened class may flatten
members of its own.

Each field follows the class that declares it. A `skip_null` or
`default_on_error` on `Page` applies to `Page`'s fields, and a `check` on `Page`
runs on `list.page` once its fields have decoded. Unknown members belong to the
whole object, so `ignore_unknown` is read from the outermost class alone. A
default member initializer on the flattened member makes every field under it
optional.

The member must be an aggregate itself, not a `std::optional` or a
`std::indirect` of one. It cannot carry any other Scrydantic annotation, such
as `name`, `description`, `title`, `format`, `deprecated`, a keyword, `check`,
or `default_on_error`, because it has no key, value or schema node of its own.
Annotate the flattened class or its fields instead. Two fields of one object
cannot share a key.

**Transparent wrappers.** `transparent` turns a single-member struct into a
reusable, type-safe domain type without wrapping its JSON in an object:

```cpp
struct [[= scrydantic::transparent, = scrydantic::description{"TCP port"}]] Port {
  [[= scrydantic::range{.min = 1, .max = 65535}]] std::uint16_t value{};
};

struct Server {
  std::string host;
  Port port{.value = 8080};
};

scrydantic::encode(Server{.host = "localhost"})->text;
// {"host":"localhost","port":8080}
```

Constraints and validators on the sole member, plus class-level `check<&fn>` or
`[[= scrydantic::validator]]` member functions on the wrapper, run on decode
and `validate()` at the wrapper's path (`$.port`, never `$.port.value`).
Transparent wrappers work anywhere their underlying type does: as roots,
members, container elements, variant alternatives, and tool parameters or
results. Outer member schema metadata (`description`, `title`, `format`,
`deprecated`, `keyword`) overrides the wrapper's own for the same keyword.

The sole member cannot be a `std::optional`. A wrapper is not an optional, so
`skip_null` would not skip it and its class would require it. Where the value
may be null, hold the wrapper in the optional: `std::optional<Port>`.

## Schemas

`schema_v<T>` is the JSON Schema of `T`, as a `constexpr std::string_view`:

```cpp
scrydantic::schema_v<Reading>
// {"additionalProperties":false,
//  "properties":{"degrees":{"type":"number"},
//                "label":{"anyOf":[{"type":"string"},{"type":"null"}]},
//                "unit":{"default":"celsius",
//                        "enum":["celsius","fahrenheit"],"type":"string"}},
//  "required":["degrees","label"],"type":"object"}
```

(The real string has no whitespace.) The schemas use a portable subset of JSON
Schema that model APIs accept: objects are closed, optionals and variants use
`anyOf`, and an integer's schema states only the bounds its `range` sets, plus
`"minimum":0` for an unsigned type. The type's own bounds are left out: they
tell a model nothing about the field, and a 64-bit bound is not exactly a
double, which is how JavaScript reads JSON numbers. Decoding still rejects a
value its C++ type cannot hold, and the issue names the bound, as in
`$.count must be at most 65535` for a `std::uint16_t`.

A map is the one open object. Its schema allows any key, and gives the schema
of every value as `additionalProperties`:

```cpp
scrydantic::schema_v<Scores>
// {"additionalProperties":false,
//  "properties":{"by_player":{
//    "additionalProperties":{"type":"integer"},
//    "type":"object"}},
//  "required":["by_player"],"type":"object"}
```

**Defaults.** A member with a default member initializer has a `default` in
its schema: the value the member has when the input leaves it out, written as
`encode` writes it. `unit` above is one. An optional member with an initializer
states its default beside the `anyOf`, and an empty one states
`"default":null`.

The compiler reads the value from a default-constructed object of the class.
Where it cannot, the schema has no `default` for the member and is otherwise the
same:

- If the compiler cannot build the class at compile time, **all** its members
  lose their schema defaults. This happens when an initializer calls a
  non-`constexpr` function or, on libstdc++ 16, even with an empty
  `std::inplace_vector<std::string, 10>`. Decoding still uses the initializers.
- `encode` would refuse the value (a NaN, an enum value that is not an
  enumerator, a string that is not UTF-8), or the member is a `Json`.
- The value is a `float` that is not exactly a decimal of six digits or fewer,
  or a `double` from 2^53 up to 2^64. `0.5f` and `100.0f` have a default and
  `0.1f` does not, because a schema cannot find at compile time the digits
  `encode` writes for it. Use a `double` for such a default.

A member that `skip_null` applies to has no `default`. Its absence decodes as
an empty optional, whatever its initializer.

By default, decoding trusts a member initializer when the key is absent.
Its value can contradict the schema's constraints. For example,
`[[= scrydantic::range{.min = 1}]] int count{};` has `"default":0` beside
`"minimum":1`. Give such a member an initializer within its range, or none,
which makes it required.

To catch known conflicts while compiling, ask for a diagnostic explicitly.
This also works with the umbrella header.

```cpp
#include <scrydantic/diagnostics.hpp>

struct Batch {
  [[= scrydantic::range{.min = 1}]] int count{1};
};
constexpr auto problem = scrydantic::default_diagnostic<Batch>();
static_assert(problem.empty(), problem);
```

Changing the initializer to `{}` reports `Batch::count default must be at
least 1`. The audit checks built-in numeric and size constraints, including
Unicode code-point counts. It follows nested model types and reads the
actual overrides on flattened fields. It also checks the whole value of each
default: a nested object, a transparent wrapper, or the elements of a
container that an outer initializer supplies, such as
`Request::limits default at .count must be at least 1`. Empty optionals and
fields cleared by `skip_null` have no value to check. An adapted value is
skipped, because its conversion is not a constant expression. It never runs user validators. As
with schema defaults, if the declaring object cannot be constructed in a
constant expression, the audit skips that object's values. An empty result
means it found no contradiction in the defaults it could inspect.

**Descriptions.** `description{"..."}` gives a member's schema, a class's, or
an enum's a `description`: what the value means, for a model or a person to
read.

```cpp
enum class [[= scrydantic::description{"Temperature unit"}]] Unit { celsius, fahrenheit };

struct [[= scrydantic::description{"A thermostat setting"}]] Setting {
  Unit unit;
  [[= scrydantic::description{"Unit the display shows"}]] Unit shown;
};

scrydantic::schema_v<Setting>
// {"additionalProperties":false,"description":"A thermostat setting",
//  "properties":{"shown":{"description":"Unit the display shows",
//                         "enum":["celsius","fahrenheit"],"type":"string"},
//                "unit":{"description":"Temperature unit",
//                        "enum":["celsius","fahrenheit"],"type":"string"}},
//  "required":["shown","unit"],"type":"object"}
```

A class's or an enum's description is on its schema wherever the type appears,
as on `unit`. A member's own description goes on the member's schema. For a
member of the type itself, that is the type's schema, so the member's
description replaces the type's, as on `shown`. A `std::optional` member's
description sits beside the `anyOf`, and the type's stays on the value's schema
inside it. A recursive class's description is on its entry under `$defs`, and a
member's own sits beside the `$ref`.

**Titles.** `title{"..."}` gives a member's schema, a class's, an enum's, or an
enumerator's entry a `title`: a label that a form or generated documentation
shows. Scrydantic never makes one up from an identifier. On an enumerator it
switches the enum's schema from `"enum"` to `"oneOf"` for a single value or
`"anyOf"` under `"items"` for a sequence; see **Enumerators** under
[Annotations](#annotations).

```cpp
struct [[= scrydantic::title{"Postal address"}]] Address {
  [[= scrydantic::title{"Postcode"}]] std::string code;
};

scrydantic::schema_v<Address>
// {"additionalProperties":false,
//  "properties":{"code":{"title":"Postcode","type":"string"}},
//  "required":["code"],"title":"Postal address","type":"object"}
```

A class's title is on its schema wherever the class appears. A member of that
type with a title of its own shows the member's instead. On a `std::optional`
member a title goes with the value's schema, inside the `anyOf`, as a
constraint does. An optional variant has no schema of its own inside the
`anyOf`, so its title is beside it.

**Formats and deprecation.** `format{"..."}` gives a schema a `format`, such as
`"date-time"`, `"email"`, or `"uri"`. `deprecated` marks a schema
`"deprecated":true`. Both go on a member, a class, or an enum, and both go
where a title goes:

```cpp
struct Event {
  [[= scrydantic::format{"date-time"}]] std::string at;
  [[= scrydantic::deprecated]] std::optional<std::string> room;
};

scrydantic::schema_v<Event>
// {"additionalProperties":false,
//  "properties":{"at":{"format":"date-time","type":"string"},
//                "room":{"anyOf":[{"deprecated":true,"type":"string"},{"type":"null"}]}},
//  "required":["at","room"],"type":"object"}
```

Both are written to the schema only. Decoding does not check a format: an `at`
that is not a date decodes. A deprecated member decodes and encodes as any
other does. If you rely on a format, check it in a validator too.

`format{"date-time"}` is `keyword_string{"format", "date-time"}`, and
`deprecated` is `keyword{"deprecated", "true"}`. Either one beside a keyword of
the same key, on one member, class, or enum, is a compile error. So is an empty
`format`.

**Custom keywords.** `keyword{"key", "json"}` adds any other keyword to a
member's schema, a class's, or an enum's: `examples`, a vendor extension under
`x-`, or any keyword Scrydantic has no annotation for. Its value is JSON text.
`keyword_string{"key", "text"}` is the same for a value that is a string, and
takes the text as it is:

```cpp
struct Query {
  [[= scrydantic::keyword{"examples", R"(["us-west1","eu-north1"])"}]] std::string zone;
  [[= scrydantic::keyword_string{"x-header", "Region"}]] std::string region;
};

scrydantic::schema_v<Query>
// {"additionalProperties":false,
//  "properties":{"region":{"type":"string","x-header":"Region"},
//                "zone":{"examples":["us-west1","eu-north1"],"type":"string"}},
//  "required":["region","zone"],"type":"object"}
```

Like `pattern`, a custom keyword is written to the schema only. Decoding does
not check it: a `zone` that is not one of its examples decodes. If you rely on
a keyword, check it in a validator too.

The value must be exactly one JSON value, or the type does not compile. It is
written as you wrote it, without the whitespace between its tokens. The keys of
an object in it are not sorted, and its numbers are not respelled, so write the
value in canonical form if the whole schema must be canonical. The keyword
itself is sorted among the schema's other keywords.

A member, a class, or an enum can carry several keywords, each with a key of
its own. A key that Scrydantic writes itself is a compile error on any of them:
`type`, `enum`, `const`, `oneOf`, `anyOf`, `items`, `properties`, `required`,
`additionalProperties`, `$ref`, `$defs`, `description`, `title`, `default`, and
the constraint keywords other than the property counts. A set also reserves
`uniqueItems`, a tuple or pair reserves `prefixItems`, and a map reserves
`minProperties` and `maxProperties`. On a class, those two remain schema-only
keywords that decoding does not check. A custom keyword goes where a title goes. A class's
keyword is on its schema wherever the class appears, unless a member of that
type sets the same key.

To give a library of your own an annotation that takes a plain name, wrap
`keyword_string` in a `consteval` function:

```cpp
namespace http {
template <std::size_t N> consteval auto header(const char (&name)[N]) {
  return scrydantic::keyword_string{"x-header", name};
}
}

struct Routed {
  [[= http::header("Region")]] std::string region;
};
// "region":{"type":"string","x-header":"Region"}
```

**References.** By default, a schema is written in place unless the type is
recursive. Nested recursive types are defined once under `$defs`, and a
recursive root refers to itself as `{"$ref":"#"}`:

```cpp
scrydantic::schema_v<Comment>
// {"additionalProperties":false,
//  "properties":{"replies":{"items":{"$ref":"#"},"type":"array"},
//                "text":{"type":"string"}},
//  "required":["replies","text"],"type":"object"}
```

A member whose type is recursive states its own `description`, `default`,
`title`, and custom keywords beside the `$ref`. JSON Schema 2019-09 and later
read a keyword there, and draft-07 ignores it.

**Compact schemas.** If the reader understands local `$defs`, `$ref` and
sibling keywords (JSON Schema 2019-09 or later), opt into sharing repeated
objects at compile time. This can reduce both the schema size and the compiler
work needed to build it.

```cpp
struct Place { std::string city; int postal_code; };
struct Trip { Place from; Place to; };

using scrydantic::SchemaMode::compact;
constexpr auto trip = scrydantic::schema_v<Trip, compact>;
// One definition under "$defs" and two uses of {"$ref":"#/$defs/0"}.
static_assert(trip.size() < scrydantic::schema_v<Trip>.size());
```

Each document numbers repeated object shapes in depth-first declaration order.
A tagged variant alternative and a plain use count separately. Recursive
references keep their usual names and a recursive root still uses `#`. Resolve
each reference in its own document, since the numbers can change when the
model changes.

The generator shares an object body only when the references and definition
save space. For a shared body it places class metadata next to each reference,
with the same member overrides as the inline schema. A custom `keyword` or
`keyword_string` used by the schema keeps the document in standard mode,
because it can change reference scope or point at an inline location.
`input_schema_v<Args, compact>` uses the same rules. The option affects only
schema generation. Field descriptors still refer to `schema_v<T>`.

A `Json` can hold any JSON value, so its schema is the empty schema `{}`, which
accepts every value. It has one wherever it sits: as a member, an element, a
tool parameter or result, or the root. A constraint on a `Json` member is a
compile error.

```cpp
struct Payload { scrydantic::Json data; };

scrydantic::schema_v<Payload>
// {"additionalProperties":false,"properties":{"data":{}},
//  "required":["data"],"type":"object"}
scrydantic::schema_v<std::optional<scrydantic::Json>> // {"anyOf":[{},{"type":"null"}]}
scrydantic::schema_v<std::vector<scrydantic::Json>>   // {"items":{},"type":"array"}
```

`input_schema_v<Args>` is the schema of a tool's argument object. It is the
same as `schema_v<Args>`, but `Args` must be an aggregate. A map cannot be the
argument object, but it can be a member of one.

## Encoding

`encode(value)` returns a `Result<Json>`: the canonical JSON text, or an
`Error`. Keys are in sorted order, and numbers and strings have one spelling
each, so equal values always encode to equal bytes.

```cpp
auto json = scrydantic::encode(Reading{.degrees = 21.5});
if (json) {
  json->text; // {"degrees":21.5,"label":null,"unit":"celsius"}
}
```

Encoding rejects NaN, infinity, undeclared enum values, invalid UTF-8,
invalid `Json` payloads and nesting deeper than 256 levels. It also rejects
conflicting extension keys and duplicate set output. A domain adapter can
refuse to convert a value. To check constraints and validators too, call
[`validate` or `encode_checked`](#constraints-and-validators).

`encode` re-spells a `Json` member canonically, so keys are sorted, whitespace
is dropped, and a number in it that a 64-bit integer or `double` cannot hold
exactly loses digits. `encode_verbatim(value)` is the same, except that a
`Json` member is copied byte for byte, preserving payloads built by your
program or decoded from input. Tool results are encoded this way.

To reuse a string, pass it to `encode_into(value, output)` or
`encode_verbatim_into(value, output)`. Both return a `Status` and append one
value in the corresponding spelling. They leave separators to the caller.

```cpp
std::string output;
output.reserve(4096);
for (const auto& reading : readings) {
  output.clear(); // Keep the capacity for the next message.
  if (auto status = scrydantic::encode_into(reading, output)) {
    std::println("{}", output);
  } else {
    std::println("{}", status.error().message);
  }
}
```

On failure, including a thrown exception, the string retains its original
contents. Its capacity can grow. An input string or view into the output is
read before appending, using temporary storage when necessary. Refresh any
views into the buffer after a call that may grow it. Reserving enough space
avoids reallocating the output. Canonicalizing a `Json` member and sorting
unordered map keys can still allocate. An adapter may read private state
that refers to the destination, so appending an adapted value also uses a
temporary string.

## Decoding and errors

`decode<T>(text)` parses JSON text and returns a `Result<T>`. The text can be
a string literal, a `std::string`, a `std::string_view`, or a `Json`. It also
accepts a `JsonView` that you have already parsed.

Text decoding borrows the input until the call returns. Keep the storage
alive and unchanged, including during normalization, validation and recovery
callbacks. The decoded value owns its strings and any raw `Json` fields,
including the original spelling of their contents.

```cpp
auto reading = scrydantic::decode<Reading>(R"({"degrees":3,"label":null})");
if (reading) {
  reading->degrees; // 3
}
```

Decoding is strict. A value of the wrong type, a number out of range, a missing
required member, an unknown member, an unknown enumerator or tag, and an array
of the wrong length are all errors. Decoding does not stop at the first one.
It reports up to 64 (`max_issues`), and then stops.

In an `Error`, `message` gives one line per issue for the host log.
`model_message` uses words from the schema, the input, or a validator's
model-facing text. Keep host messages private. An invalid model initializer
leaves the whole model message empty.

`issues` holds the structured report. Each `Issue` has a `kind` (an
`IssueKind`), a `path`, and a model-safe `reason`. A failure from checking
an initializer has `from_default` set. `error.truncated` means at least one
more issue was discarded. Exactly 64 issues fit without truncation. The same
limit applies independently to validation and to each recovery report. When
the report is full, a failed initializer or a rejected duplicate key still
appears, in place of the latest other issue, so `from_default` and the empty
model message stay reliable. Once decoding stops, later members are not read,
so it cannot report their initializers.

```cpp
auto drawing = scrydantic::decode<Drawing>(
    R"({"shapes":[{"type":"circle","radius":"big"},{"type":"hex"}],"extra":1})");
drawing.error().message;
// $ contains unknown member "extra"
// $.shapes[0].radius must be a number
// $.shapes[1].type must be one of: circle, square
```

Here the first issue's path is the parent object. Its `unknown_key` owns
the decoded string `"extra"`, even after the input document is gone. An
empty key is an engaged optional holding `""`. Other issue kinds leave it
empty. To address that member directly, append the key to a copy of the path.

```cpp
const auto& issues = drawing.error().issues;
scrydantic::json_path(issues[1].path);     // $.shapes[0].radius
scrydantic::json_pointer(issues[1].path);  // /shapes/0/radius
auto path = issues[0].path;
path.emplace_back(*issues[0].unknown_key);
scrydantic::json_pointer(path);            // /extra
```

Both formatters are available from `<scrydantic/error.hpp>` in C++23.
`json_pointer` produces the RFC 6901 string form. The root is `""`, an empty
key gives `/`, and `a/b~c` followed by index 2 gives `/a~1b~0c/2`. URI
fragment prefixes and percent encoding are separate steps.

Text that is not JSON at all is one `IssueKind::invalid_json` issue at `$`.
The parser also supplies `error.location`, an optional `JsonLocation`.
Its `offset` counts bytes from zero. Its `line` and `column` count from one.
A line starts after each LF, and each Unicode code point, including a tab,
occupies one column. The position is in the original text, so each byte in an
ASCII escape counts separately.

```cpp
auto broken = scrydantic::decode<Reading>(R"({"degrees" 3})");
if (!broken && broken.error().location) {
  auto at = *broken.error().location; // offset 11, line 1, column 12
}
```

Tool arguments that are not JSON fail the same way, as
`tool arguments are not valid JSON: ...`, and so does `JsonView::parse`, as
`JSON text is not valid: ...`. The reason is one of `empty input`,
`unexpected end of input`, `unexpected text after the value`, `expected a value`,
`expected a string key`, `expected ':'`, `expected ',' or ']'`,
`expected ',' or '}'`, `expected a digit`, `number out of range`,
`unterminated string`, `unescaped control character`, `invalid escape`,
`invalid UTF-8`, and `nesting deeper than 256`.

`JsonView::parse` leaves `issues` empty. All three text entry points report
the same position for a syntax failure. An unexpected end of input points
one byte past the last byte (`offset == text.size()`). An unterminated string
points to its opening quote. The location stores numbers only, so it
survives the original text. Typed validation, encoding, and ordinary failures
while decoding a parsed view have no input position. A malformed structure
inside a coerced string produces a type issue at the string's path and leaves
the outer location empty.

**Duplicate keys.** By default the last occurrence of a key wins. To reject
repetitions, enable `reject_duplicate_keys` on `JsonParseOptions` for direct
parsing, or on `DecodeOptions` for decoding and typed tool arguments.

```cpp
constexpr auto text = R"({"degrees":0,"\u0064egrees":3})";
auto parsed = scrydantic::JsonView::parse(text, {.reject_duplicate_keys = true});
auto decoded = scrydantic::decode<Reading>(text, {.reject_duplicate_keys = true});
```

Both calls reject the second `"degrees"`. Names are compared after unescaping
within each object, including objects nested in arrays and raw `Json` fields.
Distinct aliases are separate names. Syntax errors take precedence. The check
visits each object before its children, following sorted keys and array order.
In the first offending object the diagnostic names the first key to repeat in
source order and points to the opening quote of that second occurrence.

The same policy works with `Json`, text and previously parsed views. A view
retains evidence of repeated keys, so only its subtree needs checking and no
text is reparsed. Positions count from the original document. Passing
`view.to_json()` instead produces fresh canonical text with unique keys and
loses that evidence. `view.source()` retains the original spellings.

`decode`, `bind`, `bind_handler` and `make_tool` report an `invalid_json`
issue at the root before a typed handler can run. A host passing arguments
directly to a custom raw handler can check them with `JsonView::parse` first.
With `coerce_structures`, the same check applies when a string becomes an
array or object. Such an issue points to the string's path, gives the position
within the decoded string in its message, and leaves `error.location` empty.
`default_on_error` cannot suppress a duplicate rejection, even if the
current field has reached its issue limit. Strings that the decoder never
converts, including values beyond a stopped traversal, stay ordinary text.

**Decoding text-only sources.** Some sources carry every value as text: the
variables of a URL, the fields of a form, environment variables, command-line
arguments. Others send a nested value as JSON text inside a string. Strict
decoding rejects both, so `decode` takes a `DecodeOptions` for them. Both
options are off by default:

```cpp
const scrydantic::DecodeOptions options{.coerce_scalars = true};
auto reading = scrydantic::decode<Reading>(
    R"({"degrees":"21.5","label":null})", options);
reading->degrees; // 21.5
```

- `coerce_scalars` accepts a string where a `bool` or a number is required,
  when its whole text is `true`, `false`, or a JSON number, with no whitespace
  around it.
- `coerce_structures` accepts a string where an array or an object is required,
  when its text is JSON of that kind: `"[1,2]"` for a `std::vector<int>`, or
  `"{\"city\":\"Oslo\"}"` for an aggregate.

The value is then decoded as if it had been written in the string's place.
`"5.0"` is not an integer, `"70000"` is out of range for a `std::int16_t`, and
the member's constraints and validators apply. An issue has the path and the
reason it has in a strict decode, such as `$.degrees must be a number` for
`"warm"`, and an issue inside a coerced structure continues the path of its
string. The text of a coerced structure counts toward the nesting limit from
where its string stands: the arrays and objects around the string and the
nesting of the text may add up to 256 (`max_json_depth`).

Nothing else is converted. A number is not accepted for a string or for a
`bool`, `"null"` and `""` are not `null`, and a `std::string` or `Json` member
takes its string as it is. So does a variant with a `std::string` or an enum
alternative: a string is that alternative, whatever its text spells. A variant
without one takes a string for the value it spells, and reads that value as the
alternative of its kind, so `"5"` decodes into a `std::variant<std::int32_t,
double>` as the `int32_t`. Schemas do not change: a schema says what a producer
should send, and the options say what your program tolerates.

**Falling back to defaults.** Where an optional member should fall back to its
default instead of failing the whole decode when the input carries a bad value,
annotate the member — or its class — with `default_on_error`:

```cpp
struct Preferences {
  std::string user;                                         // required, stays strict
  [[= scrydantic::default_on_error,
    = scrydantic::range{.min = 1, .max = 100}]]
  int page_size = 25;
  [[= scrydantic::skip_null, = scrydantic::default_on_error]]
  std::optional<std::string> theme;
};

auto prefs = scrydantic::decode<Preferences>(
    R"({"page_size":500,"theme":123,"user":"ada"})");
// prefs->user == "ada", prefs->page_size == 25, prefs->theme == std::nullopt
```

A member is eligible when it is optional on input: it has a default member
initializer, or it is a `std::optional` that `skip_null` applies to. Putting
`default_on_error` directly on a required member (including a plain
`std::optional` without `skip_null` or a default initializer) is a compile-time
error. Putting `default_on_error` on a class covers every optional-on-input
member of that class while leaving its required members strict.

When a covered member is present, decoding reads it as usual into a fresh value
and checks its constraints and validators. If decoding fails for any reason —
wrong JSON kind, out-of-range number, unknown enumerator, failed constraint or
validator, or any issue inside a nested aggregate, container, map, variant, or
transparent wrapper — the member keeps its default (or stays disengaged for a
`skip_null` `std::optional`) with no partial mutation. The failure stays out of the returned error.
An absent member keeps its default and `null` disengages a `std::optional`, as
they do without the annotation. On any other member `null` is a value that
fails to decode, so the member keeps its default. A class validator on the
enclosing struct still runs on the resulting object.

To log recoveries separately, pass a callback to `decode`. It receives one
`Error` per fallback, even if another field later fails. Missing fields do
not trigger it. The reference is valid only during the callback.

Use `error.message` for host logs. It includes any host-only validator details.
Both `error.model_message` and the reasons in `error.issues` are model-safe.
Each fallback reports up to `max_issues` with full paths. Both messages say
when further issues were omitted.

```cpp
auto prefs = scrydantic::decode<Preferences>(text, {}, [](const scrydantic::Error& error) {
  std::println("{}", error.message);
});
```

Like `ignore_unknown` and `DecodeOptions`, `default_on_error` does not change
`encode`, `encode_verbatim`, `schema_v`, `input_schema_v`, or `fields_v`.

**Checking defaults at runtime.** A model initializer might call a function,
or a validator might depend on a value known only at runtime. With
`validate_defaults`, a missing or recovered member goes through typed
validation before the enclosing class checks run. Enabling this option
does not repeat checks on supplied values.

```cpp
const scrydantic::DecodeOptions checked{.validate_defaults = true};
auto prefs = scrydantic::decode<Preferences>(text, checked);
if (!prefs) {
  std::println("{}", prefs.error().message);
}
```

This also works for parsed views and for arguments to `bind`, `make_tool`
and `bind_handler`. An invalid fallback prevents the handler from running.
The recovery callback still reports the rejected input. The returned error
marks the initializer's issues with `from_default` and keeps their kinds
and paths. Its `message` labels those issues with `default`. If an
initializer fails, `model_message` stays empty even when the report also
contains input errors. Use the individual issues to distinguish the two.

Flattened members use the outer object's actual defaults. An omitted
`skip_null` field is cleared. An entire nested object supplied by an
initializer is validated as a complete C++ value. C++ function default
arguments are different. Reflection cannot read their values, so an
omitted parameter still uses the function's own default without checking
it. Use a model initializer when the value needs checking.

`Result<T>` is `std::expected<T, Error>`, and `Status` is `Result<void>`. Check
a result before you use its value or its error. At `-O2`, GCC can give a false
`-Wfree-nonheap-object` warning when you move the error out of a result that
you have not branched on. Copy it instead.

## Constraints and validators

Constraints bound a member in its schema and in decoding at the same time:

| Annotation | For | Schema keywords |
|---|---|---|
| `range{.min, .max, .exclusive_min, .exclusive_max}` | numbers | `minimum`, `maximum`, `exclusiveMinimum`, `exclusiveMaximum` |
| `multiple_of{n}` | numbers | `multipleOf` |
| `length{.min, .max}` | `std::string` | `minLength`, `maxLength` (counted in code points) |
| `items{.min, .max}` | `std::vector`, `std::inplace_vector`, `std::set`, `std::unordered_set` | `minItems`, `maxItems` |
| `properties{.min, .max}` | string-keyed maps | `minProperties`, `maxProperties` |
| `pattern{"..."}` | `std::string` | `pattern` |

`std::inplace_vector<int, 10> scores` gives the schema `"maxItems":10`.
An `items` maximum below capacity tightens that limit. A larger maximum has
no effect. A minimum above capacity is a compile error. Decoding an array
over capacity reports `wrong_size` at the array before decoding its elements.
Likewise, an array longer than an `items` maximum is rejected before any of
its elements is decoded or passed to an adapter. As with a map's `properties`
maximum, that is then the collection's only issue, and `validate` reports it
the same way.
With string elements, see the libstdc++ 16 limitation on defaults in
[Schemas](#schemas).

On a `std::optional` member, a constraint applies to the value when there is
one. `pattern` is written to the schema only. Decoding does not check it,
because `std::regex` does not match JSON Schema's regular expressions exactly.
If you rely on a pattern, check it in a validator too.

A constraint that cannot hold does not compile: `range{.min = -1}` on an
unsigned member, `range{.max = 0.1}` on a `float` (write `0.1f`), or
`multiple_of{0.1}`, since no `double` is exactly one tenth.

**Normalizing input.** Put `normalize<&fn>` on a member to transform its
supplied value before constraints and `check`. For example, this name must
have at least one character left after trimming spaces.

```cpp
inline void trim(std::string& text) {
  text.erase(0, text.find_first_not_of(' '));
  text.erase(text.find_last_not_of(' ') + 1);
}

struct Person {
  [[= scrydantic::normalize<&trim>, = scrydantic::length{.min = 1}]]
  std::string name;
};
```

Use one function per declaration. It takes `T&` and returns `void` or
`Status`. Return `scrydantic::fail(model_text, host_text)` for a
`failed_check` issue at the current path. A recoverable field keeps its
original initializer on rejection, including when the function has already
changed the temporary value. Keep external side effects out of normalizers.

- Members and tool parameters receive the decoded value inside `std::optional`
  and `std::indirect`. A missing key or empty optional skips the function.
  A patch normalizes supplied replacements. Applying it never normalizes
  the destination. Input limits such as fixed array capacity, an `items`
  maximum and a map's `properties` maximum still apply before reading the
  elements. The
  normalized value must satisfy the declared bounds too.
- A class normalizer runs after its members have decoded successfully,
  before class `check` functions and `validator` methods. A transparent
  wrapper follows the same order. For `flatten`, annotate the nested class
  or its individual fields.
- A function can change a whole object or collection. Scrydantic rechecks
  its nested values after a normalizer runs, whether or not it changed them.
  Nested validators may therefore run twice. After a class normalizer, a
  member the input left out holds a program value, as its initializer does.
  It is rechecked only with `validate_defaults`, and its issues have
  `from_default` set. Values nested inside a supplied member are rechecked
  as input. A normalized float that changes is
  checked at its new value. An unchanged float retains the original
  pre-rounding checks.

Normalization leaves the schema unchanged. `validate`, `encode` and the
checked encoders use the value you supply without normalizing it.

A validator is a function that takes `const T&` and returns a `Status`.
`check<&fn>` runs it on a member after the member decodes and meets its
constraints. On a class, it runs on the whole object after every member has
decoded. Inside a class, annotate a public `const` member function (or a
`static` / `this const Class&` member function) with `validator` to avoid
forward-declaring the class and a free function. The function cannot be a
template, and `this const auto&` makes it one: a template's annotations cannot
be read, so its `validator` is ignored and the function never runs. Return
`fail(model_text, host_text)` to reject a value; `fail` converts implicitly to
`Status` and any `Result<T>`. The model sees only `model_text`, and your logs
get `host_text`:

```cpp
inline scrydantic::Status known_city(const std::string& city) {
  if (city == "Oslo" || city == "Lima") {
    return {};
  }
  return scrydantic::fail("must be a known city", "has no row in cities");
}

struct Booking {
  [[= scrydantic::check<&known_city>]] std::string city;
  [[= scrydantic::range{.min = 1, .max = 8}]] std::int32_t guests;
  [[= scrydantic::length{.max = 200}]] std::string note{};
};

struct Interval {
  std::int32_t low{};
  std::int32_t high{};

  [[= scrydantic::validator]] scrydantic::Status ordered() const {
    return low <= high ? scrydantic::Status{}
                       : scrydantic::fail("must have low at most high");
  }
};
```

The schema of `guests` is `{"maximum":8,"minimum":1,"type":"integer"}`.
Decoding `{"city":"Rome","guests":9}` fails with:

```text
model_message                  message
$.city must be a known city    $.city has no row in cities
$.guests must be at most 8     $.guests must be at most 8
```

A validator reports a rejection by returning it. Do not throw from one.

**Checking a value you built.** Constraints and validators run when a value is
decoded. A value that your program fills in itself, from a database row or a
configuration file, is not checked until you ask. `validate(value)` checks it
and returns a `Status`. A failure lists the issues that decoding the same value
from JSON would list, with the same paths, kinds, and reasons, up to 64:

```cpp
const Booking booking{.city = "Rome", .guests = 9};
const scrydantic::Status status = scrydantic::validate(booking);
status.error().message;
// $.city has no row in cities
// $.guests must be at most 8
```

`validate` goes through everything decoding goes through: optionals, vectors,
arrays, maps, variants, nested and flattened members. It skips normalizers
and checks every member, including one that still holds its default.
It checks a `float` or a `double` once, as the value it is. Decoding also
checks the number as its text spelled it unless a normalizer changes it.

`validate` accepts any type that `encode` takes. It checks constraints,
validators and [domain conversions](#adapting-a-domain-type). It skips
schema-only keywords such as `pattern`. Encoding handles JSON representation
checks such as undeclared enum values and invalid UTF-8. For a type without
constraints, validators or adapters, the validation call compiles to nothing.

**Checked encoding.** Use `encode_checked` to validate a complete value once
and write canonical JSON on success. For a raw `Json` field,
`encode_verbatim_checked` preserves its original spelling. Both return
the original validation issues and model-safe message, or a host-side
encoding error when the value cannot be written.

```cpp
struct Retry {
  [[= scrydantic::range{.min = 1}]] int attempts{};
  scrydantic::Json payload{.text = "{}"};
};
Retry retry{};
auto rejected = scrydantic::encode_checked(retry); // $.attempts must be at least 1
retry.attempts = 2;
auto ok = scrydantic::encode_checked(retry);       // {"attempts":2,"payload":{}}
retry.payload.text = "[";
auto malformed = scrydantic::encode_checked(retry); // invalid JSON at $.payload
```

Ordinary `encode` and `encode_verbatim` still skip validators. Tool results
keep their own error policy, with validation failures visible only to the host.

## Partial updates

`patch_t<T>` generates a plain aggregate for updating a model. Every declared key
can be omitted independently, even when the model requires it. A supplied
value replaces the old one. An explicit `null` clears an optional and fails
for a field that cannot hold null.

```cpp
struct User {
  std::string name;
  [[= scrydantic::range{.min = 0}]] int age;
  std::optional<std::string> nickname;
};
using UpdateUser = scrydantic::patch_t<User>;

User user{"Ada", 31, "A"};
auto status = scrydantic::decode<UpdateUser>(R"({"age":32,"nickname":null})")
    .and_then([&](const auto& change) {
      return scrydantic::apply_patch(user, change);
    });
// On success, user is {"Ada", 32, std::nullopt}.
```

Start a hand-built patch with `UpdateUser change{}`. Every field begins
omitted. The generated members still use an outer `std::optional` for
presence, so existing optional syntax works alongside the helpers.

| Operation | Equivalent optional syntax | Encoded patch |
| --- | --- | --- |
| `scrydantic::omit_field(change.nickname)` | `change.nickname.reset()` | `{}` |
| `scrydantic::clear_field(change.nickname)` | `change.nickname.emplace()` | `{"nickname":null}` |
| `scrydantic::set_field(change.nickname, "Ace")` | `change.nickname = "Ace"` | `{"nickname":"Ace"}` |

`change.nickname = std::nullopt` omits the key. An explicit null leaves
the outer optional engaged, even with `skip_null`. You can call
`clear_field` for a model member of type `std::optional<T>` or a
`std::variant` with a `std::monostate` alternative. A call such as
`clear_field(change.age)` fails to compile.

```cpp
scrydantic::for_each_change(change, [](std::string_view key, const auto& value) {
  if (auto json = scrydantic::encode(value)) {
    std::println("{} = {}", key, json->text);
  }
});
```

`for_each_change` visits supplied replacements in declaration order with
their final JSON keys. It removes the presence layer, so an explicit null
is an encodable nullable value. To inspect omissions too, use
`for_each_field` or `for_each_key_value` and test the outer optional.
An omission has no standalone JSON value.

The patch keeps JSON names, member schema annotations, constraints and member
checks. Its schema has no required keys, field defaults or class-level
annotations such as `title` and `description`. It rejects unknown keys even
with `ignore_unknown` or `extra` so that a typo cannot silently discard an
update. Neither `skip` members nor the extension map appear in the generated
patch. At that object level, `diff` ignores them and `apply_patch` preserves
them. The patch rejects invalid values even with `default_on_error`. A nested object is
a complete replacement decoded by its own rules. A `flatten` member holds its own
patch, so its fields can change independently under their usual keys.

`patch_t<T>` rejects another patch and argument objects with defaulted
parameters, whose positional dependencies prevent independent updates.

`apply_patch` returns a `Status`. For models with checks, it runs `validate`
on an updated copy, including unchanged fields and class validators.
This requires a copy-constructible model, including skipped state and
extension properties. A validation failure leaves the original untouched. Supplied members are
checked during both decoding and application. Models without checks update
only the supplied fields in place and can be patched at compile time.

Pass an lvalue patch to copy its supplied values and reuse it. With
`apply_patch(user, std::move(change))`, replacements move into the model
or its validation copy. Treat the patch as moved from even on validation
failure. A checked model still pays for copying the original on a small
edit. Assignment exceptions propagate. If an assignment throws during an
in-place update or the final move into the original, earlier assignments
may already have taken effect.

`diff(before, after)` builds a typed patch from two models. It compares
flattened fields independently and copies each changed field from `after`.
An array or nested object is a single replacement. For example, clearing a
nickname in a copy of the original produces an explicit null.

```cpp
User original{"Ada", 31, "A"};
User edited = original;
edited.nickname.reset();
auto changes = scrydantic::diff(original, edited);
auto applied = scrydantic::apply_patch(original, std::move(changes));
```

The model itself needs no equality operator. Each replacement type must be
copy-constructible and equality-comparable, including any nested object.
A direct `Json` member compares its exact text. Floating-point equality
treats both signs of zero as equal and NaN as changed even against itself.
Encoding still rejects non-finite values. `diff` performs no validation.
`apply_patch` checks the candidate as usual.

[Run the partial update example](../examples/partial_update.cpp) to see
supplied keys, a reusable edit and a rejected change that leaves the
booking intact.

```sh
cmake --preset dev
cmake --build --preset dev --target scrydantic_partial_update_example
build/dev/examples/scrydantic_partial_update_example
```

The same patch type also works as the argument to `make_tool<UpdateUser>`.

## Tools

Annotate functions with `tool`, then bind them. `bind<^^ns>()` binds every tool
in a namespace, in declaration order, and `bind<^^fn>()` binds one function:

```cpp
namespace weather {
[[= scrydantic::tool{"Get the forecast for a city"}]]
Reading forecast(std::string city, std::int32_t days);
}

std::vector<scrydantic::BoundTool<>> tools = scrydantic::bind<^^weather>();
```

Each `BoundTool` has a `name`, a `description`, an `input_schema`, an
`output_schema`, and an `invoke` handler. Two optional function annotations
give the host a display `title` and a `deprecated` flag for its catalog.
They default to an empty string and `false`. They leave the tool name,
schemas and invocation unchanged.

```cpp
[[= scrydantic::tool{"Read a record"}, = scrydantic::title{"Legacy lookup"},
  = scrydantic::deprecated]]
std::string lookup(int id);
```

The handler takes the arguments as
JSON text (a `std::string_view`, string literal, `std::string`, or `Json`), or
as a `JsonView` that is already parsed (see **Parsed arguments**), and returns
a `Result<Json>`:

```cpp
tools[0].input_schema.text;
// {"additionalProperties":false,
//  "properties":{"city":{"type":"string"},
//                "days":{"type":"integer"}},
//  "required":["city","days"],"type":"object"}
tools[0].output_schema->text; // the same text as scrydantic::schema_v<Reading>

auto result = tools[0].invoke(R"({"city":"Oslo"})");
result.error().model_message; // $.days is a required member
```

`bind`, `bind(toolbox)`, and `bind_handler` accept an optional `DecodeOptions`
when a caller sends stringified scalars or nested JSON strings (see **Decoding
text-only sources**); the published schemas stay unchanged:

```cpp
auto lenient = scrydantic::bind<^^weather>(
    scrydantic::DecodeOptions{.coerce_scalars = true});
lenient[0].invoke(R"({"city":"Oslo","days":"2"})"); // decodes days as 2
```

**Compact tool schemas.** Pass `SchemaMode::compact` after the reflected
function, namespace or argument type and before any context type. For example,
using `Trip` from [Schemas](#schemas) gives the same compact input and output
schemas through all three paths.

```cpp
namespace routes {
[[= scrydantic::tool{"Reverse the trip"}]]
inline Trip reverse(Trip trip) { return {trip.to, trip.from}; }
}

using scrydantic::SchemaMode::compact;
static constexpr auto manifest = scrydantic::describe<^^routes, compact>();
auto bound = scrydantic::bind<^^routes, compact>();
auto manual = scrydantic::make_tool<Trip, compact>(
    "reverse", "Reverse the trip", routes::reverse);
```

For a toolbox use `describe<Toolbox, compact>()` and `bind<compact>(box)`.
Each input and each output is a separate document with its own local
references. Suppliers, default arguments, validation and invocation work
the same way in either mode.

**Parameters.** A tool can take no parameters, any list of named parameters,
which become the members of the argument object, or one aggregate, which is the
argument object.

A parameter in a list takes the annotations that a member takes, and they mean
the same there: `description`, `name`, `title`, `format`, `deprecated`,
`keyword`, `keyword_string`, the constraints, `normalize`, `check`, and `skip_null` on a
`std::optional` parameter. A parameter with a default argument is optional. The
input may leave it out, and the call then uses the function's own default:

```cpp
namespace catalog {
[[= scrydantic::tool{"Search the catalog"}]]
std::vector<Book> search(
    [[= scrydantic::description{"Title or author"}]] std::string query,
    [[= scrydantic::range{.min = 1, .max = 50}]] std::int32_t limit = 10);
}

auto found = scrydantic::bind<^^catalog>();
found[0].input_schema.text;
// {"additionalProperties":false,
//  "properties":{"limit":{"maximum":50,"minimum":1,"type":"integer"},
//                "query":{"description":"Title or author","type":"string"}},
//  "required":["query"],"type":"object"}

found[0].invoke(R"({"query":"dune"})");
// calls search("dune"), so limit is 10
found[0].invoke(R"({"query":"dune","limit":99})")
    .error().model_message;
// $.limit must be at most 50
```

A default argument changes only whether the member is required. The member
keeps the parameter's type, so `"limit":null` is rejected here. A
`std::optional<T>` parameter with a default argument, such as
`= std::nullopt`, may be left out and may be `null`. Without a default argument
it must be there, though it may be `null`, unless it carries `skip_null`.

C++ allows default arguments only on the last parameters, and a call can leave
out only its last arguments. JSON members have no order, so an input may give a
later optional parameter without an earlier one, and no call can do that. Such
an input is rejected:

```cpp
namespace clocks {
[[= scrydantic::tool{"Format a time"}]]
std::string format(std::int64_t seconds, std::string zone = "UTC",
                   bool with_date = false);
}

// arguments                          result
// {"seconds":0}                      format(0)
// {"seconds":0,"zone":"CET"}         format(0, "CET")
// {"seconds":0,"with_date":true}     $.zone is required when "with_date" is given
```

The schema expresses this rule with `"dependentRequired":{"with_date":["zone"]}`.
Each defaulted parameter after the first requires its predecessor. The schema
omits `default` because reflection cannot read a default argument's value. If a tool
has several independent optional arguments, or should publish its defaults,
take an aggregate and give its members initializers.

All of this applies to a parameter that becomes a member. A lone aggregate
parameter is the whole argument object instead. Annotate its members, not the
parameter. Its default argument is never used, because the object is always
given. A Scrydantic annotation on such a parameter, on a call context or a
parameter that the context supplies, or on an explicit object parameter is a
compile-time error, and so are `flatten` and `emit_null` on any parameter.

A `Json` parameter takes any JSON value, for a tool that stores or forwards a
document without reading it. Its schema is `{}`, and the tool receives the
value's source text as written:

```cpp
namespace documents {
[[= scrydantic::tool{"Store a document"}]]
std::string store(scrydantic::Json document) { return document.text; }
}

auto stored = scrydantic::bind<^^documents>();
stored[0].input_schema.text;
// {"additionalProperties":false,"properties":{"document":{}},
//  "required":["document"],"type":"object"}
stored[0].invoke(R"({"document":{"b":[1, 2.50],"a":null}})")->text;
// "{\"b\":[1, 2.50],\"a\":null}"
```

**Return values.** A tool can return any supported type, a `Result` of one,
`void`, or `Status`. `void` and a successful `Status` return `{}`. A returned
`Json`, alone or as a member, is checked and then sent as the tool wrote it. To
refuse a call with a message for the model, return
`fail("...")`, as a validator does. For code that needs the `Error` itself,
`tool_error()` builds it: it is `rejection()` under the name a tool uses.

A tool that returns `T` or `Result<T>` publishes `schema_v<T>` as its
`output_schema`, for a host that lists what its tools return beside what they
take. It is a `std::optional<Json>`, and it is empty for a tool that returns
`void` or `Status`: the `{}` such a tool answers with says only that the call
succeeded. A tool that returns `Json` has the output schema `{}`.

Before it encodes a result, the handler checks it as `validate` does, so a tool
cannot answer with a value that misses a `range`, `multiple_of`, `length`,
`items` or `properties` bound in its output schema, or that a validator rejects. A
result that fails is a bug in the tool, which the model cannot fix, so `invoke`
reports it to the host alone: see **Failures**. A result type with no
constraints and no validators is not checked, and costs nothing.

**Failures.** Route a bound call by `error.stage` (an `ErrorStage`).
A handler may itself return a decode error with a full set of issues.
The outer stage is still `handler`. Its issues, host message and truncation
flag remain available, so a host can inspect them without asking the caller to
change valid arguments. The issues describe data the host chose, such as
private keys and paths, so a `handler` or `supplier` error that has issues has
an empty `model_message`. A refusal built with `fail` or `tool_error` has no
issues and keeps its model message.

Every stage leaves `model_message` empty when the caller cannot act on it. A
host can therefore use one rule: send `model_message` for `arguments`, and for
`unknown_tool`, `supplier` and `handler` when it is not empty. Report anything
else as a host failure. Both bundled examples, `tool_host.cpp` and
`tool_envelope.cpp`, route failures this way.

| Stage | What failed |
|---|---|
| `unknown_tool` | Name lookup in the set. |
| `arguments` | Parsing, decoding or checking the arguments. |
| `invalid_default` | Checking an initializer while decoding the arguments. |
| `supplier` | A context supplier returned a failure. |
| `handler` | The function or callable returned a failure. |
| `result_validation` | A constraint or validator rejected the return value. |
| `result_encoding` | Writing the return value as JSON failed. |
| `unspecified` | No stage was set, as for an ordinary `Error` built by hand. |

Only send `model_message` to the caller, and only when the host permits it.
`message` can include private details. For example, consider this tool.

```cpp
namespace notes {
[[= scrydantic::tool{"Read a note"}]]
scrydantic::Result<std::string> read(std::int32_t id) {
  if (id == 0) {
    return scrydantic::fail("no note has id 0", "notes table has no row 0");
  }
  return std::string{"\xC3"}; // a stored note cut off inside a character
}
}
```

```text
arguments     stage            model_message            message
{"id":"one"}  arguments        $.id must be an integer  $.id must be an integer
{"id":0}      handler          no note has id 0         notes table has no row 0
{"id":1}      result_encoding                           the value holds a string that is not valid UTF-8, so it cannot be JSON
```

Invalid defaults and result failures have no model message. A result that
breaks its own constraints has a host message with the path and reason,
for example `result $.guests must be at most 8`.

Exceptions thrown by tools or suppliers propagate through `invoke`. A host
can catch around the call and send a fixed failure message. Keep the text
of an exception in the log too.

```cpp
struct Reply { std::string text; bool is_error{}; };

Reply call(const scrydantic::BoundTool<>& tool, scrydantic::Json arguments) {
  scrydantic::Result<scrydantic::Json> result;
  try {
    result = tool.invoke(std::move(arguments));
  } catch (const std::exception& thrown) {
    // The tool threw. The log gets the exception's text, the model a fixed one.
    std::cerr << "tool threw: " << thrown.what() << '\n';
    return {.text = "the tool failed", .is_error = true};
  }
  if (result) {
    return {.text = result->text};
  }
  const scrydantic::Error& error = result.error();
  using scrydantic::ErrorStage;
  if (error.stage == ErrorStage::arguments) {
    return {.text = error.model_message, .is_error = true};
  }
  if ((error.stage == ErrorStage::supplier || error.stage == ErrorStage::handler) &&
      !error.model_message.empty()) {
    std::clog << "refused: " << error.message << '\n';
    return {.text = error.model_message, .is_error = true};
  }
  std::cerr << "tool failed: " << error.message << '\n';
  return {.text = "the tool failed", .is_error = true};
}
```

A tool may throw a type that does not derive from `std::exception`. A host that
runs tools it did not write adds `catch (...)`.

A custom raw handler that accepts a `JsonView` directly owns its failure
policy. Scrydantic can identify a text parse failure before calling it.
Once called, the handler chooses its own stage or leaves it `unspecified`.
`bind` and `bind_handler` assign the stages for their typed calls.

The new `Error` and `Issue` members have trailing defaults. Short aggregate
initializers still work. Update structured bindings that list every field
and rebuild consumers with the matching JSON library. Issue equality
compares the new fields too.

**Toolboxes.** `bind(std::shared_ptr<T>)` binds the tool member functions of
an object. Each handler keeps the object alive:

```cpp
class Counter {
public:
  [[= scrydantic::tool{"Increment the counter"}]] int increment() { return ++count_; }

private:
  int count_{};
};

auto counter_tools = scrydantic::bind(std::make_shared<Counter>());
```

**Call context.** To pass the host's own data to each call, such as the current
user, give the binding a context type. A tool takes it as a leading
`const Context&` parameter, which is not part of the input schema, and `invoke`
takes the context first:

```cpp
struct Session { std::string user; };

namespace session_tools {
[[= scrydantic::tool{"Say who is calling"}]]
std::string whoami(const Session& session) { return session.user; }
}

auto tools = scrydantic::bind<^^session_tools, Session>();
tools[0].invoke(Session{"ada"}, "{}"); // "ada"
```

A tool that needs one thing from the host does not have to take the whole
context. Specialize `scrydantic::supplier<Parameter, Context>` for each type
that the context can supply. A tool then takes a parameter of that type in any
position, and the host fills it in. A supplied parameter is not a member of the
argument object, so it is not in the schema and the model cannot set it:

```cpp
struct Desk {
  std::string user;
  const Database* database;
  std::stop_token stop;
};

template <> struct scrydantic::supplier<Database, Desk> {
  static const Database& supply(const Desk& desk) { return *desk.database; }
};

template <> struct scrydantic::supplier<std::stop_token, Desk> {
  static std::stop_token supply(const Desk& desk) { return desk.stop; }
};

namespace desk_tools {
[[= scrydantic::tool{"Export the report"}]]
Report export_report(std::string name, const Database& db, std::stop_token stop);
}

auto bound = scrydantic::bind<^^desk_tools, Desk>();
bound[0].input_schema.text;
// {"additionalProperties":false,"properties":{"name":{"type":"string"}},
//  "required":["name"],"type":"object"}
bound[0].invoke(desk, R"({"name":"q3"})");
// export_report("q3", *desk.database, desk.stop)
```

The parameter's type, without reference and cv-qualifiers, selects the
supplier. What `supply` returns initializes the parameter, as an argument
would. A reference is passed on. A value is kept until the tool returns, so the
tool can take it by value, by const reference, or by rvalue reference. Only a
reference that `supply` returns can fill a parameter that is taken by non-const
reference.

A supplier can refuse the call. If `supply` returns a `Result`, a failed one
ends the call with its `Error`, unchanged, and the tool does not run:

```cpp
struct Admin { std::string name; };

template <> struct scrydantic::supplier<Admin, Desk> {
  static scrydantic::Result<Admin> supply(const Desk& desk) {
    if (desk.user != "ada") {
      return scrydantic::fail("only an administrator may do this");
    }
    return Admin{desk.user};
  }
};

namespace desk_tools {
[[= scrydantic::tool{"Delete a report"}]]
void delete_report(std::string name, Admin admin);
}

auto rebound = scrydantic::bind<^^desk_tools, Desk>(); // delete_report too
rebound[1].invoke(Desk{.user = "bob"}, R"({"name":"q3"})")
    .error().model_message; // only an administrator may do this
```

Suppliers run in the order of their parameters, after the arguments have
decoded, and none runs after one has refused. A `Result` cannot hold a
reference. To fill a reference parameter, a supplier that can refuse returns a
`Result` of a `std::reference_wrapper`.

A supplied parameter is not an argument, so three things follow. A Scrydantic
annotation on it is a compile-time error. Its own default argument is never
used. It cannot follow a parameter that has a default argument and that the
model supplies, because a call that leaves that argument out can pass nothing
after it. This is also a compile-time error.

A binding without a context supplies nothing. There, the same parameter is an
argument, or a compile-time error if the codec cannot read its type. The
context itself is still taken only as the leading `const Context&`.

Declare each specialization next to its parameter type or its context type, so
that every binding of that pair sees it. C++ does not allow a specialization
that some uses see and others do not, and a compiler does not have to report
it.

**Dispatching by name.** `ToolSet<Context>::make(first, ...)` accepts one or more
bound tools, vectors of tools, or a mix. For example, a host can combine a
single `make_tool` result with a namespace by calling
`ToolSet<>::make(std::move(single), scrydantic::bind<^^weather>())`.
The set preserves listing order and checks every name and handler across
all groups. It fails if two tools share a name or if one has no handler.
A name the set does not hold gets a refusal that lists the names it does, which
`unknown_tool_error(name, known)` builds for a host that keeps its own table:

```cpp
auto set = scrydantic::ToolSet<>::make(scrydantic::bind<^^weather>());
set->invoke("forecast", R"({"city":"Oslo","days":2})");
set->invoke("fly", "{}").error().model_message;
// unknown tool "fly"; known tools: forecast

set->find("forecast")->description; // Get the forecast for a city
set->tools();                       // every tool, in the order given, to list
```

A set does not change once it is made. To add or remove tools, take them back
with `release()`, which leaves the set empty, and make a new set from them.

**Parsed arguments.** The [tool envelope example](../examples/tool_envelope.cpp)
checks the message, name and arguments before invoking a tool. It handles a
missing name, malformed input, refusal, success and host-only failures.
For a host with a validated set named `tools`, the core of the dispatch is

```cpp
auto message = scrydantic::JsonView::parse(text);
if (message && message->kind() == scrydantic::JsonKind::object) {
  auto name = message->find("name");
  auto args = message->find("arguments");
  if (name && name->string() && args && args->kind() == scrydantic::JsonKind::object) {
    auto answer = tools.invoke(*name->string(), *args);
    // Handle the result here.
  }
}
```

A `JsonView` keeps its document alive. Strings read through it borrow
storage from that document, so keep a view alive while using the name.
Passing the arguments subtree directly avoids writing it out and parsing
it again. If all you receive is argument text, pass that text to `invoke`.
Typed bindings borrow it while decoding and pass owning values to the
callable. A custom handler taking a `JsonView` can keep a copy of that view,
even when the caller supplied temporary text.

A view goes wherever `invoke` takes a `Json`: after the context if there is
one, in a `ToolSet`, and in a `bind_handler` handler. Both calls return the same
result for the same arguments. Only a text call can fail with `tool arguments
are not valid JSON`, because a view is JSON already. A view of something that is
not an object fails as its text does:

```cpp
auto list = scrydantic::JsonView::parse(R"(["Oslo",2])");
set->invoke("forecast", *list).error().model_message; // $ must be an object
```

Calling a tool does not change the set either. A handler can be called through
a `const` reference, so a `const` set, or a `const` vector of bound tools, can
serve calls, and several threads can share one. Concurrent calls are then as
safe as the tools' own code: a toolbox whose tools change it needs its own lock.

**Without annotations.** `bind_handler<Args>(callable)` turns any callable
that takes an `Args` aggregate into a handler, with `input_schema_v<Args>` as
its schema. The handler calls it as `const`, so a `mutable` lambda, or a functor
whose `operator()` is not `const`, is a compile error. Keep state that calls
change outside the callable, in a toolbox or behind a pointer it captures:

```cpp
struct Ticket { std::string title; };

auto next_id = std::make_shared<std::atomic<std::int64_t>>(1);
const auto open_ticket = scrydantic::bind_handler<Ticket>(
    [next_id](Ticket) { return next_id->fetch_add(1); });
open_ticket(R"({"title":"Fix the lamp"})")->text; // 1
open_ticket(R"({"title":"Oil the door"})")->text; // 2
```

`make_tool` returns a `BoundTool` with both schemas inferred. As with a
reflected function, `void` and `Status` omit the output schema and `Result<T>`
uses the schema of `T`. Pass context and decode options as for `bind_handler`.

```cpp
auto tool = scrydantic::make_tool<Ticket>("open_ticket", "Open a ticket",
    [next_id](Ticket) { return next_id->fetch_add(1); });
```

`invoke` also takes a callable of your own that reads the JSON itself and
returns a `Result<Json>`. Write it to take a `const JsonView&`, and it is given
the view of a view call and the parsed text of a text call. A callable that
takes `Json` still works. It is given a text call's text as it was passed, not
parsed and not checked, and for a view call the text the view was parsed
from, which `source()` gives, copied once per call:

```cpp
tool.invoke = [](const scrydantic::JsonView& arguments)
    -> scrydantic::Result<scrydantic::Json> {
  return scrydantic::Json{.text = std::to_string(arguments.size())};
};
tool.invoke(R"({"title":"Fix the lamp"})")->text; // 1
```

**Without handlers.** `describe<^^ns>()`, or `describe<Toolbox>()` for a
class, returns each tool's name, description, title, deprecation flag and
two schemas as compile-time constants for a manifest that needs no handlers. A
descriptor's `output_schema` is a `std::string_view`, empty for a tool that
returns no value:

```cpp
static constexpr auto described = scrydantic::describe<^^weather>();
static_assert(described[0].output_schema == scrydantic::schema_v<Reading>);
```

**Without `tool`.** To call any function with JSON arguments and keep its typed
result, see [For library authors](#for-library-authors).

## Working with raw JSON

- `Json` holds JSON text in its `text` member. Making one does not parse it.
- `JsonView::parse(text)` returns a read-only view. The document holds its own
  copy of the parsed text. `source()` returns the original slice of the input
  without surrounding whitespace. `to_json()` writes canonical JSON.
  `depth()` counts nested arrays and objects, up to `max_json_depth`.
- `kind()` tells you which representation the parser chose. You can also ask
  `is_null()`, `is_bool()`, `is_integer()`, `is_number()`, `is_string()`,
  `is_array()`, or `is_object()`. `empty()` is true for null, an empty string,
  an empty array or an empty object. Both `0` and `false` are nonempty.
- `boolean()`, `string()` and `number()` read values of the corresponding kind.
  `is_number()` and `number()` include integers. `is_integer()` includes both
  negative whole numbers (`signed_integer()`) and non-negative whole numbers
  (`unsigned_integer()`). `integer()` reads either kind if it fits in
  `std::int64_t`. The spellings `-0`, `1.0` and `1e2` parse as doubles.
- `==` compares values recursively. Array order matters. Objects compare by
  their decoded keys and final values. Numerically equal values like `-0` and
  `0`, or `1` and `1.0`, compare equal without rounding large integers to doubles.
- `elements()` visits array elements in order. `members()` visits object
  members in sorted key order. Both give an empty range on the wrong kind.

  ```cpp
  auto view = scrydantic::JsonView::parse(R"({"b":[-2],"a":[5]})");
  for (auto [key, values] : view->members()) { // "a", then "b"
    for (auto value : values.elements()) {
      auto number = value.integer();          // 5, then -2
    }
  }
  ```

  A range obtained from a `JsonView` keeps the document alive even when the
  original view goes away. Each `JsonRef`, key, string and nested range obtained
  from a `JsonRef` borrows the document. Keep an owning view or the outer range
  alive while using them.
- To keep a child independently, call `at(index)`, `find(key)`, `value_at(index)`
  or `at_pointer(pointer)` on a `JsonView`. Each returns an optional `JsonView`.
  `key_at(index)` reads the key at the same sorted index as `value_at(index)`.
  `at_pointer` accepts the RFC 6901 strings produced by `json_pointer`.
  The empty string selects the root, `/` selects an empty key, and `/a~1b/~0/0`
  selects the first element under keys `a/b` and `~`. Malformed pointers,
  missing values and array indexes like `01` or `-` return `std::nullopt`.
- `view->to_pretty_json()` and `encode_pretty(value)` add line breaks and two
  spaces per level to canonical output. Pass an indentation width such as
  `view->to_pretty_json(4)` or `encode_pretty(value, 4)` to change the spacing.
  Zero keeps the line breaks. Keys, numbers and string escapes have the same
  spelling as in `to_json()` and `encode()`.
- `compact_json(text)` returns `text` without the whitespace between its
  tokens, keeping key order, duplicate members, string escapes, and number
  spellings as written, or `std::nullopt` when `text` is not exactly one JSON
  value. It is `constexpr` and accepts the same inputs as default parsing and
  `is_valid_json`.
- `is_valid_json(text)` checks text without allocating or building a document.
  It and `compact_json` check the JSON grammar and accept repeated keys.
- `escape_json_string(text)` and `format_json_number(value)` spell a string or
  a number exactly as the encoder does, for JSON built by hand.

## Field visitation and metadata

- `keys_v<T>` lists the JSON keys of an aggregate, in encoded order, and
  `tags_v<V>` lists the tags of a variant whose alternatives all carry one.
- `fields_v<T>` lists the aggregate's fields in the order of `keys_v<T>`. Each
  is a `FieldDescriptor` with the field's `key`, its `description`, whether it
  is `required`, and its `schema`.
- `field_members_v<T>` is the reflection of the data member behind each field,
  in the same order, for compile-time code that splices a member's type or
  reads annotations of its own.
- `declaration_order_v<T>` gives the indexes into `keys_v<T>`, `fields_v<T>`,
  and `field_members_v<T>` in C++ declaration order, with each `flatten` member
  replaced in place by its own fields.
- `enumerators_v<E>` lists the JSON names of an enum's enumerators, in
  declaration order.
- `enumerator_named<E>(name)` returns the enumerator whose JSON name is `name`
  as a `std::optional<E>`, or empty when none matches: what `decode<E>()`
  accepts, without the JSON string around it. It is `constexpr` and matches
  exact, case-sensitive names.
- `enumerator_name(value)` returns the JSON name of an enumerator as a
  `constexpr` `std::string_view` into static storage, or empty for a value that
  is not a declared enumerator: what `encode()` writes for it, without the
  quotes.

These lists hold what the codec and the schema already use, so a help text, a
form, or a table built from them follows `name`, `rename_all`, `skip_null`,
`flatten`, and default member initializers without restating them. For the
`Booking` of [Constraints and validators](#constraints-and-validators):

```cpp
for (const scrydantic::FieldDescriptor& field : scrydantic::fields_v<Booking>) {
  std::cout << field.key << (field.required ? " (required) " : " ") << field.schema
            << '\n';
}
// city (required) {"type":"string"}
// guests (required) {"maximum":8,"minimum":1,"type":"integer"}
// note {"default":"","maxLength":200,"type":"string"}
```

With an object in hand, `for_each_field` visits each descriptor and a const
reference to the actual member in C++ declaration order. A flattened member
expands in place. Even an empty optional with `skip_null` gets a visit.

```cpp
const Booking booking{.city = "Oslo", .guests = 2};
scrydantic::for_each_field(booking, [](const auto& field, const auto& value) {
  std::println("{} = {}", field.key, value);
});
```

When you only need the final JSON keys and member references,
`for_each_key_value` skips generating field descriptions and schemas. It
visits in the same declaration order, including empty optionals. Use
`keys_v<T>` for just the names in encoded order.

```cpp
Booking draft{.city = "Oslo", .guests = 2};
scrydantic::for_each_key_value(draft, [](std::string_view key, auto& value) {
  if constexpr (std::same_as<decltype(value), std::string&>) {
    if (key == "city") value = "Lima";
  }
});
auto status = scrydantic::validate(draft);
```

A writable lvalue gives `for_each_key_value` direct access to its writable
members. Pass a const object or `std::as_const(draft)` to read only. The
visitor does no validation, so check the edited object with `validate`.
With either visitor, keys have static storage and the member references
last only as long as the members they refer to.

Without an object, use `declaration_order_v<T>` to look up descriptors at
run time or inspect member types with `template for`.

```cpp
for (const std::size_t index : scrydantic::declaration_order_v<Booking>) {
  std::println("{}", scrydantic::fields_v<Booking>[index].key);
}

template for (constexpr std::size_t index :
              scrydantic::declaration_order_v<Booking>) {
  constexpr std::meta::info member = scrydantic::field_members_v<Booking>[index];
  using Member = typename[:std::meta::type_of(member):];
  // ...
}
```

A field's `schema` is the text under its key in `schema_v<T>`. Where the
member's type contains itself, that text holds a `$ref`, which resolves against
`schema_v<T>` and not on its own. A type that can be encoded but has no schema,
such as one with a `std::string_view` member, has fields with an empty `schema`.

## Compile-time errors

A type that Scrydantic cannot handle fails with one `static_assert` that names
the member and the reason, rather than pages of template errors. For example,
encoding an `int*` says:

```text
int* does not satisfy scrydantic::Encodable: int* is not a supported reflected value
```

The concepts `SupportedValue`, `Encodable`, `Decodable`, `ToolArguments`,
`ToolHandlerFor`, and `Toolbox` test the same rules without failing. If you
write a library on top of Scrydantic, `<scrydantic/diagnostics.hpp>` gives you
the reason as text, such as `encodable_diagnostic<T>()`, so that your own
functions can fail the same way.

## For library authors

A library on top of Scrydantic may call functions with JSON arguments by rules
of its own. A command, a route, or a remote procedure is not a tool with a
description for a model, and what it returns may not become JSON at all. The
steps that `bind` is made of are public for this, and none of them needs a
`tool` annotation:

- `arguments_t<^^fn>` is the argument object of a function, formed from its
  parameters as **Parameters** describes for a tool. It is an ordinary reflected
  type: `input_schema_v` gives its schema, `decode` reads it, and `keys_v`
  lists its keys. A member carries every annotation of its parameter, your
  own included. The member of a parameter with a default argument is a
  `std::optional` of the parameter's type, which is empty when the input left
  the member out.
- `fields_v<arguments_t<^^fn>>` lists the function's parameters: each one's
  key, its description, whether a call must give it, and its schema.
  `field_members_v` gives the member behind each, to read your own annotations
  from, and `declaration_order_v<arguments_t<^^fn>>` visits them in parameter
  order.
- `apply<^^fn>(std::move(arguments))` calls the function with that object and
  returns exactly what the function returns: any type, including `void`, a
  reference, a `Result`, and a type that Scrydantic cannot encode. Nothing
  checks that value. If your library publishes a schema for it, `validate`
  holds it to that schema's constraints before you encode it. `apply` leaves
  out the arguments from the first empty optional member on, so the function's
  default arguments apply to them.
- `arguments_diagnostic<^^fn>("mylib::add")` is the reason that a function's
  parameters cannot form an argument object, as text that starts with the name
  of your own function. It is empty when they can.
- `member_call_diagnostic<^^fn, Object>("mylib::add")` is the reason that
  `apply` cannot call a function on an `Object` (`const` for a const object),
  or without one when `Object` is `void`: access, `const` and `&&`
  qualification, explicit object parameters, and inheritance, under the name
  of your own function. It is empty when `apply` can call it so, and says
  nothing of the function's parameters, return type, or annotations. `apply`
  and `try_apply` fail to compile with this reason when they cannot.
- `annotated_functions_of(^^scope, ^^annotation)` lists the functions of a
  namespace or a class that carry your own annotation, in declaration order.

Here a small library runs a function as a command. It reads the schema at
compile time, decodes the arguments from a `JsonView`, calls the function, and
gets its typed result, a duration, which it prints in its own way:

```cpp
namespace shell {

struct command {}; // this library's own annotation

template <std::meta::info Function,
          typename Binding = typename[:scrydantic::binding_of(Function, ^^void):]>
std::string run(const scrydantic::JsonView& input) {
  constexpr std::string_view problem =
      scrydantic::arguments_diagnostic<Function>("shell::run");
  static_assert(problem.empty(), problem);
  if constexpr (!problem.empty()) {
    return {};
  } else {
    using Arguments = scrydantic::arguments_t<Function, void, Binding>;
    static constexpr std::string_view schema = scrydantic::input_schema_v<Arguments>;

    auto arguments = scrydantic::decode<Arguments>(input);
    if (!arguments) {
      return arguments.error().message + "; expected " + std::string{schema};
    }
    const std::chrono::seconds left =
        scrydantic::apply<Function, void, Binding>(std::move(*arguments));
    return std::to_string(left.count()) + " s";
  }
}

} // namespace shell

namespace timers {
[[= shell::command{}]]
std::chrono::seconds remaining(std::string name, std::int32_t laps);

[[= shell::command{}]]
std::chrono::seconds snooze();
}

const auto input = scrydantic::JsonView::parse(R"({"name":"tea","laps":2})");
shell::run<^^timers::remaining>(*input); // 180 s

const auto short_input = scrydantic::JsonView::parse(R"({"name":"tea"})");
shell::run<^^timers::remaining>(*short_input);
// $.laps is a required member; expected {"additionalProperties":false,
//  "properties":{"laps":{"type":"integer"},
//                "name":{"type":"string"}},
//  "required":["laps","name"],"type":"object"}
```

A function that cannot be bound fails once, under the library's name:

```text
shell::run<^^timers::reset>(): timers::reset has parameter `clock`: timers::Clock* is not a supported reflected value
```

**The `Binding` parameter.** A function's parameter names, their annotations,
and their default arguments come from the declarations that the calling
translation unit has seen, and `binding_of` records them in a type.
`arguments_t` and `apply` take that type as the template parameter after the
context, and compute it by default. A template of your own, like `run` above,
must compute the same default on its own parameter list and pass it on. Then
two translation units that declare one function differently, with other
parameter names or annotations, or with a default argument that only one of
them sees, each get their own code. `bind` has a `Tools` parameter for the same
reason, with `tools_of` and `toolbox_tools_of` as its defaults.

**Context and objects.** A call context is the second template argument, as
for `bind`, and goes first in the call. A non-static member function is called
on an object, which goes before the context. An explicit object parameter is
initialized from that object:

```cpp
scrydantic::apply<^^greet, Session>(session, std::move(*arguments));
scrydantic::apply<^^Timer::lap, Session>(timer, session, std::move(*arguments));
```

**Supplied parameters.** `arguments_t` leaves out the parameters that the
context supplies, as **Call context** describes, and `apply` fills them in.
`apply` returns exactly what the function returns, so it cannot report a
supplier that refuses. It does not compile for a function with a parameter
whose supplier returns a `Result`. Call `try_apply` for such a function, or for
every function. It takes what `apply` takes and returns a `Result`. The
`Result` holds what the function returned, or it failed with the supplier's
`Error` and the function did not run:

```cpp
auto deleted = scrydantic::try_apply<^^desk_tools::delete_report, Desk>(
    desk, std::move(*arguments));
if (!deleted) { /* deleted.error() is the supplier's refusal */ }
```

A function that returns `void` gives a `Status`. A function that returns a
`Result` gives a `Result` of that `Result`, which keeps the function's failure
apart from the supplier's. A function that returns an lvalue reference gives a
`Result` of a `std::reference_wrapper`.

**Encoding a completed call.** A custom executor can use
`encode_tool_result(value)` on a returned value, `Result<T>` or `Status`.
For a successful `void` call, use `encode_tool_result()`. The result is a
`Result<Json>` with the same validation, verbatim JSON handling and failure
stages as a bound tool. Acknowledgments are `{}`. Keep argument and supplier
failures separate. With `try_apply`, check the outer result first.

```cpp
// A function returning T or Result<T>.
auto applied = scrydantic::try_apply<Function, Context>(context, std::move(args));
if (!applied) {
  return std::unexpected(std::move(applied.error())); // supplier
}
return scrydantic::encode_tool_result(std::move(*applied));
```

**Finding your functions.** `annotated_functions_of` is the walk that `bind`
finds tools with. It skips the templates and namespace aliases in a namespace,
on which `std::meta::annotations_of` throws:

```cpp
template for (constexpr auto function : std::define_static_array(
                  scrydantic::annotated_functions_of(^^timers, ^^shell::command))) {
  std::cout << std::meta::identifier_of(function) << ' '
            << scrydantic::keys_v<scrydantic::arguments_t<function>>.size() << '\n';
}
// remaining 2
// snooze 0
```
