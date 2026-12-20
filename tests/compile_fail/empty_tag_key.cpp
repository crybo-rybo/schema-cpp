// EXPECT: schemacpp::tag_key must not be empty
#include <schemacpp/codec.hpp>
#include <string>

// An empty key names nothing; leave the annotation out for "type".
struct[[ = schemacpp::tag{"form"}, = schemacpp::tag_key{""} ]] FormRequest {
  std::string message;
};

static_assert(!schemacpp::schema_v<FormRequest>.empty());
