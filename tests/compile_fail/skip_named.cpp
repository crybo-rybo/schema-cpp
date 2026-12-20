// EXPECT: cannot combine scrydantic::skip with scrydantic::name
#include <scrydantic/codec.hpp>

struct User {
  [[ = scrydantic::skip, = scrydantic::name{"id"} ]] int employee_id{};
};

constexpr auto schema = scrydantic::schema_v<User>;
