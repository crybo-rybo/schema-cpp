// EXPECT: schemacpp::title must not be empty
#include <schemacpp/codec.hpp>
#include <string>

// An empty title labels nothing; leave the annotation out instead.
struct Profile {
  [[= schemacpp::title{""}]] std::string name;
};

static_assert(!schemacpp::schema_v<Profile>.empty());
