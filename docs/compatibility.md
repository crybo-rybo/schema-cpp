# Compatibility and migration from 0.8.1

This guide describes the source tree. The additions below are **unreleased**.
The [0.8.1 tag](https://github.com/crybo-rybo/scrydantic/tree/v0.8.1) remains
the baseline. To try the additions, build this checkout or pin its commit.
The version macros still identify 0.8.1 until maintainers cut a release.

## Where to start

| Task | Guide | Compiled example |
|---|---|---|
| Read and write a model | [Models](guide.md#models) and [errors](guide.md#decoding-and-errors) | [Configuration](../examples/configuration.cpp) |
| Inspect raw JSON | [Working with raw JSON](guide.md#working-with-raw-json) | [C++23 consumer](../tests/package/json.cpp) |
| Apply a partial update | [Partial updates](guide.md#partial-updates) | [Booking update](../examples/partial_update.cpp) |
| Host tools | [Tools](guide.md#tools) | [Registry](../examples/tool_host.cpp) and [request envelope](../examples/tool_envelope.cpp) |
| Extend a library | [Domain types](guide.md#adapting-a-domain-type) and [library authors](guide.md#for-library-authors) | [Catalog ID](../examples/catalog_id.cpp) |

## Public surface

The repository build requires GCC 16.2 or newer and CMake 3.30 or newer.
Installed packages and subdirectory builds expose the same two targets. Both
check the consumer's compiler too, so a consumer of either target needs GCC
16.2 or newer. "Compiled C++23" means that `scrydantic::json` accepts
`-std=c++23` without reflection, not that it supports older toolchains.
Include the headers below under `scrydantic/`. Use the `scrydantic` namespace.

| Target | Headers | Entry points |
|---|---|---|
| `scrydantic::json`, compiled C++23 | `json.hpp` | `Json`, `JsonView`, `JsonRef`, `JsonKind`, `JsonParseOptions`, text validation, escaping and number formatting |
| `scrydantic::json` | `error.hpp`, `version.hpp` | `Result<T>`, `Status`, `Error`, `Issue`, `IssueKind`, `ErrorStage`, `JsonLocation`, `json_path`, `json_pointer`, error factories and version macros |
| `scrydantic::scrydantic`, C++26 with `-freflection`, includes the core | `scrydantic.hpp` | Umbrella header for the full public API |
| `scrydantic::scrydantic` | `annotations.hpp`, `decode_options.hpp` | Model and tool annotations, `literal`, `DecodeOptions`, `RecoveryHandler` |
| `scrydantic::scrydantic` | `codec.hpp`, `field_descriptor.hpp` | `SupportedValue`, `Encodable`, `Decodable`, `ToolArguments`, `schema_v`, `input_schema_v`, `SchemaMode`, `decode`, `validate`, encoders, `adapter`, `patch_t`, `diff`, `apply_patch`, field visitors, `FieldDescriptor`, enum and tag metadata |
| `scrydantic::scrydantic` | `tools.hpp`, `bound_tool.hpp` | `ToolHandlerFor`, `Toolbox`, `bind`, `describe`, `make_tool`, `bind_handler`, `ToolSet`, `ToolDescriptor`, `BoundTool`, `ToolFunction`, `supplier`, `arguments_t`, `apply`, `try_apply`, `encode_tool_result` |
| `scrydantic::scrydantic` | `diagnostics.hpp` | Concept diagnostics, tool diagnostics and `default_diagnostic` |

The [guide](guide.md) defines supported behavior for these entry points.
Headers under `detail/`, the `detail` namespace, generated type names, internal
CMake targets and accidental transitive includes are implementation details.
Program against structured fields and public concepts. Compiler diagnostics,
diagnostic prose, allocation counts and benchmark timings can change.

Before 1.0 a minor version can change the API. CMake package selection uses
`SameMinorVersion`. For example, `find_package(scrydantic 0.8 CONFIG REQUIRED)`
selects a compatible 0.8 package. `SCRYDANTIC_VERSION_MAJOR`,
`SCRYDANTIC_VERSION_MINOR` and `SCRYDANTIC_VERSION_PATCH` supply the components
of `SCRYDANTIC_VERSION` and `SCRYDANTIC_VERSION_STRING`. The project makes no cross-version ABI promise.
Future stability guarantees and the next version number remain release decisions.

## Moving an existing application

1. **Rebuild the core and every consumer together.** Public record layouts and
   handler storage changed. Revisit structured bindings that unpack all of
   `Issue`, `Error`, `DecodeOptions`, `ToolDescriptor` or `BoundTool`. Handle new
   enumerators in exhaustive switches. Prefer named fields. Review stored
   function pointers if you select a specific overload of `JsonView::parse`.
   `&scrydantic::apply_patch<Model>` is now ambiguous, because a consuming
   overload joined the reusable one. Name the reusable form with an explicit
   pointer type:

   ```cpp
   using Apply = scrydantic::Status (*)(Model&, const scrydantic::patch_t<Model>&);
   Apply apply = &scrydantic::apply_patch<Model>;
   ```

   `Issue` gained `from_default` and `unknown_key`, and its defaulted `==`
   compares them too. A test that compares a whole `Issue` against one built
   by hand must set them, or compare `kind`, `path` and `reason` instead.
2. **Keep current wire settings first.** A missing member uses its initializer
   or is required. An optional accepts null. `skip_null` clears an omitted
   optional and suppresses an empty one on output. `default_on_error` still
   opts into recovery. Scalar and structure coercion remain off. Duplicate
   decoded keys still keep the last value. Text decoding borrows its input
   for the duration of the call. Keep that storage alive and unchanged,
   including in user callbacks. A parsed `JsonView` owns its document.
3. **Compare schemas and actual payloads separately.** The default
   `SchemaMode::standard` shares recursive definitions. A schema default
   depends on what can be evaluated at compile time. A constraint in a
   schema can describe a stricter value than a trusted initializer.
   Check `required`, nullable branches, field names, discriminators,
   defaults and both sides of tool calls before updating snapshots.
4. **Check failures at the host boundary.** Log `message` privately. Only
   expose a nonempty `model_message` to the model. Inspect `stage`, issue
   `kind` and `path` for routing. An unknown key still points at the parent.
   Its decoded spelling is in `unknown_key`. `truncated` records a discarded
   issue beyond the limit of 64. Parser locations use a zero-based byte
   offset and one-based line and code-point column.

### Choosing new behavior

| Need | How to opt in | What to test |
|---|---|---|
| Check omitted or recovered initializers | `DecodeOptions{.validate_defaults = true}` | A bad initializer sets `from_default` and suppresses the model message. `default_diagnostic<T>()` catches provable conflicts at compile time. |
| Validate a complete value before writing | `encode_checked` or `encode_verbatim_checked` | Plain `encode` still checks JSON representability. Validators can reject manually edited values. |
| Avoid repeated schema expansion | `schema_v<Model, SchemaMode::compact>` and matching tool calls | Consumers must resolve local `$ref` references. Compare resolved constraints as well as bytes. |
| Read legacy keys | `[[= scrydantic::alias{"old"}]]` | Encoding, schemas and field visits use the canonical name. Two spellings in one object give `conflicting_member`. |
| Reject repeated JSON names | `reject_duplicate_keys` on parse or decode options | `"a"` and `"\u0061"` count as duplicates. Aliases are a separate field-level policy. |
| Reuse a string | `encode_into` or `encode_verbatim_into` | These append. Clear the buffer between messages if you want replacement. |
| Edit or inspect fields | `for_each_key_value`, `for_each_change`, `diff` | With a writable model the key visitor can mutate members. Validate after editing. |
| Compose or host tools | Mixed `ToolSet::make`, `title`, `deprecated`, `encode_tool_result` | Keep the supplier's outer result separate from the handler's own result. |
| Map an external type | Specialize `adapter<T>` in a shared header | Include it before any use. Check both conversion directions, ownership and nested paths. |

For example, `decode` trusts a zero initializer even when the minimum is
one. A strict boundary can ask for an error immediately.

```cpp
struct Batch {
  [[= scrydantic::range{.min = 1}]] int count{};
};
auto trusted = scrydantic::decode<Batch>("{}"); // count is zero
auto checked = scrydantic::decode<Batch>("{}", {.validate_defaults = true});
// checked.error().issues.front().from_default is true
```

### New model and JSON features

- `normalize<&fn>` changes supplied values during decoding. A member
  normalizer precedes its own constraints. A class normalizer can alter
  the complete object, so its members are checked again. Typed validation
  and encoding leave the model unchanged.
- `skip` keeps initialized application state out of the wire format.
  `extra` collects extension properties in one string-keyed map. Check
  `additionalProperties` and ensure extension keys never shadow known
  spellings. Generated patches still target only declared JSON fields.
- `literal<"2.0">` gives a fixed `const` field. Use `properties` to bound
  the number of entries in a map. String-keyed `std::flat_map` joins
  `std::map` and `std::unordered_map`. For boolean flags, choose an
  addressable mapped container as described in the [map guide](guide.md#models).
- Sets produce unique arrays. Review custom comparators and test duplicate
  inputs. Pairs and tuples use `prefixItems` and exact lengths. Check that
  your schema consumer understands this keyword. `std::span` is encode-only.
- A `JsonView` range keeps its document alive. Iterated `JsonRef` values
  and keys borrow it. For a child you need to keep, use `at`, `find` or
  `at_pointer` on the owning view. Equality compares JSON values. Use
  `source()` when the original spelling matters. `to_pretty_json` and
  `encode_pretty` add indentation to canonical output.

**Numbers and raw JSON.** Quoted numbers require `coerce_scalars` and a
complete JSON number. Native values retain their existing type and range
checks. Canonical output sorts keys and rewrites number spellings. A
number outside exact 64-bit integer or `double` precision may lose digits.
Use `Json` and `encode_verbatim` for an original raw fragment. Converting a
number to a C++ scalar already discarded the original spelling.

**Patches.** Existing outer-optional syntax remains valid. Omission leaves
a member alone, explicit null clears a nullable value, and a supplied
object replaces the whole nested object. `omit_field`, `clear_field` and
`set_field` make these intentions explicit. Pass a reusable patch as an
lvalue. An rvalue can be consumed even on validation failure. Applying
a patch to a model with validation checks still requires a copy of the model.

## Release checks

- Run `cmake --workflow --preset release` for standalone header builds,
  negative diagnostics, compiled examples, both multi-translation-unit link
  orders and the [model contract matrix](../tests/codec/model_contract_tests.cpp).
  Check schema snapshots for default, compact, recursive and tool schemas.
- Run `asan` and `tsan` workflows and the ordinary optimized Release build.
  Compare performance with the same fixtures, options and compiler.
- Follow the [package job](../.github/workflows/ci.yml) to build and run
  [both consumers](../tests/package) using an installed prefix and a
  source subdirectory. The JSON target must compile the C++23 client
  without reflection.
- Review source, ABI, wire and schema changes separately. Record new opt-ins
  and any required migrations here before selecting a version or tag.
