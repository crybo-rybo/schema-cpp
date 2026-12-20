// EXPECT: does not satisfy schemacpp::Decodable: Volume::level:
#include <cstdint>
#include <schemacpp/codec.hpp>

// A minimum above the maximum admits nothing.
struct Volume {
  [[= schemacpp::range{.min = 10, .max = 1}]] std::int32_t level{};
};

schemacpp::Result<Volume> decode_volume(const schemacpp::Json& json) {
  return schemacpp::decode<Volume>(json);
}
