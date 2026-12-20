// EXPECT: schemacpp::format must not be empty
#include <schemacpp/schemacpp.hpp>
#include <string>

struct Event {
  [[= schemacpp::format{""}]] std::string when;
};

constexpr auto schema = schemacpp::schema_v<Event>;
