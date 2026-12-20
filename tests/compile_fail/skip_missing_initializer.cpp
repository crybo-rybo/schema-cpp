// EXPECT: scrydantic::skip requires a default member initializer
#include <scrydantic/codec.hpp>

struct User {
  [[= scrydantic::skip]] int id;
};

constexpr auto schema = scrydantic::schema_v<User>;
