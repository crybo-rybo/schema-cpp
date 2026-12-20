# ![schemacpp](docs/schemacpp.webp)

<p align="center">
  <a href="https://github.com/crybo-rybo/schemacpp/actions/workflows/ci.yml"><img src="https://github.com/crybo-rybo/schemacpp/actions/workflows/ci.yml/badge.svg?branch=main" alt="CI on main"></a>
  <a href="https://github.com/crybo-rybo/schemacpp/releases/latest"><img src="https://img.shields.io/github/v/release/crybo-rybo/schemacpp?color=ff914d" alt="Latest release"></a>
</p>

Pydantic-style JSON serialization, strict data validation, compile-time JSON
Schema generation, and LLM / MCP (Model Context Protocol) tool calling for
C++26. Built on static reflection (`P2996`) and annotations (`P3394`,
`[[= ...]]`), schemacpp turns plain structs into compile-time schemas, strict
decoders with multi-error JSONPath diagnostics, and canonical encoders — and
turns annotated functions into callable tools.

There are no macros, no code generators, and no external dependencies beyond
the C++ standard library.

```cpp
#include <schemacpp/schemacpp.hpp>

struct [[= schemacpp::tag{"circle"}]] Circle { double radius; };
struct [[= schemacpp::tag{"square"}]] Square { double side; };

struct Drawing {
  std::vector<std::variant<Circle, Square>> shapes;
};

// The schema is a compile-time string.
constexpr std::string_view schema = schemacpp::schema_v<Drawing>;

// Decoding is strict, and one call reports every issue it finds.
auto drawing = schemacpp::decode<Drawing>(
    R"({"shapes":[{"type":"circle","radius":"big"},{"type":"hex"}]})");
// drawing.error().message:
//   $.shapes[0].radius must be a number
//   $.shapes[1].type must be one of: circle, square

// Encoding writes canonical JSON.
auto json = schemacpp::encode(Drawing{.shapes = {Circle{1.5}, Square{2}}});
// json->text:
//   {"shapes":[{"radius":1.5,"type":"circle"},{"side":2,"type":"square"}]}
```

Tools work the same way. The parameter list becomes the input schema, and the
handler decodes the arguments, calls the function, and encodes the result:

```cpp
namespace tools {
[[= schemacpp::tool{"Add two integers"}]]
int add(int a, int b) { return a + b; }
}

auto bound = schemacpp::bind<^^tools>();
bound[0].name;                    // "add"
bound[0].input_schema.text;       // {"additionalProperties":false,"properties":{"a":...
bound[0].invoke(R"({"a":2,"b":3})")->text;  // "5"
```

## Capabilities

- **JSON Codec & Validation:** Plain aggregates, scoped enums, `std::optional`,
  `std::vector`, `std::inplace_vector`, `std::array`, `std::set` /
  `std::unordered_set`, `std::pair` / `std::tuple`, `std::map` /
  `std::unordered_map`, recursive models via `std::indirect`, protocol
  `literal` values, untagged (kind-dispatched) and discriminated/tagged
  `std::variant` unions (`tag`, `tag_key`, `default_tag`), raw `Json`
  passthrough, and custom `adapter<T>` conversions. Serde-style attributes
  (`rename_all` for `camelCase` / `PascalCase` / `kebab-case` /
  `SCREAMING_SNAKE_CASE`, `name`, `alias`, `flatten`, `transparent` newtype
  wrappers, `skip`, `extra`, `skip_null` / `emit_null`, `ignore_unknown`,
  `default_on_error` with fallback logging). Declarative constraints (`range`,
  `multiple_of`, `length`, `items`, `properties`), decode-time
  `normalize`, and custom validators (`check<&fn>`, `[[= validator]]`,
  standalone `validate()`). Multi-error JSONPath and RFC 6901 JSON Pointer
  diagnostics. Use [`DecodeOptions`](docs/guide.md#decoding-and-errors) to
  coerce stringified values (`coerce_scalars`, `coerce_structures`), reject
  duplicate keys (`reject_duplicate_keys`), or check defaults (`validate_defaults`).
  For complete snapshots, `require_all_members` requires explicit keys even
  for defaulted members. Use `canonicalize_json` to store embedded `Json` in
  canonical form.
  Pass [`EncodeOptions`](docs/guide.md#encoding) to `encode`, `encode_into`, or
  `encode_checked` to write canonical floating-point numbers while preserving
  embedded `Json` byte for byte. Use `encode_pretty` for indented output or
  `encode_verbatim` for shortest round-trip numbers and verbatim payloads.
- **Compile-Time JSON Schema:** `schema_v<T>` and `input_schema_v<Args>` as
  `constexpr std::string_view`, including `$defs` / `$ref` for recursive types,
  optional `SchemaMode::compact` reference sharing, `anyOf` / `oneOf`,
  `default`, `title`, `description`, `format`, `deprecated`, custom keywords
  (`keyword` / `keyword_string`), and MCP-compatible titled enum schemas.
  The generated schema includes `pattern`, but the decoder doesn't enforce it.
  Use a custom validator to check the pattern during decoding.
- **LLM & MCP Tool Calling:** Bind free functions, namespaces, plain callables
  (`make_tool`), or stateful class toolboxes (`std::shared_ptr<T>`) with
  `[[= schemacpp::tool{...}]]`; auto-generated `input_schema` and
  `output_schema`; `ToolSet` name dispatch; dependency-injected call contexts
  and refusable `supplier<Param, Context>` extractors (auth, DB handles,
  `std::stop_token`); automatic result validation; parsed `JsonView` invocation
  without re-parsing; separate host `message` vs. model-safe `model_message`
  errors for agent retry loops; plus library-author primitives (`arguments_t`,
  `apply`, `try_apply`, `describe`, `annotated_functions_of`) for building MCP
  servers, JSON-RPC handlers, HTTP routes, or CLIs.
- **Partial Updates, Introspection & JSON Core:** Auto-generated `patch_t<T>`,
  `diff`, and `apply_patch` for partial updates / HTTP `PATCH` (three-state
  absent/null/value semantics with transactional validation); compile-time
  field metadata and visitation (`fields_v`, `keys_v`, `tags_v`,
  `field_members_v`, `declaration_order_v`, `enumerators_v`, `enumerator_name`,
  `enumerator_named`, `for_each_field`, `for_each_key_value`,
  `for_each_change`); concise single `static_assert` compile-time diagnostics;
  and a standalone C++23 JSON core (`schemacpp::json`, `<schemacpp/json.hpp>`)
  with a strict parser, `JsonView`, RFC 6901 JSON Pointers, `constexpr`
  `compact_json`, `is_valid_json`, and canonical or pretty formatting.
  The `constexpr` predicate `is_valid_utf8` checks raw text without allocating.
  Inspect `Error::json_error` for a `JsonErrorKind` such as `invalid_utf8` or
  `duplicate_key`.

**[Read the guide](docs/guide.md)** for full documentation. See
[`examples/configuration.cpp`](examples/configuration.cpp) for a model and
validation walkthrough, and [`examples/tool_host.cpp`](examples/tool_host.cpp)
for a complete multi-tool host.

## Requirements

- GCC 16.2 or newer with C++26 reflection.
- CMake 3.30 or newer.

## Add it to your project

With FetchContent:

```cmake
include(FetchContent)
FetchContent_Declare(
  schemacpp
  GIT_REPOSITORY https://github.com/crybo-rybo/schemacpp.git
  GIT_TAG v0.10.0
)
FetchContent_MakeAvailable(schemacpp)
target_link_libraries(my_app PRIVATE schemacpp::schemacpp)
```

Or install it (`cmake --install build/dev --prefix <prefix>`) and use
`find_package(schemacpp 0.10 CONFIG REQUIRED)`.

The `schemacpp::schemacpp` target turns on C++26 and `-freflection` for you.
For a C++23 target that only needs JSON, link `schemacpp::json` instead. It
still needs GCC 16.2 or newer, like the rest of the package.
schemacpp is pre-1.0, so minor releases may change the API.

**Upgrading from v0.9.x.** The new codec options preserve the existing defaults.
Rebuild consumers with the matching JSON library. If you use structured
bindings for `Error` or `DecodeOptions`, include the new trailing fields.
When taking the address of [an overloaded encoder](docs/guide.md#encoding),
specify the function pointer type.

For versions before the v0.9.0 rename, see the
[migration table](https://github.com/crybo-rybo/schemacpp/releases/tag/v0.9.0).

## Build and test

```sh
cmake --workflow --preset dev      # configure, build, and run development tests
cmake --workflow --preset release  # also check compile-fail diagnostics
scripts/check.sh                   # formatting, static checks, and the tests
scripts/format.sh --fix            # format the sources
```

Set `CXX` on the first configure if `g++` is not GCC 16.2. The other presets
are `release`, `asan`, `tsan`, and `coverage`.

## License

[MIT](LICENSE)
