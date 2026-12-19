// EXPECT: std::variant<Circle> is not a plain aggregate, so it has no JSON object keys
#include <scrydantic/codec.hpp>
#include <variant>

// declaration_order_v indexes keys_v, fields_v, and field_members_v, so it
// takes what they take: a variant has no object fields of its own.
struct[[= scrydantic::tag{"circle"}]] Circle {
  double radius{};
};

static_assert(scrydantic::declaration_order_v<std::variant<Circle>>.size() == 1);
