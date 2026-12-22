# schema-cpp guide

Everything is in `<schemacpp/schemacpp.hpp>`, in the `schemacpp` namespace
(or `<schemacpp/json.hpp>` for the C++23 JSON core alone). All annotations also
live in `inline namespace annotations`, so you can write either
`schemacpp::range{...}` or `using namespace schemacpp::annotations;` to use
unqualified annotations without pulling the rest of `schemacpp` into scope.
Examples below use qualified names so each snippet stands on its own.

- [Models](#models)
- [Adapting a domain type](#adapting-a-domain-type)
- [Annotations](#annotations)
- [Schemas](#schemas)
- [Strict schemas](#strict-schemas)
- [Encoding](#encoding)
- [Decoding and errors](#decoding-and-errors)
- [Constraints and validators](#constraints-and-validators)
- [Partial updates](#partial-updates)
- [Tools](#tools)
- [Working with raw JSON](#working-with-raw-json)
- [Field visitation and metadata](#field-visitation-and-metadata)
- [Compile-time errors](#compile-time-errors)
- [For library authors](#for-library-authors)
- [Upgrading from 0.11](#upgrading-from-011)

## Models

A model is a plain aggregate: a struct with public, named members and no
constructors of its own. Its members can be any of these types:

| C++ type | JSON |
|---|---|
| `bool` | `true` or `false` |
| integers, such as `int` or `std::uint64_t` | an integer within the type's range |
| `float`, `double` | a finite number |
| `std::string` | a string |
| `std::vector<std::byte>` | a standard RFC 4648 padded base64 string (`"contentEncoding":"base64"`) |
| `schemacpp::literal<Value>` | a fixed string, integer or boolean |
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
| `schemacpp::Json` | any JSON value, held as its source text by default |
| `schemacpp::JsonObject`, `schemacpp::JsonArray` | a JSON object or array, held as its source text by default |

`std::int8_t` and `std::uint8_t` are character types in C++, so they are
rejected. Use `std::int16_t`. `char` and the other character types are rejected
too. Encoding also accepts `std::string_view`, `std::span<T>`,
`std::span<const T>`, and reference members. These borrow data for the
duration of the call. They have no schema and decoding cannot fill them.
A span of either fixed or dynamic extent encodes as an array without copying
its elements into an owning container, except `std::span<const std::byte>` and
`std::span<std::byte>`, which encode as a base64 string.

**Binary data.** Use `std::vector<std::byte>` for raw bytes (images, audio,
hashes, keys) and `std::string` for UTF-8 text. `std::vector<std::byte>`
encodes with the standard RFC 4648 alphabet and `=` padding, emits
`{"contentEncoding":"base64","type":"string"}`, and accepts
`keyword_string{"contentMediaType", "..."}` for a MIME type. Decoding is strict:
non-strings report `wrong_type`, and characters outside `A-Za-z0-9+/`, missing
or misplaced `=` padding, impossible lengths, or non-zero trailing pad bits
report `violated_constraint` at the member's path. Neither `length` (which
counts UTF-8 code points on `std::string` and emits `minLength`/`maxLength` on
encoded characters) nor `items` (which applies to JSON arrays) applies to
`std::vector<std::byte>`; use `schemacpp::check<&fn>` to bound the decoded byte
count. The same `constexpr` codec is available in `<schemacpp/json.hpp>` as
`encode_base64` and `decode_base64`.

By default, a decoded `Json` member holds the value's original text
without surrounding whitespace. Key order, internal whitespace, duplicate keys,
string escapes, and full number spellings all survive decoding:

```cpp
struct Message {
  schemacpp::Json payload;
};

const char* input =
    R"({"payload": {"id":123456789012345678901234,"b":1,"a":2.50} })";
auto message = schemacpp::decode<Message>(input);
// message->payload.text:
//   {"id":123456789012345678901234,"b":1,"a":2.50}
```

To forward that payload byte for byte, use
[`schemacpp::encode(*message, {.json = schemacpp::JsonSpelling::verbatim})`](#encoding).
For storage, you can instead set
[`DecodeOptions{.canonicalize_json = true}`](#decoding-and-errors) when reading
the message. A verbatim write then copies the canonical text. It cannot
restore the original key order or lost digits.

Use `schemacpp::JsonObject` or `schemacpp::JsonArray` when an opaque value must
be a JSON object (such as a schema or `_meta` bag) or array while keeping raw
JSON text behavior. They emit `{"type":"object"}` and `{"type":"array"}`,
default to `"{}"` and `"[]"`, report other JSON kinds (including `null`) as
`wrong_type` issues during `decode` and `validate` (while `encode` rejects them
with a path-qualified error message), and work in containers, optionals,
`std::variant`, patches, and tools. Primitive kinds already have native C++ types (`bool`, integers,
`double`, `std::string`, `literal`).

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
To read a complete snapshot, set
[`DecodeOptions{.require_all_members = true}`](#decoding-and-errors).
The input must then include `unit` even when its value is `"celsius"`.

**Literal values.** `literal<Value>` is a stateless fixed-value field (integer,
boolean, or UTF-8 string exposed via `literal::value`) that emits `"const"` in
schemas and requires an exact match on decode. With a default initializer it
may be omitted; without one it is required. A value of another JSON type is a
`wrong_type` issue and any other value a `violated_constraint`. A variant
counts a literal as its JSON kind: in `std::variant<literal<2>, double>`, any
number other than `2` decodes as the `double`.

```cpp
struct Envelope {
  schemacpp::literal<"2.0"> jsonrpc;
  schemacpp::literal<2> revision{};
};
```

**Sets and tuples.** `std::set` and `std::unordered_set` emit
`"uniqueItems":true`, reject duplicate inputs at the offending index (including
after coercion), and support `items` bounds. Encoding sorts scalars by value
and other elements by their JSON bytes (failing if two distinct C++ values
encode identically). Standard C++ ordering/hash requirements apply to element
types, including adapted types. Floating-point sets compare by value, as
`uniqueItems` does, so `-0` and `0` are duplicates even under a comparison
that tells them apart.

`std::pair` and `std::tuple` emit JSON Schema 2020-12 `prefixItems` with
`items: false` and exact `minItems`/`maxItems` (omitting `prefixItems` for an
empty tuple). Wrong lengths report at the array; element issues report by index.

**Maps.** Use a map when the input supplies the keys.

```cpp
struct Scores {
  std::map<std::string, int> by_player;
};

Scores scores{.by_player = {{"zed", 1}, {"amy", 2}}};
auto encoded = schemacpp::encode(scores);
// encoded->text:
//   {"by_player":{"amy":2,"zed":1}}

const char* invalid = R"({"by_player":{"amy":"two","a b":1.5}})";
auto decoded = schemacpp::decode<Scores>(invalid);
// decoded.error().message:
//   $.by_player["a b"] must be an integer
//   $.by_player.amy must be an integer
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
  [[= schemacpp::properties{.min = 1, .max = 8}]]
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

Specialize `schemacpp::adapter<T>` for a non-aggregate class with its own
invariants or private constructor. Define the specialization in a shared header
visible to all translation units before first use, with a complete unqualified
`wire_type` (`SupportedValue`) and static `from_wire` / `to_wire` functions:

```cpp
struct [[= schemacpp::transparent]] ProductCode {
  [[= schemacpp::length{.min = 5, .max = 16}]]
  std::string text;
};

template <> struct schemacpp::adapter<ProductId> {
  using wire_type = ProductCode;

  static schemacpp::Result<ProductId> from_wire(ProductCode code) {
    auto id = ProductId::parse(std::move(code.text));
    if (!id) {
      return schemacpp::fail("must start with sku-");
    }
    return std::move(*id);
  }

  static schemacpp::Result<ProductCode> to_wire(const ProductId& id) {
    return ProductCode{id.text()};
  }
};
```

- **Schema & constraints:** `schema_v<T>` matches `schema_v<wire_type>`. Put
  representation constraints on `wire_type`; member `check` runs on the adapted
  value after conversion. Schema defaults are not generated through adapters.
- **Decode / encode / validate:** Decoding decodes and checks `wire_type`, then
  calls `from_wire` (refusals become `failed_check` at the current path).
  Encoding calls `to_wire` and writes using the requested spelling. `validate`
  converts via `to_wire` too and validates `wire_type`, so keep `to_wire`
  deterministic and side-effect-free.
- **Type rules:** Adapters cannot override built-in types, aggregates, enums,
  or transparent wrappers, and cycles are rejected. Decoded domain types must
  be move-constructible and move-assignable (they need not be
  default-constructible at the root or in containers, though an enclosing
  aggregate still needs a default constructor via member initializers or
  `std::optional`). Wrapping a nullable `wire_type` in `std::optional` is
  rejected as ambiguous.
- **Patches:** an adapted field makes its model checked, so `apply_patch`
  validates a copy and needs a copy-constructible model (a move-only domain
  type is a compile-time diagnostic there).

## Annotations

Annotations are C++26 attributes of the form `[[= value]]`. A member or a
function takes them before its declaration (conventionally on the line above,
like a decorator). A class takes them between `struct` and its name:
`struct [[= schemacpp::skip_null]] Profile { ... };`. Annotation text used in
schemas and tool descriptions must be valid UTF-8.

Every annotation type and constant lives in `schemacpp::annotations` (an inline
namespace inside `schemacpp`), so you can opt into unqualified annotations in
model definitions without importing `encode`, `decode`, or other library names:

```cpp
using namespace schemacpp::annotations;

struct [[= skip_null]] Profile {
  [[= name{"display_name"}]]
  std::string display;

  std::optional<std::string> email; // omitted when empty

  [[= emit_null]]
  std::optional<std::string> phone; // null when empty
};
```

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

`clang-format` does not know annotations, and may break a line between one and what it
annotates. Put `// clang-format off` and `// clang-format on` around declarations with
long ones.

`description_of<text>()` builds a description from a namespace-scope
`constexpr std::string_view`, for text you keep in one place.

```cpp
struct [[= schemacpp::skip_null]] Profile {
  [[= schemacpp::name{"display_name"}]]
  std::string name;

  std::optional<std::string> email; // omitted when empty

  [[= schemacpp::emit_null]]
  std::optional<std::string> phone; // null when empty
};

Profile profile{.name = "Ada"};
auto encoded = schemacpp::encode(profile);
// encoded->text:
//   {"display_name":"Ada","phone":null}
```

**Internal state.** Use `skip` for a cache, resource handle or other local
state. Its type need not support JSON. Give the member an initializer and
keep other schema-cpp annotations off that member.

```cpp
struct Session {
  std::string user;

  [[= schemacpp::skip]]
  std::chrono::steady_clock::time_point last_seen{};
};
```

Decoding keeps the initializer. The member has no JSON key, schema entry,
field descriptor or generated patch member. Both `diff` and `apply_patch`
leave it alone. A matching key in the input follows the model's policy for
unknown keys. Class validators still receive the entire object. Decoding still
constructs the member, so a skipped `std::indirect` of its own class is a
compile-time error; wrap it in `std::optional`.

**Extension properties.** Use `extra` to keep properties that a newer
producer added. The map holds exactly the unknown keys in the input, replacing
any initializer. Editing a known field preserves them.

```cpp
struct Record {
  int id;

  [[= schemacpp::extra]]
  std::map<std::string, schemacpp::Json> extensions;
};

const char* input = R"({"z":[ 1 ],"id":5,"a":true})";
auto decoded = schemacpp::decode<Record>(input);

Record record = *decoded;
record.id = 6;

auto encoded = schemacpp::encode(record);
// encoded->text:
//   {"a":true,"id":6,"z":[1]}
```

Use `std::map<std::string, T>`, `std::flat_map<std::string, T>` or
`std::unordered_map<std::string, T>`.
The schema uses the schema of `T` for `additionalProperties`, and
`propertyNames` excludes any input aliases of the declared fields. With
`schemacpp::Json` that allows any JSON value, and `encode` keeps the original
spelling of each captured value, but for its whitespace. With a typed model, decoding and
`validate` report its errors at the extension key, such as `$.quota.limit`.
Decoding fails if the map treats two distinct property names as equal.

An object can have one `extra` map across all flattened members. Keep other
schema-cpp annotations off the map and omit `ignore_unknown` on the object.
Encoding combines the declared and dynamic keys in sorted order. A dynamic key
that matches a declared name, input alias or active variant tag fails encoding,
even if `skip_null` would omit that field. Field visitors and descriptors
cover the declared keys. Visit the map directly for extensions.

**Naming rules.** Where the JSON spells its keys in another convention than
the C++ does, `rename_all` on the class derives every key from the member's
identifier, and only the exceptions need a `name`:

```cpp
struct [[= schemacpp::rename_all{schemacpp::camel_case}]] Tool {
  std::string name;
  schemacpp::Json input_schema;        // "inputSchema"
  std::optional<bool> read_only_hint;  // "readOnlyHint"

  [[= schemacpp::name{"_meta"}]]
  schemacpp::Json meta;                // a name still wins
};

Tool tool{
    .name = "search",
    .input_schema = {"{}"},
    .read_only_hint = true,
    .meta = {"{}"},
};
auto encoded = schemacpp::encode(tool);
// encoded->text:
//   {"_meta":{},"inputSchema":{},"name":"search","readOnlyHint":true}

const char* wrong_case =
    R"({"_meta":{},"input_schema":{},"name":"search","readOnlyHint":true})";
auto decoded = schemacpp::decode<Tool>(wrong_case);
// decoded.error().model_message:
//   $ contains unknown member "input_schema"
//   $.inputSchema is a required member
```

The derived key is the member's canonical key in the schema, encoded JSON and
`keys_v`. On a scoped enum the same annotation derives the enumerators' strings.

```cpp
enum class [[= schemacpp::rename_all{schemacpp::screaming_snake_case}]] Level {
  low_water,
  high_water,
  off,
};

schemacpp::schema_v<Level>;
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
  [[= schemacpp::alias{"userName"}, = schemacpp::alias{"login"}]]
  std::string username;
};

auto user = schemacpp::decode<User>(R"({"userName":"Ada"})");
auto encoded = schemacpp::encode(*user);
// encoded->text:
//   {"username":"Ada"}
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
  public_ [[= schemacpp::name{"public"}]],
  private_ [[= schemacpp::name{"private"}]],
  internal,
};

struct Post {
  Visibility visibility;
};

constexpr auto schema = schemacpp::schema_v<Visibility>;
// {"enum":["public","private","internal"],"type":"string"}

Post post{.visibility = Visibility::public_};
auto encoded = schemacpp::encode(post);
// encoded->text:
//   {"visibility":"public"}

auto decoded = schemacpp::decode<Post>(R"({"visibility":"public_"})");
// decoded.error().model_message:
//   $.visibility must be one of: public, private, internal
```

An enum with one enumerator is a constant:
`enum class Version { v2 [[= schemacpp::name{"2.0"}]] };` has the schema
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
  value1 [[= schemacpp::title{"First option"}]],
  value2 [[= schemacpp::title{"Second option"}]],
};

struct Choice {
  Option one;
  std::vector<Option> many;
};

schemacpp::schema_v<Choice>;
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
and at most one `title`, and `name` and `title` are the only schema-cpp
annotations an enumerator takes; any other mistake is a compile-time error. The
enum itself takes `rename_all` and the annotations that describe its schema
(`description`, `title`, `format`, `deprecated`, `keyword`, `keyword_string`).
Any other schema-cpp annotation on an enum, such as `transparent` or `tag`, is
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
struct Item {
  std::string name;
};

struct Request {
  std::variant<std::int64_t, std::string> id;   // 7 or "abc"
  std::variant<Item, std::vector<Item>> items;  // one item or a list of them
};

Request request{
    .id = "abc",
    .items = Item{.name = "pen"},
};
auto encoded = schemacpp::encode(request);
// encoded->text:
//   {"id":"abc","items":{"name":"pen"}}

schemacpp::schema_v<Request>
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
struct [[= schemacpp::tag{"circle"}]] Circle {
  double radius;
};

struct [[= schemacpp::tag{"square"}]] Square {
  double side;
};

using Shape = std::variant<Circle, Square>;

Shape shape = Circle{.radius = 1.5};
auto encoded = schemacpp::encode(shape);
// encoded->text:
//   {"radius":1.5,"type":"circle"}

using Label = std::variant<std::monostate, std::string, Circle, Square>;
// Label{}                   encodes as null
// Label{"unit"}             encodes as "unit"
// Label{Square{.side = 2}}  encodes as {"side":2,"type":"square"}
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
struct [[= schemacpp::tag{"form"},
         = schemacpp::tag_key{"mode"},
         = schemacpp::default_tag]] FormRequest {
  std::string message;
};

struct [[= schemacpp::tag{"url"},
         = schemacpp::tag_key{"mode"}]] UrlRequest {
  std::string message;
  std::string url;
};

using InputRequest = std::variant<FormRequest, UrlRequest>;

InputRequest request = FormRequest{.message = "Name?"};
auto encoded = schemacpp::encode(request);
// encoded->text:
//   {"message":"Name?","mode":"form"}

// {"message":"hi"}               decodes as a FormRequest
// {"message":"hi","mode":"fax"}  fails: $.mode must be one of: form, url

schemacpp::schema_v<InputRequest>
// {"anyOf":[
//   {"additionalProperties":false,
//    "properties":{"mode":{"enum":["form"],"type":"string"},
//                  "message":{"type":"string"}},
//    "required":["message"],"type":"object"},
//   {"additionalProperties":false,
//    "properties":{"mode":{"enum":["url"],"type":"string"},
//                  "message":{"type":"string"},
//                  "url":{"type":"string"}},
//    "required":["mode","message","url"],"type":"object"}]}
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
struct Tool {
  std::string name;
};

struct Page {
  std::optional<std::string> next_cursor;
};

struct ToolList {
  std::vector<Tool> tools;

  [[= schemacpp::flatten]]
  Page page;
};

ToolList list{
    .tools = {Tool{.name = "search"}},
    .page = Page{.next_cursor = "abc"},
};
auto encoded = schemacpp::encode(list);
// encoded->text:
//   {"next_cursor":"abc","tools":[{"name":"search"}]}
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
`std::indirect` of one. It has no key, value or schema node of its own, so it
cannot carry other schema-cpp annotations such as `name`, `title`, a keyword,
`check` or `default_on_error`; annotate the flattened class or its fields.
Two fields of one object cannot share a key.

**Transparent wrappers.** `transparent` turns a single-member struct into a
reusable, type-safe domain type without wrapping its JSON in an object:

```cpp
struct [[= schemacpp::transparent,
         = schemacpp::description{"TCP port"}]] Port {
  [[= schemacpp::range{.min = 1, .max = 65535}]]
  std::uint16_t value{};
};

struct Server {
  std::string host;
  Port port{.value = 8080};
};

Server server{.host = "localhost"};
auto encoded = schemacpp::encode(server);
// encoded->text:
//   {"host":"localhost","port":8080}
```

Constraints and validators on the sole member, plus class-level `check<&fn>` or
`[[= schemacpp::validator]]` member functions on the wrapper, run on decode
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
schemacpp::schema_v<Reading>
// {"additionalProperties":false,
//  "properties":{"degrees":{"type":"number"},
//                "unit":{"default":"celsius",
//                        "enum":["celsius","fahrenheit"],"type":"string"},
//                "label":{"anyOf":[{"type":"string"},{"type":"null"}]}},
//  "required":["degrees","label"],"type":"object"}
```

(The real string has no whitespace.) The strict modes of model providers take only
part of JSON Schema, and refuse this one; [strict schemas](#strict-schemas) are for
them. Objects are closed, optionals and variants use `anyOf`, and an integer's
schema states only the bounds its `range` sets, plus
`"minimum":0` for an unsigned type. The type's own bounds are left out: they
tell a model nothing about the field, and a 64-bit bound is not exactly a
double, which is how JavaScript reads JSON numbers. Decoding still rejects a
value its C++ type cannot hold, and the issue names the bound, as in
`$.count must be at most 65535` for a `std::uint16_t`.

A map is the one open object. Its schema allows any key, and gives the schema
of every value as `additionalProperties`:

```cpp
schemacpp::schema_v<Scores>
// {"additionalProperties":false,
//  "properties":{"by_player":{
//    "additionalProperties":{"type":"integer"},
//    "type":"object"}},
//  "required":["by_player"],"type":"object"}
```

**Property order.** `properties` and `required` list an object's members in the
order they are declared. The fields of a flattened member stand in its place, a
tool's parameters are in their own order, and the tag of a variant's alternative
comes first. The order matters because models generally write structured output
in it. With this type, the model reasons before it answers:

```cpp
struct Verdict {
  std::string reasoning;
  std::string answer;
};

schemacpp::schema_v<Verdict>
// {"additionalProperties":false,
//  "properties":{"reasoning":{"type":"string"},
//                "answer":{"type":"string"}},
//  "required":["reasoning","answer"],"type":"object"}
```

Declare the members that may be left out last. A model that has passed one over
may not be able to go back to it.

A schema's keywords are sorted. So are the keys that `encode` writes for a value,
whatever its schema says. A schema that a value holds as `Json` keeps its order
([Schemas in a larger document](#encoding)).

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
- The value is a `double` from 2^53 up to 2^64, because a schema cannot find at
  compile time the digits `encode` writes for it.

A member that `skip_null` applies to has no `default`. Its absence decodes as
an empty optional, whatever its initializer.

By default, decoding trusts a member initializer when the key is absent.
Its value can contradict the schema's constraints. For example,
`[[= schemacpp::range{.min = 1}]] int count{};` has `"default":0` beside
`"minimum":1`. Give such a member an initializer within its range, or none,
which makes it required.

To catch known conflicts while compiling, ask for a diagnostic explicitly.
This also works with the umbrella header.

```cpp
#include <schemacpp/diagnostics.hpp>

struct Batch {
  [[= schemacpp::range{.min = 1}]]
  int count{1};
};
constexpr auto problem = schemacpp::default_diagnostic<Batch>();
static_assert(problem.empty(), problem);
```

Changing the initializer to `{}` reports `Batch::count default must be at
least 1`. The audit checks built-in numeric and size constraints, including
Unicode code-point counts. It follows nested model types and reads the
actual overrides on flattened fields, and checks inside each default value
(nested objects, transparent wrappers and container elements), reporting a
path such as `Request::limits default at .count must be at least 1`. Empty
optionals, fields cleared by `skip_null` and adapted values are skipped. It
never runs user validators. As
with schema defaults, if the declaring object cannot be constructed in a
constant expression, the audit skips that object's values. An empty result
means it found no contradiction in the defaults it could inspect.

**Descriptions.** `description{"..."}` gives a member's schema, a class's, or
an enum's a `description`: what the value means, for a model or a person to
read.

```cpp
enum class [[= schemacpp::description{"Temperature unit"}]] Unit {
  celsius,
  fahrenheit,
};

struct [[= schemacpp::description{"A thermostat setting"}]] Setting {
  Unit unit;

  [[= schemacpp::description{"Unit the display shows"}]]
  Unit shown;
};

schemacpp::schema_v<Setting>
// {"additionalProperties":false,"description":"A thermostat setting",
//  "properties":{"unit":{"description":"Temperature unit",
//                        "enum":["celsius","fahrenheit"],"type":"string"},
//                "shown":{"description":"Unit the display shows",
//                         "enum":["celsius","fahrenheit"],"type":"string"}},
//  "required":["unit","shown"],"type":"object"}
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
shows. schema-cpp never makes one up from an identifier. On an enumerator it
switches the enum's schema from `"enum"` to `"oneOf"` for a single value or
`"anyOf"` under `"items"` for a sequence; see **Enumerators** under
[Annotations](#annotations).

```cpp
struct [[= schemacpp::title{"Postal address"}]] Address {
  [[= schemacpp::title{"Postcode"}]]
  std::string code;
};

schemacpp::schema_v<Address>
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
  [[= schemacpp::format{"date-time"}]]
  std::string at;

  [[= schemacpp::deprecated]]
  std::optional<std::string> room;
};

schemacpp::schema_v<Event>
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
`x-`, or any keyword schema-cpp has no annotation for. Its value is JSON text.
`keyword_string{"key", "text"}` is the same for a value that is a string, and
takes the text as it is:

```cpp
struct Query {
  [[= schemacpp::keyword{"examples", R"(["us-west1","eu-north1"])"}]]
  std::string zone;

  [[= schemacpp::keyword_string{"x-header", "Region"}]]
  std::string region;
};

schemacpp::schema_v<Query>
// {"additionalProperties":false,
//  "properties":{"zone":{"examples":["us-west1","eu-north1"],"type":"string"},
//                "region":{"type":"string","x-header":"Region"}},
//  "required":["zone","region"],"type":"object"}
```

Like `pattern`, a custom keyword is written to the schema only. Decoding does
not check it: a `zone` that is not one of its examples decodes. If you rely on
a keyword, check it in a validator too.

The value must be exactly one JSON value, or the type does not compile. It is
written as you wrote it, without the whitespace between its tokens. The keys of
an object in it are not sorted, and its numbers are not respelled. The keyword
itself is sorted among the schema's other keywords.

A member, a class, or an enum can carry several keywords, each with a key of
its own. A key that schema-cpp writes itself is a compile error on any of them:
`type`, `enum`, `const`, `oneOf`, `anyOf`, `items`, `properties`, `required`,
`additionalProperties`, `$ref`, `$defs`, `description`, `title`, `default`, and
the constraint keywords other than the property counts. A set also reserves
`uniqueItems`, a tuple or pair `prefixItems`, a map `minProperties` and
`maxProperties`, and a class with `extra` `propertyNames`. A custom keyword
goes where a title goes. A class's
keyword is on its schema wherever the class appears, unless a member of that
type sets the same key.

To give a library of your own an annotation that takes a plain name, wrap
`keyword_string` in a `consteval` function:

```cpp
namespace http {
template <std::size_t N> consteval auto header(const char (&name)[N]) {
  return schemacpp::keyword_string{"x-header", name};
}
}

struct Routed {
  [[= http::header("Region")]]
  std::string region;
};
// "region":{"type":"string","x-header":"Region"}
```

**References.** By default, a schema is written in place unless the type is
recursive. Nested recursive types are defined once under `$defs`, and a
recursive root refers to itself as `{"$ref":"#"}`:

```cpp
schemacpp::schema_v<Comment>
// {"additionalProperties":false,
//  "properties":{"text":{"type":"string"},
//                "replies":{"items":{"$ref":"#"},"type":"array"}},
//  "required":["text","replies"],"type":"object"}
```

A member whose type is recursive states its own `description`, `default`,
`title`, and custom keywords beside the `$ref`. JSON Schema 2019-09 and later
read a keyword there, and draft-07 ignores it.

**Compact schemas.** Pass `SchemaMode::compact` to `schema_v` or
`input_schema_v` to share repeated object shapes in local `$defs` (requires
JSON Schema 2019-09+ `$ref` sibling keyword support). Definitions are numbered
per document in declaration order; recursive references keep their usual names,
and models using custom `keyword`/`keyword_string` annotations stay in standard
mode. Field descriptors still use `schema_v<T>`.

A `Json` can hold any JSON value, so its schema is the empty schema `{}`, which
accepts every value. It has one wherever it sits: as a member, an element, a
tool parameter or result, or the root. A constraint on a `Json` member is a
compile error.

```cpp
struct Payload {
  schemacpp::Json data;
};

schemacpp::schema_v<Payload>
// {"additionalProperties":false,"properties":{"data":{}},
//  "required":["data"],"type":"object"}
schemacpp::schema_v<std::optional<schemacpp::Json>> // {"anyOf":[{},{"type":"null"}]}
schemacpp::schema_v<std::vector<schemacpp::Json>>   // {"items":{},"type":"array"}
```

`input_schema_v<Args>` is the schema of a tool's argument object. It is the
same as `schema_v<Args>`, but `Args` must be an aggregate. A map cannot be the
argument object, but it can be a member of one.

## Strict schemas

Claude and OpenAI can hold a model to a schema while it writes: Claude in
structured outputs and strict tool use, OpenAI in structured outputs and strict
function calling. Those modes take only part of JSON Schema and return an error for
the rest. `SchemaMode::strict` is one form that both take. Use it for those modes
alone: the standard form says more, to a model or to any other reader.

```cpp
using schemacpp::SchemaMode;

struct Search {
  [[= schemacpp::description{"What to look for"}]]
  std::string query;

  [[= schemacpp::range{.min = 1, .max = 50}]]
  int limit{10};

  [[= schemacpp::length{.max = 2}]]
  std::optional<std::string> language;
};

schemacpp::schema_v<Search>
// {"additionalProperties":false,
//  "properties":{"query":{"description":"What to look for","type":"string"},
//                "limit":{"default":10,"maximum":50,"minimum":1,"type":"integer"},
//                "language":{"anyOf":[{"maxLength":2,"type":"string"},{"type":"null"}]}},
//  "required":["query","language"],"type":"object"}

schemacpp::schema_v<Search, SchemaMode::strict>
// {"additionalProperties":false,
//  "properties":{"query":{"description":"What to look for","type":"string"},
//                "limit":{"description":"Must be at least 1. Must be at most 50. Default: 10.",
//                         "type":"integer"},
//                "language":{"anyOf":[{"description":"Must have at most 2 characters.",
//                                      "maxLength":2,"type":"string"},{"type":"null"}]}},
//  "required":["query","limit","language"],"type":"object"}
```

It works wherever a mode is taken: `schema_v`, `input_schema_v`, `make_tool`,
`bind` and `describe`. A strict tool's `output_schema` is the standard one, because
your program writes the result.

The provider does not enforce what a description says, so `decode` still has to
check the answer. It refuses a document that keeps to a strict schema only for a
rule that the schema or a description states, in the same words, apart from what no
schema of either form states:

- a number that a 32-bit or 64-bit integer or a `float` cannot hold. The limits of a
  16-bit integer are in its description;
- your own checks: a `check`, a `validator`, a `normalize` or an adapter. Describe
  what they ask for.

| Declared | In a strict schema |
|---|---|
| any member | in `required`. An optional one still accepts `null`, also under `skip_null` |
| an initializer | `Default: 10.` in the description. The model supplies the member, and is told what to fall back on |
| `range`, `multiple_of`, `items`, an unsigned type, a set, a `std::array`, bytes | the rule in the description, as `decode` words it. `minItems` stays, as 0 or 1 |
| `length` | the keywords and the rule in the description, because Claude accepts the keywords without enforcing them |
| `pattern` | the keyword if it uses only what Claude documents: classes, groups, `*`, `+`, `?` and `{n,m}` with counts under 100. Otherwise `Pattern: "a\|b".` |
| `format` | on a string, the keyword for `date-time`, `time`, `date`, `duration`, `email`, `hostname`, `ipv4`, `ipv6` and `uuid`. Otherwise `Format: "uri".` |
| `deprecated`, `keyword`, `keyword_string` | `Deprecated: true.` and the like in the description |
| titled enumerators | a plain `enum`, and `"eu" means "Europe"` in the description |
| a `literal` | an `enum` of one value |
| a recursive type, a map, an `extra` member, `Json`, a tuple or pair, a `patch_t`, a root that is not an object, more than 10 nested objects | does not compile |
| a parameter with a default argument | does not compile |

A type that has no strict schema fails to compile, with the member and what to use
instead:

```text
Index has no strict schema: Index::pages: std::map<std::__cxx11::basic_string<char>,
Page> is a map, and a strict schema names every key; use a std::vector of a struct
that has a key and a value member
```

`strict_schema_diagnostic<T>()` in `<schemacpp/diagnostics.hpp>` returns that text,
or an empty string.

A strict schema has no `$ref`, so an object that is used in five places is written
five times, as in the standard form. That multiplies with depth: ten levels that each
use the next one twice are too much for the compiler.

A default that the compiler cannot read is not in the description, for the
[reasons that a schema leaves out a `default`](#schemas). Neither is the value of a
default argument, which is why such a parameter is refused, even a `std::optional`:
the model would write `null`, and never get the default. Take a struct, whose members
can have initializers, or a `std::optional` parameter without a default.

Say what `null` means, not what leaving the member out means, because the model
cannot leave it out here: "Null for all documents", not "If left out, all documents".
In a standard schema the first is as true as the second.

To send a strict schema, embed it in a struct for the request. `encode`
[keeps the property order](#encoding):

```cpp
struct ClaudeTool {
  std::string name;
  std::string description;
  schemacpp::Json input_schema;
  bool strict{true};
};
struct OpenAITool {
  schemacpp::literal<"function"> type;
  std::string name;
  std::string description;
  schemacpp::Json parameters;
  bool strict{true};
};

const schemacpp::Json schema{
    std::string{schemacpp::input_schema_v<Search, SchemaMode::strict>}};
auto claude = schemacpp::encode(
    ClaudeTool{.name = "search", .description = "Search the index", .input_schema = schema});
auto openai = schemacpp::encode(
    OpenAITool{.type = {}, .name = "search", .description = "Search the index",
               .parameters = schema});
```

For a structured output, the schema goes into the request here:

| API | Place |
|---|---|
| Claude Messages | `output_config.format`: `{"type":"json_schema","schema":...}` |
| OpenAI Responses | `text.format`: `{"type":"json_schema","name":...,"strict":true,"schema":...}` |
| OpenAI Chat Completions | `response_format.json_schema`: `{"name":...,"strict":true,"schema":...}` |

This follows what [Claude](https://platform.claude.com/docs/en/build-with-claude/structured-outputs/schema-rules)
and [OpenAI](https://developers.openai.com/api/docs/guides/structured-outputs)
documented on 2026-12-22. It has not been tried against either API, and the rules
change. Where the documents are silent, a strict schema does without. Some limits
are left to you, because they depend on the model or on the whole request:

- Claude models up to 5.5 accept 20 strict tools and 16 parameters with an `anyOf`
  in a request, counted over all its strict schemas. Every `std::optional` and
  variant is one.
- OpenAI accepts 5,000 properties and 1,000 enum values in a schema, and 120,000
  characters of names and enum values.

Claude also does not promise the capitals of an enum value. `decode` takes only the
declared spelling, and its error lists the values, so the model can correct itself.

## Encoding

`encode(value)` returns a `Result<Json>`: JSON text on one line, or an `Error`.
Keys are in sorted order, and each number and string has one spelling, whatever
container holds it.

```cpp
Reading reading{.degrees = 21.5};
auto json = schemacpp::encode(reading);
if (json) {
  // json->text:
  //   {"degrees":21.5,"label":null,"unit":"celsius"}
}
```

Encoding rejects NaN, infinity, undeclared enum values, invalid UTF-8,
invalid `Json` payloads and nesting deeper than 256 levels. It also rejects
conflicting extension keys and duplicate set output. A domain adapter can
refuse to convert a value. It does not check constraints and validators unless
[you ask for it](#constraints-and-validators).

**Options.** `encode(value, options)` takes `EncodeOptions`, with three members:

- `json` says how a `Json`, `JsonObject` or `JsonArray` inside the value is written.
  `JsonSpelling::compact`, the default, keeps the text of its author but for the
  whitespace between tokens. `canonical` sorts the keys, keeps the last of repeated
  keys, and gives numbers and strings one spelling, so a number that a 64-bit
  integer or `double` cannot hold loses digits. `verbatim` copies every byte.
- `indent` breaks lines and indents each level by that many spaces. Embedded `Json`
  is laid out with the rest. Without it the output is one line, which a protocol
  that sends one message a line can count on, unless `json` is `verbatim`.
- `validate` checks constraints and validators first.

```cpp
struct Payload {
  double eps;
  schemacpp::Json raw;
};

Payload payload{
    .eps = 1e-7,
    .raw = {.text = R"({ "z" : 1.50 , "a" : 1 })"},
};
using enum schemacpp::JsonSpelling;

auto compact_text = schemacpp::encode(payload);
// compact_text->text:
//   {"eps":1E-7,"raw":{"z":1.50,"a":1}}

auto canonical_text = schemacpp::encode(payload, {.json = canonical});
// canonical_text->text:
//   {"eps":1E-7,"raw":{"a":1,"z":1.5}}

auto verbatim_text = schemacpp::encode(payload, {.json = verbatim});
// verbatim_text->text:
//   {"eps":1E-7,"raw":{ "z" : 1.50 , "a" : 1 }}

auto indented = schemacpp::encode(payload, {.json = canonical, .indent = 2});
```

Equal values encode to equal bytes as long as they hold no `Json`. Two `Json`
documents can be equal and still list their keys in another order, so ask for
`canonical` where you compare, hash or sign the text.

**Schemas in a larger document.** A request or a tool list that holds a schema needs
nothing special. Its properties stay in [the order that a model answers
in](#schemas):

```cpp
struct ListedTool {
  std::string name;
  schemacpp::Json input_schema;
};

ListedTool listed{
    .name = "judge",
    .input_schema = {std::string{schemacpp::schema_v<Verdict>}},
};
auto request = schemacpp::encode(listed);  // lists reasoning first
```

`JsonSpelling::canonical`, `JsonView::to_json()` and
[`canonicalize_json`](#decoding-and-errors) sort the properties, so do not pass a
schema through them on its way to a model.

**Into a buffer.** `encode_into(value, output)` and `encode_into(value, output,
options)` append to a `std::string&` and return `Status`. On failure the buffer is as
it was. Clear it between calls to reuse its capacity. Inputs that alias the output
buffer are handled safely via temporary storage when needed.

**As a callback.** `encode` and `encode_into` are overloaded, so a typed function
pointer selects the one without options:

```cpp
using Writer = schemacpp::Result<schemacpp::Json> (*)(const Reading&);
constexpr Writer write_reading = &schemacpp::encode<Reading>;
```

## Decoding and errors

`decode<T>(text)` parses JSON text and returns a `Result<T>`. The text can be
a string literal, a `std::string`, a `std::string_view`, or a `Json`. It also
accepts a `JsonView` that you have already parsed.

Text decoding borrows the input until the call returns. Keep the storage
alive and unchanged, including during normalization, validation and recovery
callbacks. The decoded value owns its strings and any raw `Json` fields,
including the original spelling of their contents.

```cpp
auto reading = schemacpp::decode<Reading>(R"({"degrees":3,"label":null})");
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
limit applies independently to validation and to each recovery report. A
failed initializer or rejected duplicate key still appears in a full report,
replacing the latest other issue.

```cpp
const char* input = R"({
  "shapes": [
    {"type": "circle", "radius": "big"},
    {"type": "hex"}
  ],
  "extra": 1
})";
auto drawing = schemacpp::decode<Drawing>(input);
// drawing.error().message:
//   $ contains unknown member "extra"
//   $.shapes[0].radius must be a number
//   $.shapes[1].type must be one of: circle, square
```

Here the first issue's path is the parent object. Its `unknown_key` owns
the decoded string `"extra"`, even after the input document is gone. An
empty key is an engaged optional holding `""`. Other issue kinds leave it
empty. To address that member directly, append the key to a copy of the path.

```cpp
const auto& issues = drawing.error().issues;
schemacpp::json_path(issues[1].path);     // $.shapes[0].radius
schemacpp::json_pointer(issues[1].path);  // /shapes/0/radius
auto path = issues[0].path;
path.emplace_back(*issues[0].unknown_key);
schemacpp::json_pointer(path);            // /extra
```

Both formatters are available from `<schemacpp/error.hpp>` in C++23.
`json_pointer` produces the RFC 6901 string form. The root is `""`, an empty
key gives `/`, and `a/b~c` followed by index 2 gives `/a~1b~0c/2`. URI
fragment prefixes and percent encoding are separate steps.

Text that is not JSON at all is one `IssueKind::invalid_json` issue at `$`.
The parser also supplies `error.location`, an optional `JsonLocation`, and
`error.json_error`, an optional `JsonErrorKind`. Both types live in
`<schemacpp/error.hpp>` and are available to C++23 JSON-only consumers.
`location.offset` counts bytes from zero; `line` and `column` count from one.
A line starts after each LF, and each Unicode code point, including a tab,
occupies one column. The position is in the original text, so each byte in an
ASCII escape counts separately.

```cpp
auto broken = schemacpp::decode<Reading>(R"({"degrees" 3})");
if (!broken && broken.error().location) {
  auto at = *broken.error().location;     // offset 11, line 1, column 12
  auto kind = *broken.error().json_error; // schemacpp::JsonErrorKind::invalid_syntax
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

`error.json_error` classifies those failures without parsing the message text,
leaving presentation and redaction to callers. Its `JsonErrorKind` values are:
`empty_input`, `unexpected_end_of_input`, `trailing_text`, `invalid_syntax`
(covering the six `expected ...` token errors), `number_out_of_range`,
`unterminated_string`, `control_character`, `invalid_escape`, `invalid_utf8`,
`nesting_too_deep`, and `duplicate_key`.

`JsonView::parse` leaves `issues` empty. All three text entry points report
the same position and `JsonErrorKind` for a syntax failure. An unexpected end
of input points one byte past the last byte (`offset == text.size()`). An
unterminated string points to its opening quote. The location stores numbers
only, so it survives the original text. `error.location` and `error.json_error`
are absent on normal typed validation, encoding, tool refusals, and non-duplicate
failures while decoding a parsed view. A malformed structure or duplicate key
inside a coerced string produces an issue at the string's path and leaves both
the outer `location` and `json_error` empty.

**Duplicate keys.** By default the last occurrence of a key wins. Set
`reject_duplicate_keys = true` on `JsonParseOptions` or `DecodeOptions` to
reject repeated decoded keys (including escaped equivalents such as `"a"` and
`"\u0061"`, nested objects, raw `Json` fields, previously parsed `JsonView`s,
and coerced structures). Top-level duplicate rejections populate
`error.location` and set `error.json_error` to `JsonErrorKind::duplicate_key`,
including when decoding or invoking a tool on a parsed `JsonView`. Syntax errors
take precedence; `default_on_error` cannot suppress a duplicate rejection.
Distinct aliases are separate names.

**Canonicalizing decoded `Json` values.** By default, decoded `Json` values
keep their exact source slices (`JsonView::source()`). Set
`DecodeOptions{.canonicalize_json = true}` (on `decode`, `bind`, `make_tool`,
or `bind_handler`) to write decoded `Json` values directly from the parsed
document in canonical form instead, matching `JsonView::to_json()` for key
order, string escaping, numbers, and whitespace without reparsing or changing
how typed fields decode. It applies to root `Json` values, nested `Json`
members, containers, optionals, variants, and `extra` extension maps of `Json`,
while leaving omitted C++ default initializers untouched.

`reject_duplicate_keys = true` still runs before canonical text is written,
including inside coerced structures; when `reject_duplicate_keys` is `false`,
last-value-wins applies as in `JsonView::to_json()`. Because canonical output
writes numbers from their parsed representation, integers wider than 64 bits
and high-precision decimal spellings convert through IEEE 754 `double` and can
lose precision or change format (for example, `123456789012345678901234567890`
becomes `1.2345678901234568E29`, `2.50` becomes `2.5`, and
`0.10000000000000000001` becomes `0.1`). Keep `canonicalize_json` off when
pass-through applications must preserve exact numeric spellings or original
bytes.

**Decoding text-only sources.** Some sources carry every value as text: the
variables of a URL, the fields of a form, environment variables, command-line
arguments. Others send a nested value as JSON text inside a string. Strict
decoding rejects both, so `decode` takes a `DecodeOptions` for them. Both
options are off by default:

```cpp
const schemacpp::DecodeOptions options{.coerce_scalars = true};
auto reading = schemacpp::decode<Reading>(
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
  std::string user; // required, stays strict

  [[= schemacpp::default_on_error,
    = schemacpp::range{.min = 1, .max = 100}]]
  int page_size = 25;

  [[= schemacpp::skip_null,
    = schemacpp::default_on_error]]
  std::optional<std::string> theme;
};

const char* input = R"({"page_size":500,"theme":123,"user":"ada"})";
auto prefs = schemacpp::decode<Preferences>(input);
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
auto prefs = schemacpp::decode<Preferences>(text, {}, [](const schemacpp::Error& error) {
  std::println("{}", error.message);
});
```

Like `ignore_unknown` and `DecodeOptions`, `default_on_error` does not change
`encode`, `schema_v`, `input_schema_v`, or `fields_v`.

**Checking defaults at runtime.** Set `DecodeOptions{.validate_defaults = true}`
(on `decode`, `bind`, `make_tool`, or `bind_handler`) to validate omitted and
recovered member initializers before class validators run. Failing defaults set
`Issue::from_default = true`, prefix `message` with `default`, and leave
`model_message` empty. C++ function default arguments cannot be inspected by
reflection, so use a model member initializer when defaults must be checked.

**Requiring every member.** Set `DecodeOptions{.require_all_members = true}`
(on `decode`, `bind`, `make_tool`, or `bind_handler`) to require every declared
wire member of every decoded object to appear explicitly in the JSON input,
even when the C++ model provides default member initializers, `skip_null`, or
function default arguments:

```cpp
schemacpp::DecodeOptions options{.require_all_members = true};
const auto result = schemacpp::decode<Preferences>(R"({"user":"ada"})", options);
// fails: $.page_size is a required member / $.theme is a required member
```

The policy applies recursively across nested aggregates, containers, arrays,
maps, tuples, `std::optional`, `std::indirect`, `transparent` wrappers, adapted
wire types, flattened structs, coerced structures, and tagged or untagged
`std::variant` alternatives (tagged variants with `default_tag` still select the
default alternative when untagged and require all of that alternative's declared
wire members). Missing keys report `IssueKind::missing_member`
(`is a required member`) at their full path in the same single pass, without
changing `schema_v`, `input_schema_v`, or `fields_v`:

- Accepted `alias` keys count as presence; conflicting aliases still report
  `conflicting_member`.
- Non-wire members (`skip` and `extra`) are not required, while flattened
  structs' wire members are required.
- `std::optional` members — both regular and `skip_null` — require the key to
  be present; explicit `null` satisfies presence and decodes to `std::nullopt`.
- A missing key fails with `missing_member` even when an enclosing member has
  `default_on_error`. No recovery callback runs for that failure. Other errors
  in a supplied value still trigger fallback, invoke `on_recovery` once, and
  run default validation when `validate_defaults = true`.
- Under `validate_defaults = true`, omitted keys fail immediately with
  `missing_member` before default validation.
- On bound tools with C++ default arguments, each omitted parameter reports one
  `missing_member` (`is a required member`) rather than a dependency error.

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
An array over an `items` maximum is likewise rejected before any element is
decoded or converted, as its only issue, in `decode` and `validate` alike.
With string elements, see the libstdc++ 16 limitation on defaults in
[Schemas](#schemas).

On a `std::optional` member, a constraint applies to the value when there is
one. `pattern` is written to the schema only. Decoding does not check it,
because `std::regex` does not match JSON Schema's regular expressions exactly.
If you rely on a pattern, check it in a validator too.

A constraint that cannot hold does not compile: `range{.min = -1}` on an
unsigned member, `range{.max = 0.1}` on a `float` (write `0.1f`), or
`multiple_of{0.1}`, since no `double` is exactly one tenth.

**Normalizing input.** `[[= schemacpp::normalize<&fn>]]` transforms a supplied
value during `decode` before constraints and validators run (`fn` takes `T&`
and returns `void` or `Status`; one normalizer per declaration). On a member or
tool parameter it unwraps `std::optional` and `std::indirect` (skipped when
omitted or null); on a class or transparent wrapper it runs after members
decode and rechecks nested values before class validators. After a class
normalizer, members the input left out are rechecked like initializers: only
with `validate_defaults`, marked `from_default`. Input limits (fixed capacity,
`items` and `properties` maxima) apply before normalization. Normalization does
not affect schemas, `validate`, or `encode`.

```cpp
inline void trim(std::string& text) {
  text.erase(0, text.find_first_not_of(' '));
  text.erase(text.find_last_not_of(' ') + 1);
}

struct Person {
  [[= schemacpp::normalize<&trim>, = schemacpp::length{.min = 1}]]
  std::string name;
};
```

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
inline schemacpp::Status known_city(const std::string& city) {
  if (city == "Oslo" || city == "Lima") {
    return {};
  }
  return schemacpp::fail("must be a known city", "has no row in cities");
}

struct Booking {
  [[= schemacpp::check<&known_city>]]
  std::string city;

  [[= schemacpp::range{.min = 1, .max = 8}]]
  std::int32_t guests;

  [[= schemacpp::length{.max = 200}]]
  std::string note{};
};

struct Interval {
  std::int32_t low{};
  std::int32_t high{};

  [[= schemacpp::validator]]
  schemacpp::Status ordered() const {
    return low <= high ? schemacpp::Status{}
                       : schemacpp::fail("must have low at most high");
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
const schemacpp::Status status = schemacpp::validate(booking);
status.error().message;
// $.city has no row in cities
// $.guests must be at most 8
```

`validate` goes through everything decoding goes through: optionals, vectors,
arrays, maps, variants, nested and flattened members. It skips normalizers
and checks every member, including one that still holds its default.
A `float` or `double` is checked as the number `encode` writes for it: `0.1f` is
0.10000000149011612, and is written `0.1`. A bound is that number too, so
`range{.max = 0.1f}` publishes `"maximum":0.1`, and `validate`, decoding and the
schema agree about every value. Decoding also checks the number as its text spelled
it unless a normalizer changes it, so it refuses `0.10000000149011612` there. A large
`float` has few digits left after the point: `2097152.25f` is written `2097152.2`,
which is no `multiple_of{0.25}`. Use a `double` where that matters.

`validate` accepts any type that `encode` takes. It checks constraints,
validators and [domain conversions](#adapting-a-domain-type). It skips
schema-only keywords such as `pattern`. Encoding handles JSON representation
checks such as undeclared enum values and invalid UTF-8. For a type without
constraints, validators or adapters, the validation call compiles to nothing.

**Checked encoding.** `encode(value, {.validate = true})` runs `validate` before
encoding, returning the validation error (with `issues` and `model_message`) if
invalid or an encoding error if the value cannot be serialized. It is not the
default, because a value that decodes need not pass: decoding does not check the
initializers of absent members. The results of tools are always checked.

## Partial updates

`patch_t<T>` generates a plain aggregate for updating a model. Every declared key
can be omitted independently, even when the model requires it. A supplied
value replaces the old one. An explicit `null` clears an optional and fails
for a field that cannot hold null.

```cpp
struct User {
  std::string name;

  [[= schemacpp::range{.min = 0}]]
  int age;

  std::optional<std::string> nickname;
};
using UpdateUser = schemacpp::patch_t<User>;

User user{"Ada", 31, "A"};
auto change = schemacpp::decode<UpdateUser>(R"({"age":32,"nickname":null})");
if (change) {
  auto status = schemacpp::apply_patch(user, *change);
  // On success, user is {"Ada", 32, std::nullopt}.
}
```

Start a hand-built patch with `UpdateUser change{}`. Every field begins
omitted. The generated members still use an outer `std::optional` for
presence, so existing optional syntax works alongside the helpers.

| Operation | Equivalent optional syntax | Encoded patch |
| --- | --- | --- |
| `schemacpp::omit_field(change.nickname)` | `change.nickname.reset()` | `{}` |
| `schemacpp::clear_field(change.nickname)` | `change.nickname.emplace()` | `{"nickname":null}` |
| `schemacpp::set_field(change.nickname, "Ace")` | `change.nickname = "Ace"` | `{"nickname":"Ace"}` |

`change.nickname = std::nullopt` omits the key. An explicit null leaves
the outer optional engaged, even with `skip_null`. You can call
`clear_field` for a model member of type `std::optional<T>` or a
`std::variant` with a `std::monostate` alternative. A call such as
`clear_field(change.age)` fails to compile.

```cpp
schemacpp::for_each_change(change, [](std::string_view key, const auto& value) {
  if (auto json = schemacpp::encode(value)) {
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
may already have taken effect. Because both overloads exist,
`&schemacpp::apply_patch<Model>` is ambiguous; name the reusable one with
an explicit type, such as
`schemacpp::Status (*)(Model&, const schemacpp::patch_t<Model>&)`.

`diff(before, after)` builds a typed patch from two models. It compares
flattened fields independently and copies each changed field from `after`.
An array or nested object is a single replacement. For example, clearing a
nickname in a copy of the original produces an explicit null.

```cpp
User original{"Ada", 31, "A"};
User edited = original;
edited.nickname.reset();
auto changes = schemacpp::diff(original, edited);
auto applied = schemacpp::apply_patch(original, std::move(changes));
```

The model itself needs no equality operator, though each replacement field type
must be copy-constructible and equality-comparable (`Json` compares exact text;
NaN counts as changed). `diff` does not validate; `apply_patch` does.

The same patch type also works as the argument to `make_tool<UpdateUser>`.

## Tools

Annotate functions with `tool`, then bind them. `bind<^^ns>()` binds every tool
in a namespace, in declaration order, and `bind<^^fn>()` binds one function:

```cpp
namespace weather {
[[= schemacpp::tool{"Get the forecast for a city"}]]
Reading forecast(std::string city, std::int32_t days);
}

std::vector<schemacpp::BoundTool<>> tools = schemacpp::bind<^^weather>();
```

Each `BoundTool` has a `name`, a `description`, an `input_schema`, an
`output_schema`, and an `invoke` handler. Two function annotations give the host a
display `title`, which is an empty optional without one, and a `deprecated` flag for its
catalog. They leave the tool name, schemas and invocation unchanged. To send the schemas
on, put them in a struct of your own and `encode` it
([Schemas in a larger document](#encoding)).

```cpp
[[= schemacpp::tool{"Read a record"}, = schemacpp::title{"Legacy lookup"},
  = schemacpp::deprecated]]
std::string lookup(int id);
```

The handler takes the arguments as
JSON text (a `std::string_view`, string literal, `std::string`, `Json` or
`JsonObject`), or as a `JsonView` that is already parsed (see **Parsed arguments**), and returns
a `Result<Json>`:

```cpp
const auto& forecast = tools[0];
forecast.input_schema.text;
// {"additionalProperties":false,
//  "properties":{"city":{"type":"string"},
//                "days":{"type":"integer"}},
//  "required":["city","days"],"type":"object"}
forecast.output_schema->text; // the schema of a Reading: see "Return values"

auto result = forecast.invoke(R"({"city":"Oslo"})");
// result.error().model_message:
//   $.days is a required member
```

`bind`, `bind(toolbox)`, `make_tool`, and `bind_handler` accept an optional
`DecodeOptions` for coercion, `validate_defaults`, `reject_duplicate_keys`,
`canonicalize_json`, and `require_all_members`. These options leave the
published schemas unchanged:

```cpp
schemacpp::DecodeOptions options{.coerce_scalars = true};
auto lenient = schemacpp::bind<^^weather>(options);
auto reply = lenient[0].invoke(R"({"city":"Oslo","days":"2"})"); // decodes days as 2
```

**Compact tool schemas.** Pass `SchemaMode::compact` after the reflected
function, namespace or argument type and before any context type. For example,
using `Trip` from [Schemas](#schemas) gives the same compact input and output
schemas through all three paths.

```cpp
namespace routes {
[[= schemacpp::tool{"Reverse the trip"}]]
inline Trip reverse(Trip trip) { return {trip.to, trip.from}; }
}

using schemacpp::SchemaMode::compact;
static constexpr auto manifest = schemacpp::describe<^^routes, compact>();
auto bound = schemacpp::bind<^^routes, compact>();
auto manual = schemacpp::make_tool<Trip, compact>(
    "reverse", "Reverse the trip", routes::reverse);
```

For a toolbox use `describe<Toolbox, compact>()` and `bind<compact>(box)`.
`SchemaMode::strict` goes in the same places, for the
[strict modes of model providers](#strict-schemas).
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

[[= schemacpp::tool{"Search the catalog"}]]
std::vector<Book> search(
    [[= schemacpp::description{"Title or author"}]]
    std::string query,
    [[= schemacpp::range{.min = 1, .max = 50}]]
    std::int32_t limit = 10);

} // namespace catalog

auto bound = schemacpp::bind<^^catalog>();
const auto& search = bound[0];
search.input_schema.text;
// {"additionalProperties":false,
//  "properties":{"query":{"description":"Title or author","type":"string"},
//                "limit":{"maximum":50,"minimum":1,"type":"integer"}},
//  "required":["query"],"type":"object"}

auto ok = search.invoke(R"({"query":"dune"})");
// calls search("dune"), so limit is 10

auto err = search.invoke(R"({"query":"dune","limit":99})");
// err.error().model_message:
//   $.limit must be at most 50
```

A default argument changes only whether the member is required. The member
keeps the parameter's type, so `"limit":null` is rejected here. A
`std::optional<T>` parameter with a default argument, such as
`= std::nullopt`, may be left out and may be `null`. Without a default argument
it must be there, though it may be `null`, unless it carries `skip_null`.

The schema has no `default` for it, because reflection cannot read the value of a
default argument. Say it in the description if the model should know.

Only the last parameter can have a default argument. A call could give a second one
only together with the first, and a second is a compile-time error. A tool with several
arguments that may be left out takes a struct instead. Then each is independent, and the
schema has the defaults:

```cpp
namespace clocks {
struct Format {
  std::int64_t seconds;
  std::string zone{"UTC"};
  bool with_date{};
};

[[= schemacpp::tool{"Format a time"}]]
std::string format(Format time);
}

// {"seconds":0,"with_date":true}     format({.seconds = 0, .with_date = true})
```

Or make them `std::optional` parameters with `skip_null` and no default arguments.

All of this applies to a parameter that becomes a member. A lone aggregate
parameter is the whole argument object instead. Annotate its members, not the
parameter. Its default argument is never used, because the object is always
given. A schema-cpp annotation on such a parameter, on a call context or a
parameter that the context supplies, or on an explicit object parameter is a
compile-time error, and so are `flatten` and `emit_null` on any parameter.

A `Json` parameter takes any JSON value, for a tool that stores or forwards a
document without reading it. Its schema is `{}`, and the tool receives the
value's source text as written:

```cpp
namespace documents {
[[= schemacpp::tool{"Store a document"}]]
std::string store(schemacpp::Json document) { return document.text; }
}

auto stored = schemacpp::bind<^^documents>();
const auto& store = stored[0];
store.input_schema.text;
// {"additionalProperties":false,"properties":{"document":{}},
//  "required":["document"],"type":"object"}

const char* args = R"({"document":{"b":[1, 2.50],"a":null}})";
auto reply = store.invoke(args);
// reply->text:
//   "{\"b\":[1, 2.50],\"a\":null}"
```

**Return values.** A tool can return any supported type, a `Result` of one,
`void`, or `Status`. `void` and a successful `Status` return `{}`. A returned
`Json`, alone or as a member, is checked, and keeps its spelling but for the
whitespace between tokens, so every result is one line. To
refuse a call with a message for the model, return
`fail("...")`, as a validator does. For code that needs the `Error` itself,
`tool_error()` builds it: it is `rejection()` under the name a tool uses.

A tool that returns `T` or `Result<T>` publishes the schema of `T` as its
`output_schema`, for a host that lists what its tools return beside what they
take. It differs from `schema_v<T>` where a member has an initializer. An input may
leave such a member out, but `encode` always writes it, so an output schema has it in
`required` and gives no `default`. Only an empty optional with `skip_null`, or a member
that a patch does not set, can be missing. `output_schema` is a `std::optional<Json>`,
and it is empty for a tool that returns `void` or `Status`: the `{}` such a tool answers
with says only that the call succeeded. A tool that returns `Json` has the output schema
`{}`.

`output_kind` is the `type` of that schema as a `JsonKind`, with `JsonKind::number`
for integers too. It is empty when the schema has no single type, as for an optional
or a variant. A host needs it where a protocol treats kinds of results differently,
such as the structured content of MCP.

Before it encodes a result, the handler checks it as `validate` does, so a tool
cannot answer with a value that misses a `range`, `multiple_of`, `length`,
`items` or `properties` bound in its output schema, or that a validator rejects. A
result that fails is a bug in the tool, which the model cannot fix, so `invoke`
reports it to the host alone: see **Failures**. A result type with no
constraints and no validators is not checked, and costs nothing.

**Failures.** Send the model `error.model_message` whenever it is not empty. It says
what the model can act on: its own mistake in the arguments, a tool that does not
exist, or a refusal from `fail` or `tool_error`. Otherwise the fault is in the
program. The model gets a fixed text, and `error.message`, which can include private
details, goes to the log:

```cpp
struct Reply {
  std::string text;
  bool is_error{};
};

Reply call(const schemacpp::ToolSet<>& tools, std::string_view name,
           const schemacpp::JsonObject& arguments) {
  auto result = tools.invoke(name, arguments);
  if (result) {
    return {.text = std::move(result->text)};
  }
  const schemacpp::Error& error = result.error();
  std::clog << name << " failed: " << error.message << '\n';
  return {.text = error.model_message.empty() ? "the tool failed" : error.model_message,
          .is_error = true};
}
```

For example, consider this tool.

```cpp
namespace notes {
[[= schemacpp::tool{"Read a note"}]]
schemacpp::Result<std::string> read(std::int32_t id) {
  if (id == 0) {
    return schemacpp::fail("no note has id 0", "notes table has no row 0");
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

`error.stage` says where a call failed, for a protocol that treats one of these
differently, as MCP does an unknown tool:

| `ErrorStage` | What failed | `model_message` |
|---|---|---|
| `unknown_tool` | Name lookup in the set. | The names of the tools |
| `arguments` | Parsing, decoding or checking the arguments. | What is wrong with them |
| `invalid_default` | Checking an initializer while decoding the arguments. | Empty |
| `supplier` | A context supplier returned a failure. | That of a refusal |
| `handler` | The function or callable returned a failure. | That of a refusal |
| `result_validation` | A constraint or validator rejected the return value. | Empty |
| `result_encoding` | Writing the return value as JSON failed. | Empty |
| `exception` | A `std::exception` was thrown in the call. | Empty |
| `unspecified` | No stage was set, as for an ordinary `Error` built by hand. | |

A tool or a supplier may return the error of its own `decode`, `validate` or
`JsonView::parse`. Its issues and its `message` stay, but they describe the host's
data, so `model_message` is empty. A result that breaks its own constraints has a
host message with the path and reason, for example
`result $.guests must be at most 8`.

**Exceptions.** `ToolSet::invoke` turns a `std::exception` that is thrown in the call
into a failure. What is thrown and does not derive from `std::exception` passes
through, so a host can cancel a call by throwing a type of its own. `BoundTool::invoke`
catches nothing: call `tools.find(name)->invoke(arguments)` to handle exceptions
yourself.

A custom raw handler that accepts a `JsonView` directly owns its failure
policy. schema-cpp can identify a text parse failure before calling it.
Once called, the handler chooses its own stage or leaves it `unspecified`.
`bind` and `bind_handler` assign the stages for their typed calls.

**Toolboxes.** `bind(std::shared_ptr<T>)` binds the tool member functions of
an object. Each handler keeps the object alive:

```cpp
class Counter {
public:
  [[= schemacpp::tool{"Increment the counter"}]]
  int increment() { return ++count_; }

private:
  int count_{};
};

auto counter = std::make_shared<Counter>();
auto counter_tools = schemacpp::bind(counter);
```

**Call context.** To pass the host's own data to each call, such as the current
user, give the binding a context type. A tool takes it as a leading
`const Context&` parameter, which is not part of the input schema, and `invoke`
takes the context first:

```cpp
struct Session {
  std::string user;
};

namespace session_tools {
[[= schemacpp::tool{"Say who is calling"}]]
std::string whoami(const Session& session) { return session.user; }
}

auto tools = schemacpp::bind<^^session_tools, Session>();
Session session{.user = "ada"};
auto reply = tools[0].invoke(session, "{}"); // "ada"
```

A tool that needs one thing from the host does not have to take the whole
context. Specialize `schemacpp::supplier<Parameter, Context>` for each type
that the context can supply. A tool then takes a parameter of that type in any
position, and the host fills it in. A supplied parameter is not a member of the
argument object, so it is not in the schema and the model cannot set it:

```cpp
struct Desk {
  std::string user;
  const Database* database;
  std::stop_token stop;
};

template <> struct schemacpp::supplier<Database, Desk> {
  static const Database& supply(const Desk& desk) { return *desk.database; }
};

template <> struct schemacpp::supplier<std::stop_token, Desk> {
  static std::stop_token supply(const Desk& desk) { return desk.stop; }
};

namespace desk_tools {
[[= schemacpp::tool{"Export the report"}]]
Report export_report(std::string name, const Database& db, std::stop_token stop);
}

auto bound = schemacpp::bind<^^desk_tools, Desk>();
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
struct Admin {
  std::string name;
};

template <> struct schemacpp::supplier<Admin, Desk> {
  static schemacpp::Result<Admin> supply(const Desk& desk) {
    if (desk.user != "ada") {
      return schemacpp::fail("only an administrator may do this");
    }
    return Admin{desk.user};
  }
};

namespace desk_tools {
[[= schemacpp::tool{"Delete a report"}]]
void delete_report(std::string name, Admin admin);
}

auto rebound = schemacpp::bind<^^desk_tools, Desk>(); // delete_report too
Desk bob{.user = "bob"};
auto reply = rebound[1].invoke(bob, R"({"name":"q3"})");
// reply.error().model_message:
//   only an administrator may do this
```

Suppliers run in the order of their parameters, after the arguments have
decoded, and none runs after one has refused. A `Result` cannot hold a
reference. To fill a reference parameter, a supplier that can refuse returns a
`Result` of a `std::reference_wrapper`.

A supplied parameter is not an argument, so three things follow. A schema-cpp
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
`ToolSet<>::make(std::move(single), schemacpp::bind<^^weather>())`.
The set preserves listing order and checks every name and handler across
all groups. It fails if two tools share a name or if one has no handler.
A name the set does not hold gets a refusal that lists the names it does, which
`unknown_tool_error(name, known)` builds for a host that keeps its own table:

```cpp
auto bound = schemacpp::bind<^^weather>();
auto set = schemacpp::ToolSet<>::make(std::move(bound));

auto ok = set->invoke("forecast", R"({"city":"Oslo","days":2})");

auto missing = set->invoke("fly", "{}");
// missing.error().model_message:
//   unknown tool "fly"; known tools: forecast

const auto* forecast = set->find("forecast");
// forecast->description == "Get the forecast for a city"

const auto& all = set->tools(); // every tool, in the order given, to list
```

A set does not change once it is made. To add or remove tools, take them back
with `release()`, which leaves the set empty, and make a new set from them.

**Parsed arguments.** When the host parses a request envelope with `JsonView`,
pass the arguments subtree directly to `tools.invoke` to avoid re-serializing
and reparsing:

```cpp
auto message = schemacpp::JsonView::parse(text);
if (message && message->kind() == schemacpp::JsonKind::object) {
  auto name = message->find("name");
  auto args = message->find("arguments");
  if (name && name->string() && args && args->kind() == schemacpp::JsonKind::object) {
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
auto list = schemacpp::JsonView::parse(R"(["Oslo",2])");
auto bad = set->invoke("forecast", *list);
// bad.error().model_message:
//   $ must be an object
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
struct Ticket {
  std::string title;
};

auto next_id = std::make_shared<std::atomic<std::int64_t>>(1);
const auto open_ticket = schemacpp::bind_handler<Ticket>(
    [next_id](Ticket) { return next_id->fetch_add(1); });

auto first = open_ticket(R"({"title":"Fix the lamp"})");  // first->text == "1"
auto second = open_ticket(R"({"title":"Oil the door"})"); // second->text == "2"
```

`make_tool` returns a `BoundTool` with both schemas inferred. As with a
reflected function, `void` and `Status` omit the output schema and `Result<T>`
uses the schema of `T`. Pass context and decode options as for `bind_handler`.

```cpp
auto tool = schemacpp::make_tool<Ticket>("open_ticket", "Open a ticket",
    [next_id](Ticket) { return next_id->fetch_add(1); });
```

`invoke` also takes a callable of your own that reads the JSON itself and
returns a `Result<Json>`. Write it to take a `const JsonView&`, and it is given
the view of a view call and the parsed text of a text call. A callable that
takes `Json` still works. It is given a text call's text as it was passed, not
parsed and not checked, and for a view call the text the view was parsed
from, which `source()` gives, copied once per call:

```cpp
tool.invoke = [](const schemacpp::JsonView& arguments)
    -> schemacpp::Result<schemacpp::Json> {
  return schemacpp::Json{.text = std::to_string(arguments.size())};
};
auto reply = tool.invoke(R"({"title":"Fix the lamp"})"); // reply->text == "1"
```

**Without handlers.** `describe<^^ns>()`, or `describe<Toolbox>()` for a
class, returns each tool's name, description, title, deprecation flag and
two schemas as compile-time constants for a manifest that needs no handlers. A
descriptor's `output_schema` is a `std::string_view`, empty for a tool that
returns no value:

```cpp
static constexpr auto described = schemacpp::describe<^^weather>();
static_assert(described[0].name == "forecast");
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
  auto view = schemacpp::JsonView::parse(R"({"b":[-2],"a":[5]})");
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
- `view->to_pretty_json()` adds line breaks and two spaces per level to what
  `to_json()` returns. Pass another width, such as `view->to_pretty_json(4)`, to
  change the spacing. Zero keeps the line breaks. For a value of your own, use
  [`EncodeOptions::indent`](#encoding).
- `compact_json(text)` returns `text` without the whitespace between its
  tokens, keeping key order, duplicate members, string escapes, and number
  spellings as written, or `std::nullopt` when `text` is not exactly one JSON
  value. It is `constexpr` and accepts the same inputs as default parsing and
  `is_valid_json`.
- `is_valid_json(text)` checks text without allocating or building a document.
  It and `compact_json` check the JSON grammar and accept repeated keys.
- `is_valid_utf8(text)` checks raw bytes for valid UTF-8 in one allocation-free
  `constexpr` pass, matching what `encode` accepts in strings (including empty
  text, quotes, control characters, and embedded NULs). Unlike
  `is_valid_json(text)`, it checks UTF-8 encoding rather than the JSON grammar.
- `encode_base64(bytes)` and `decode_base64(text)` are `constexpr` strict RFC
  4648 Section 4 base64 helpers (standard alphabet, mandatory `=` padding,
  canonical zero pad bits) using the same rules as `std::vector<std::byte>`.
- `escape_json_string(text)` and `format_json_number(value)` spell a string or
  a number for JSON built by hand. For some whole doubles at or above 2^53 in
  magnitude, `encode(value)` keeps the integer digits where `format_json_number`
  uses an exponent.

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
  replaced in place by its own fields. This is the order in which `schema_v<T>`
  lists them.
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
for (const schemacpp::FieldDescriptor& field : schemacpp::fields_v<Booking>) {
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
schemacpp::for_each_field(booking, [](const auto& field, const auto& value) {
  std::println("{} = {}", field.key, value);
});
```

When you only need the final JSON keys and member references,
`for_each_key_value` skips generating field descriptions and schemas. It
visits in the same declaration order, including empty optionals. Use
`keys_v<T>` for just the names in encoded order.

```cpp
Booking draft{.city = "Oslo", .guests = 2};
schemacpp::for_each_key_value(draft, [](std::string_view key, auto& value) {
  if constexpr (std::same_as<decltype(value), std::string&>) {
    if (key == "city") value = "Lima";
  }
});
auto status = schemacpp::validate(draft);
```

A writable lvalue gives `for_each_key_value` direct access to its writable
members. Pass a const object or `std::as_const(draft)` to read only. The
visitor does no validation, so check the edited object with `validate`.
With either visitor, keys have static storage and the member references
last only as long as the members they refer to.

Without an object, use `declaration_order_v<T>` to look up descriptors at
run time or inspect member types with `template for`.

```cpp
for (const std::size_t index : schemacpp::declaration_order_v<Booking>) {
  std::println("{}", schemacpp::fields_v<Booking>[index].key);
}

template for (constexpr std::size_t index :
              schemacpp::declaration_order_v<Booking>) {
  constexpr std::meta::info member = schemacpp::field_members_v<Booking>[index];
  using Member = typename[:std::meta::type_of(member):];
  // ...
}
```

A field's `schema` is the text under its key in `schema_v<T>`. Where the
member's type contains itself, that text holds a `$ref`, which resolves against
`schema_v<T>` and not on its own. A type that can be encoded but has no schema,
such as one with a `std::string_view` member, has fields with an empty `schema`.

## Compile-time errors

A type that schema-cpp cannot handle fails with one `static_assert` that names
the member and the reason, rather than pages of template errors. For example,
encoding an `int*` says:

```text
int* does not satisfy schemacpp::Encodable: int* is not a supported reflected value
```

The concepts `SupportedValue`, `Encodable`, `Decodable`, `ToolArguments`,
`ToolHandlerFor`, and `Toolbox` test the same rules without failing. If you
write a library on top of schema-cpp, `<schemacpp/diagnostics.hpp>` gives you
the reason as text, such as `encodable_diagnostic<T>()`, so that your own
functions can fail the same way.

## For library authors

A library on top of schema-cpp may call functions with JSON arguments by rules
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
  reference, a `Result`, and a type that schema-cpp cannot encode. Nothing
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
          typename Binding = typename[:schemacpp::binding_of(Function, ^^void):]>
std::string run(const schemacpp::JsonView& input) {
  constexpr std::string_view problem =
      schemacpp::arguments_diagnostic<Function>("shell::run");
  static_assert(problem.empty(), problem);
  if constexpr (!problem.empty()) {
    return {};
  } else {
    using Arguments = schemacpp::arguments_t<Function, void, Binding>;
    static constexpr std::string_view schema = schemacpp::input_schema_v<Arguments>;

    auto arguments = schemacpp::decode<Arguments>(input);
    if (!arguments) {
      return arguments.error().message + "; expected " + std::string{schema};
    }
    const std::chrono::seconds left =
        schemacpp::apply<Function, void, Binding>(std::move(*arguments));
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

const auto input = schemacpp::JsonView::parse(R"({"name":"tea","laps":2})");
shell::run<^^timers::remaining>(*input); // 180 s

const auto short_input = schemacpp::JsonView::parse(R"({"name":"tea"})");
shell::run<^^timers::remaining>(*short_input);
// $.laps is a required member; expected {"additionalProperties":false,
//  "properties":{"name":{"type":"string"},
//                "laps":{"type":"integer"}},
//  "required":["name","laps"],"type":"object"}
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
schemacpp::apply<^^greet, Session>(session, std::move(*arguments));
schemacpp::apply<^^Timer::lap, Session>(timer, session, std::move(*arguments));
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
auto deleted = schemacpp::try_apply<^^desk_tools::delete_report, Desk>(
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
`Result<Json>` with the same validation, encoding and failure stages as a bound
tool. Acknowledgments are `{}`. Keep argument and supplier
failures separate. With `try_apply`, check the outer result first.

```cpp
// A function returning T or Result<T>.
auto applied = schemacpp::try_apply<Function, Context>(context, std::move(args));
if (!applied) {
  return std::unexpected(std::move(applied.error())); // supplier
}
return schemacpp::encode_tool_result(std::move(*applied));
```

**Finding your functions.** `annotated_functions_of` is the walk that `bind`
finds tools with. It skips the templates and namespace aliases in a namespace,
on which `std::meta::annotations_of` throws:

```cpp
template for (constexpr auto function : std::define_static_array(
                  schemacpp::annotated_functions_of(^^timers, ^^shell::command))) {
  std::cout << std::meta::identifier_of(function) << ' '
            << schemacpp::keys_v<schemacpp::arguments_t<function>>.size() << '\n';
}
// remaining 2
// snooze 0
```

## Upgrading from 0.11

Go through the first table by hand: that code still compiles. The compiler finds
everything in the second.

**Still compiles, behaves differently**

| Before | Now | To keep the old behavior |
|---|---|---|
| A schema listed `properties` and `required` sorted by key | They follow the declarations, and a variant's tag comes first | None. Both accept the same documents, but text that is stored, hashed or compared differs |
| `encode(value)` sorted the keys of embedded `Json` and respelled its numbers and strings | It drops the whitespace and changes nothing else | `encode(value, {.json = schemacpp::JsonSpelling::canonical})`, also for `encode_into`. Needed only where text is compared, hashed or signed |
| `ToolSet::invoke` let the exceptions of tools and suppliers through | It returns a `std::exception` as an `Error` with `ErrorStage::exception` and an empty `model_message` | `tools.find(name)->invoke(...)`. Remove a `try` around `invoke` that only turned the exception into a failure. A type that is thrown to cancel a call must not derive from `std::exception` |
| `BoundTool::title` was empty for a tool without a title, so `tool.title == ""` was true | It is an empty optional, and the comparison is false | `!tool.title`. Other uses do not compile: see below |
| A tool or supplier that returned the error of its own `JsonView::parse` sent the model that text | `model_message` is empty, as it already was for the error of a `decode` | `return schemacpp::fail(error.message)` |
| `output_schema` was `schema_v<T>` | Members with an initializer are in `required` and have no `default`, because `encode` always writes them. `schema_v<T>` is as it was | None. Every result fits both |
| A tool's result had `Json` byte for byte, and numbers such as `1e+05` and `1e-07` | `Json` without its whitespace, and `100000` and `1E-7`, as `encode` writes them | None. The values are the same |
| `[[= range{.min = 0.1f}]]` published and compared with `0.10000000149011612` | It uses `0.1`, the number that a `float` is written as. A `float` default such as `0.1f` is published now too | `range{.min = 0.10000000149011612}` for the bound |
| `multiple_of` could accept a number that is a multiple only after rounding, such as `2.9e22` for 3 | It checks the decimal that is written, and refuses it | None |
| An unknown enumerator `is not a declared enumerator; must be one of: a, b` | It `must be one of: a, b` | None. Only tests that compare messages notice |
| `-1` for a `[[= range{.min = 1}]] std::size_t` `must be at least 0` | It `must be at least 1` | None, as above |
| An array of the wrong length for a `std::array` or a tuple `must be an array of the declared fixed size` | It `must be an array of exactly 2 items`, with its size | None, as above |

**No longer compiles**

| Before | Now |
|---|---|
| `encode_verbatim(value)` | `encode(value)`, or `encode(value, {.json = schemacpp::JsonSpelling::verbatim})` where the whitespace of `Json` matters. Numbers are spelled as `encode` spells them |
| `encode_verbatim_into(value, out)` | `encode_into(value, out)`, with the same option |
| `encode_pretty(value)`, `encode_pretty(value, 4)` | `encode(value, {.indent = 2})`, `encode(value, {.indent = 4})`. Add `.json = schemacpp::JsonSpelling::canonical` to sort embedded `Json` as before |
| `encode_checked(value)` | `encode(value, {.validate = true})` |
| `encode_checked(value, options)` | `encode(value, options)` with `options.validate = true` |
| `encode_verbatim_checked(value)` | `encode(value, {.validate = true})`, with `.json` as above |
| `EncodeOptions::numbers`, `NumberSpelling` | Remove them. There is one spelling, the former `canonical` |
| A tool with two or more default arguments: `f(int a = 1, int b = 2)` | Take a struct, `struct Args { int a{1}; int b{2}; };`, or `skip_null` optionals without default arguments |
| `tool.title.empty()`, `std::string title = tool.title` | `!tool.title`, `tool.title.value_or("")`. `BoundTool::title` is an optional |
| `tools.invoke(name, {.text = text})` | `tools.invoke(name, text)`. The arguments are JSON text, a `Json`, a `JsonObject` or a `JsonView` |
| A `multiple_of` on a `float` member whose factor has more digits than a `float` is written with | Make the member a `double` |
| `switch` over `ErrorStage` without a `default` | Handle `ErrorStage::exception` |
