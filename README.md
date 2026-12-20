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

## Models, validation, and schemas

Annotate plain C++ structs with constraints and serialization rules. Using
`schemacpp::annotations` brings only the annotation types into scope, leaving
the rest of `schemacpp` qualified:

```cpp
#include <schemacpp/schemacpp.hpp>

using namespace schemacpp::annotations;

struct ServerConfig {
  [[= length{.min = 1}]]
  std::string host;

  [[= range{.min = 1, .max = 65535}]]
  int port = 443;

  [[= skip_null]]
  std::optional<std::string> tls_cert{};
};

// The JSON Schema is computed at compile time.
constexpr std::string_view schema = schemacpp::schema_v<ServerConfig>;

// Strict decoding reports every error in a single pass.
const char* invalid_json = R"({
  "host": "",
  "port": 70000
})";
auto decoded = schemacpp::decode<ServerConfig>(invalid_json);
// decoded.error().message:
//   $.host must have at least 1 character
//   $.port must be at most 65535

// Canonical encoding writes sorted keys and omits empty skip_null optionals.
ServerConfig config{.host = "api.example.com"};
auto encoded = schemacpp::encode(config);
// encoded->text:
//   {"host":"api.example.com","port":443}
```

Discriminated unions work with `std::variant` and `tag` (default discriminator
key `"type"`, customizable via `tag_key` and `default_tag`):

```cpp
struct [[= tag{"circle"}]] Circle {
  [[= range{.exclusive_min = 0.0}]]
  double radius;
};

struct [[= tag{"square"}]] Square {
  [[= range{.exclusive_min = 0.0}]]
  double side;
};

using Shape = std::variant<Circle, Square>;

Shape shape = Circle{.radius = 1.5};
auto encoded = schemacpp::encode(shape);
// encoded->text:
//   {"radius":1.5,"type":"circle"}

const char* invalid_shape = R"({"type": "hex"})";
auto decoded = schemacpp::decode<Shape>(invalid_shape);
// decoded.error().message:
//   $.type must be one of: circle, square
```

## LLM & MCP tools

Annotate functions with `[[= tool{...}]]` and reflect a namespace (`^^tools`)
or a stateful class toolbox to bind them. Parameter names, constraints, and
defaults become the input schema automatically:

```cpp
namespace tools {

[[= tool{"Search documentation articles"}]]
std::vector<std::string> search_docs(
    [[= description{"Search query"}]]
    std::string query,
    [[= range{.min = 1, .max = 50}]]
    int limit = 10) {
  return lookup_articles(query, limit);
}

} // namespace tools

// Reflect the namespace at compile time and register all annotated tools.
auto bound = schemacpp::bind<^^tools>();
auto registry = schemacpp::ToolSet<>::make(std::move(bound));

// Inspect generated schemas for MCP / LLM tool manifests.
const auto* search = registry->find("search_docs");
// search->input_schema.text (compact JSON, wrapped here for readability):
//   {"additionalProperties":false,
//    "properties":{"limit":{"maximum":50,"minimum":1,"type":"integer"},
//                  "query":{"description":"Search query","type":"string"}},
//    "required":["query"],"type":"object"}

// Dispatch by name: decodes & validates arguments, calls the function, encodes the result.
const char* valid_args = R"({"query": "reflection"})";
auto ok = registry->invoke("search_docs", valid_args);

const char* invalid_args = R"({"query": "reflection", "limit": 99})";
auto err = registry->invoke("search_docs", invalid_args);
// err.error().model_message:
//   $.limit must be at most 50
```

## Capabilities

### JSON codec & validation
- **Types:** Plain aggregates, scoped enums, `std::optional`, `std::vector`,
  base64 binary `std::vector<std::byte>` (`contentEncoding: "base64"`),
  `std::inplace_vector`, `std::array`, `std::set` / `std::unordered_set`,
  `std::pair` / `std::tuple`, `std::map` / `std::unordered_map` /
  `std::flat_map`, recursive models via `std::indirect`, protocol `literal`
  values, untagged and tagged `std::variant` unions (`tag`, `tag_key`,
  `default_tag`), raw `Json` / `JsonObject` / `JsonArray` passthrough, and
  custom `adapter<T>` conversions.
- **Serde-style attributes:** `rename_all` (`camel_case`, `pascal_case`,
  `kebab_case`, `screaming_snake_case`), `name`, `alias`, `flatten`,
  `transparent` newtype wrappers, `skip`, `extra`, `skip_null` / `emit_null`,
  `ignore_unknown`, and `default_on_error` with fallback logging.
- **Constraints & validators:** `range`, `multiple_of`, `length`, `items`,
  `properties`, decode-time `normalize<&fn>`, custom validators (`check<&fn>`,
  `[[= validator]]`), and standalone `validate()`.
- **Decoding & diagnostics:** Multi-error JSONPath and RFC 6901 JSON Pointer
  diagnostics, `Error` equality, `std::string_view` error builders (`fail`,
  `rejection`, `tool_error`), and `constexpr` `to_string` helpers for
  `IssueKind`, `ErrorStage`, and `JsonErrorKind`. Decode directly from text,
  `Json`, `JsonView`, or borrowed `JsonRef` handles without re-parsing. Use
  [`DecodeOptions`](docs/guide.md#decoding-and-errors) to
  coerce stringified values (`coerce_scalars`, `coerce_structures`), reject
  duplicate keys (`reject_duplicate_keys`), check defaults
  (`validate_defaults`), require explicit keys even for defaulted members
  (`require_all_members`), or store embedded `Json` in canonical form
  (`canonicalize_json`).
- **Encoding:** Pass [`EncodeOptions`](docs/guide.md#encoding) to `encode`,
  `encode_into`, `encode_checked`, or `encode_checked_into` for canonical
  floating-point numbers while optionally preserving embedded `Json` byte for
  byte; use `encode_pretty` / `encode_pretty_into` for indented output or
  `encode_verbatim` / `encode_verbatim_into` / `encode_verbatim_checked` /
  `encode_verbatim_checked_into` for shortest round-trip numbers and verbatim
  payloads.

### Compile-time JSON Schema
- `schema_v<T>` and `input_schema_v<Args>` as `constexpr std::string_view`,
  including `$defs` / `$ref` for recursive types and optional
  `SchemaMode::compact` reference sharing.
- `anyOf` / `oneOf`, `default`, `title`, `description`, `format`, `deprecated`,
  custom keywords (`keyword` / `keyword_string`), and MCP-compatible titled
  enum schemas.
- `pattern` is emitted in the schema only; enforce regex checks in a custom
  validator if needed.

### LLM & MCP tool calling
- Bind free functions, namespaces, plain callables (`make_tool`), or stateful
  class toolboxes (`std::shared_ptr<T>`) with `[[= tool{...}]]`.
- Auto-generated `input_schema` and `output_schema`, `O(1)` `ToolSet` name
  dispatch (`find`, `contains`, `size`, `empty`), dependency-injected call
  contexts, refusable `supplier<Param, Context>` extractors (auth, DB handles,
  `std::stop_token`), automatic result validation, parsed `JsonView` / borrowed
  `JsonRef` / zero-copy `const Json&` invocation without re-parsing, and a
  lightweight `<schemacpp/bound_tool.hpp>` header without reflection
  dependencies for tool-host interfaces.
- Separate host `message` vs. model-safe `model_message` errors for agent retry
  loops, plus library-author primitives (`arguments_t`, `apply`, `try_apply`
  with or without context, `describe`, `annotated_functions_of`) for building
  MCP servers, JSON-RPC handlers, HTTP routes, or CLIs.

### Partial updates, introspection & JSON core
- Auto-generated `patch_t<T>`, `diff`, `apply_patch`, and compile-time
  `patch_diagnostic<T>()` for HTTP `PATCH` / partial updates with
  absent/null/value semantics and transactional validation.
- Compile-time metadata and visitation (`fields_v`, `keys_v`, `tags_v`,
  `field_members_v`, `declaration_order_v`, `enumerators_v`, `enumerator_name`,
  `enumerator_named`, `for_each_field`, `for_each_key_value`,
  `for_each_change`) with concise single `static_assert` diagnostics.
- Standalone C++23 JSON core (`schemacpp::json`, `<schemacpp/json.hpp>`) with a
  strict parser, `JsonView` and `JsonRef` (`key_at`, `value_at`,
  `to_json_into`, random-access `elements()`/`members()`, `JsonView == JsonRef`,
  `to_string(JsonKind)`), RFC 6901 JSON Pointers, `constexpr` `compact_json`,
  `is_valid_json`, `is_valid_utf8`, `encode_base64`, and `decode_base64`,
  structured `Error::json_error`
  (`JsonErrorKind` such as `invalid_utf8` or `duplicate_key`), and canonical or
  pretty formatting.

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
  GIT_TAG v0.11.0
)
FetchContent_MakeAvailable(schemacpp)
target_link_libraries(my_app PRIVATE schemacpp::schemacpp)
```

Or install it (`cmake --install build/dev --prefix <prefix>`) and use
`find_package(schemacpp 0.11 CONFIG REQUIRED)`.

The `schemacpp::schemacpp` target turns on C++26 and `-freflection` for you.
For a C++23 target that only needs JSON, link `schemacpp::json` instead. It
still needs GCC 16.2 or newer, like the rest of the package.
schemacpp is pre-1.0, so minor releases may change the API.

**Upgrading from v0.10.x.** The installed package requires a matching minor
version. Update your CMake version request to `0.11` and rebuild consumers
with the matching JSON library. Existing qualified annotations such as
`schemacpp::range` still work. You can now import just the annotations with
`using namespace schemacpp::annotations;`.

For earlier releases, see the
[v0.10.0 upgrade notes](https://github.com/crybo-rybo/schemacpp/releases/tag/v0.10.0)
and the [v0.9.0 migration table](https://github.com/crybo-rybo/schemacpp/releases/tag/v0.9.0).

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
