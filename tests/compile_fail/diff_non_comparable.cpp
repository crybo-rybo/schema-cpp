// EXPECT: schemacpp::diff requires equality-comparable replacement values
#include <schemacpp/codec.hpp>

struct Child {
  int id;
};

struct Parent {
  Child child;
};

auto changes = schemacpp::diff(Parent{}, Parent{});
