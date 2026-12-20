// EXPECT: cannot combine scrydantic::extra with scrydantic::ignore_unknown
#include <map>
#include <scrydantic/codec.hpp>
#include <string>

struct[[= scrydantic::ignore_unknown]] Event {
  [[= scrydantic::extra]] std::map<std::string, int> rest;
};

constexpr auto schema = scrydantic::schema_v<Event>;
