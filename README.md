# Scrydantic

Pydantic-style JSON for C++26. Declare a plain struct and Scrydantic uses
static reflection to give you its JSON Schema, a strict decoder that reports
every problem with its path, and a canonical encoder. Annotate a function and
it becomes a tool that a model, or any other JSON client, can call.

There is no code generator, no macros, and no dependency beyond the standard
library.

```cpp
#include <scrydantic/scrydantic.hpp>

struct [[= scrydantic::tag{"circle"}]] Circle { double radius; };
struct [[= scrydantic::tag{"square"}]] Square { double side; };

struct Drawing {
  std::vector<std::variant<Circle, Square>> shapes;
};

// The schema is a compile-time string.
constexpr std::string_view schema = scrydantic::schema_v<Drawing>;

// Decoding is strict, and one call reports every issue it finds.
auto drawing = scrydantic::decode<Drawing>(
    R"({"shapes":[{"type":"circle","radius":"big"},{"type":"hex"}]})");
// drawing.error().message:
//   $.shapes[0].radius must be a number
//   $.shapes[1].type must be one of: circle, square

// Encoding writes canonical JSON.
auto json = scrydantic::encode(Drawing{.shapes = {Circle{1.5}, Square{2}}});
// json->text:
//   {"shapes":[{"radius":1.5,"type":"circle"},{"side":2,"type":"square"}]}
```

Tools work the same way. The parameter list becomes the input schema, and the
handler decodes the arguments, calls the function, and encodes the result:

```cpp
namespace tools {
[[= scrydantic::tool{"Add two integers"}]]
int add(int a, int b) { return a + b; }
}

auto bound = scrydantic::bind<^^tools>();
bound[0].name;                    // "add"
bound[0].input_schema.text;       // {"additionalProperties":false,"properties":{"a":...
bound[0].invoke(R"({"a":2,"b":3})")->text;  // "5"
```

## What it provides

- **Reflected models and containers:** Plain aggregates, enums, optionals,
  tagged and kind-dispatched `std::variant`, vectors, arrays, sets, tuples,
  string-keyed maps, protocol `literal` values, recursive models, raw `Json`
  payloads, and custom `adapter<T>` conversions for non-aggregate domain types.
- **Compile-time JSON Schema:** Generates canonical `schema_v<T>` strings at
  compile time, with recursive `$defs` and optional compact reference sharing
  (`SchemaMode::compact`).
- **Annotations, validation, and normalization:** Field renaming (`name`,
  `alias`, `rename_all`), `flatten`, `transparent`, `skip`, `extra`,
  `skip_null`, `default_on_error`, declarative constraints (`range`, `length`,
  `items`, `properties`, `multiple_of`), decode-time normalizers, and custom
  member or class validators.
- **Strict decoding and structured errors:** Reports structured issues with
  JSONPath and RFC 6901 JSON Pointer locations, parser positions, optional
  duplicate-key rejection, scalar/structure coercion, and separate host vs.
  model-safe diagnostics.
- **Partial updates and field visitation:** Reflected `patch_t<T>`, `diff`,
  `apply_patch`, and compile-time/runtime field visitors.
- **Tool binding and dispatch:** Turn annotated functions, member functions, or
  plain callables into `BoundTool`s and `ToolSet` registries with typed
  argument decoding, context suppliers, and result validation.
- **Standalone C++23 JSON core:** Link `scrydantic::json` and include
  `<scrydantic/json.hpp>` for parsing, `JsonView` inspection, JSON Pointers,
  and canonical or pretty formatting without C++26 reflection.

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
  scrydantic
  GIT_REPOSITORY https://github.com/crybo-rybo/scrydantic.git
  GIT_TAG v0.8.1
)
FetchContent_MakeAvailable(scrydantic)
target_link_libraries(my_app PRIVATE scrydantic::scrydantic)
```

Or install it (`cmake --install build/dev --prefix <prefix>`) and use
`find_package(scrydantic 0.8 CONFIG REQUIRED)`.

The `scrydantic::scrydantic` target turns on C++26 and `-freflection` for you.
For a C++23 target that only needs JSON, link `scrydantic::json` instead. It
still needs GCC 16.2 or newer, like the rest of the package.
Scrydantic is pre-1.0, so minor releases may change the API.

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
