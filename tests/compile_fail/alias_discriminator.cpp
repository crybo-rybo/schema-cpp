// EXPECT: has the JSON key "kind", which carries the variant's tag
#include <scrydantic/codec.hpp>
#include <variant>

struct[[ = scrydantic::tag{"event"}, = scrydantic::tag_key{"kind"} ]] Event {
  [[= scrydantic::alias{"kind"}]] int id;
};

constexpr auto schema = scrydantic::schema_v<std::variant<Event>>;
