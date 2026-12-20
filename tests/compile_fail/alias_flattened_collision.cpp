// EXPECT: has members left.id and right.name that both map to the JSON key "legacy"
#include <scrydantic/codec.hpp>

struct Left {
  [[= scrydantic::alias{"legacy"}]] int id;
};

struct Right {
  [[= scrydantic::alias{"legacy"}]] int name;
};

struct Item {
  [[= scrydantic::flatten]] Left left;
  [[= scrydantic::flatten]] Right right;
};

constexpr auto schema = scrydantic::schema_v<Item>;
