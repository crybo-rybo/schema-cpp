// EXPECT: does not satisfy schemacpp::Encodable: Counter::value:
#include <cstdint>
#include <schemacpp/codec.hpp>
#include <variant>

// Two integer types are both a JSON integer. Only an integer and a
// floating-point alternative share the numbers.
struct Counter {
  std::variant<std::int16_t, std::int32_t> value;
};

schemacpp::Result<schemacpp::Json> encode_counter(const Counter& counter) {
  return schemacpp::encode_verbatim(counter);
}
