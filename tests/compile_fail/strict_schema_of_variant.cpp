// EXPECT: is not a JSON object, which the root of a strict schema must be; make it a
// member of a struct
#include <schemacpp/codec.hpp>
#include <string_view>
#include <variant>

// OpenAI rejects "anyOf" at the root of a schema.
struct[[= schemacpp::tag{"circle"}]] Circle {
  double radius{};
};
struct[[= schemacpp::tag{"square"}]] Square {
  double side{};
};

constexpr std::string_view schema =
    schemacpp::schema_v<std::variant<Circle, Square>, schemacpp::SchemaMode::strict>;
