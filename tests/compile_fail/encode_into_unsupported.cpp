// EXPECT: does not satisfy schemacpp::Encodable: Counter::value:
#include <cstdint>
#include <schemacpp/codec.hpp>
#include <string>
#include <variant>

// Two integer types are both a JSON integer. Only an integer and a
// floating-point alternative share the numbers.
struct Counter {
  std::variant<std::int16_t, std::int32_t> value;
};

schemacpp::Status append_counter(const Counter& counter, std::string& output) {
  return schemacpp::encode_into(counter, output, {.validate = true});
}
