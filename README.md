# Scrydantic

Pydantic-style JSON for C++26. Declare a plain struct and Scrydantic uses
static reflection to give you its JSON Schema, a strict decoder that reports
up to 64 issues with their paths, and a canonical encoder. Annotate a function and
it becomes a tool that a model, or any other JSON client, can call.

Models need no code generation or macros. The library depends only on the
standard library.

See the [guide index and migration notes](docs/compatibility.md) for
examples and changes since 0.8.1. The examples here use this checkout.
The tagged version below predates the new APIs.

## Start with a model

The [configuration example](examples/configuration.cpp) reads a host, a port,
a nullable timeout and an optional label. Run it from the repository root
with GCC 16.2 or newer and CMake 3.30 or newer.

```sh
cmake -S . -B build/start -G Ninja -DSCRYDANTIC_BUILD_TESTS=OFF
cmake --build build/start --target scrydantic_configuration_example
build/start/examples/scrydantic_configuration_example
```

An initializer lets the input omit a key. The type determines whether its
value may be null.

| Declaration | Missing key | JSON `null` | Encoded key |
|---|---|---|---|
| `int n;` | error | error | always |
| `int n{1};` | use 1 | error | always |
| `std::optional<int> n;` | error | empty | always, null when empty |
| `std::optional<int> n{};` | empty | empty | always, null when empty |
| `[[= scrydantic::skip_null]] std::optional<int> n;` | empty | empty | omitted when empty |

By default, `decode` trusts omitted defaults and reports up to 64 input
issues with paths. The example prints errors at `$.port` and `$.timeout`.
Use `validate` to check constraints and validators on a complete C++ value,
including its defaults. `encode` checks JSON representability and writes
the value. `encode_checked` does both. `pattern` and `format` describe the schema
only. The [guide](docs/guide.md#decoding-and-errors) shows how to opt into
checking missing and recovered values during decoding.

## Variants and tools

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

**[Read the guide](docs/guide.md)** for the supported types, the annotations,
constraints and validators, error handling, [partial updates](docs/guide.md#partial-updates),
[field visitation](docs/guide.md#field-visitation-and-metadata), and tool binding.
[`examples/tool_host.cpp`](examples/tool_host.cpp) is a small host for a few
annotated functions: it lists each tool's schemas, calls tools by name, and
handles each way a call can fail, a tool that throws included.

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
For a program that only needs JSON, link `scrydantic::json` and include
`<scrydantic/json.hpp>`, which compiles in C++23 mode without reflection. The
package still requires GCC 16.2 or newer for every target, so build that
program with the same compiler. Scrydantic is pre-1.0, so a minor release
can change the API. [Compatibility and migration](docs/compatibility.md)
covers public headers, build targets and upgrade checks.

## Build and test

```sh
cmake --workflow --preset dev      # configure, build, and run development tests
cmake --workflow --preset release  # also check compile-fail diagnostics
scripts/check.sh                   # formatting, static checks, and the tests
scripts/format.sh --fix            # format the sources
```

Set `CXX` on the first configure if `g++` is not GCC 16.2. The other presets
are `release`, `asan`, `tsan`, and `coverage`.

To compare runtime, allocations, compile cost, and schema size, run
[`scripts/benchmarks.py`](docs/benchmarks.md) from a quiet machine.

## License

[MIT](LICENSE)
