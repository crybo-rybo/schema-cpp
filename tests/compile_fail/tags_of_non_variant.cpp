// EXPECT: Circle is not a std::variant, so it has no tags
#include <schemacpp/codec.hpp>

// A tag applies inside a variant only, so a lone tagged class has no tags to list.
struct[[= schemacpp::tag{"circle"}]] Circle {
  double radius{};
};

static_assert(schemacpp::tags_v<Circle>.size() == 1);
