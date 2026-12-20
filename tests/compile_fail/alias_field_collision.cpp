// EXPECT: has members user_id and handle that both map to the JSON key "userId"
#include <scrydantic/codec.hpp>

struct[[= scrydantic::rename_all{scrydantic::camel_case}]] User {
  int user_id;
  [[ = scrydantic::name{"login"}, = scrydantic::alias{"userId"} ]] int handle;
};

constexpr auto schema = scrydantic::schema_v<User>;
