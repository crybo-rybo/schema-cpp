// EXPECT: has more than one scrydantic::extra member after flattening
#include <map>
#include <scrydantic/codec.hpp>
#include <string>

struct Payload {
  [[= scrydantic::extra]] std::map<std::string, int> extensions;
};

struct Event {
  [[= scrydantic::flatten]] Payload data;
  [[= scrydantic::extra]] std::map<std::string, int> rest;
};

constexpr auto schema = scrydantic::schema_v<Event>;
