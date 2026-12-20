// EXPECT: cannot combine scrydantic::extra with scrydantic::name
#include <map>
#include <scrydantic/codec.hpp>
#include <string>

struct Event {
  [[ = scrydantic::extra, = scrydantic::name{"more"} ]] std::map<std::string, int> rest;
};

constexpr auto schema = scrydantic::schema_v<Event>;
