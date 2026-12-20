// EXPECT: scrydantic::extra requires a std::map or std::unordered_map with std::string
// keys
#include <scrydantic/codec.hpp>

struct Event {
  [[= scrydantic::extra]] int rest;
};

constexpr auto schema = scrydantic::schema_v<Event>;
