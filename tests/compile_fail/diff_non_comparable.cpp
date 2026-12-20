// EXPECT: scrydantic::diff requires equality-comparable replacement values
#include <scrydantic/codec.hpp>

struct Child {
  int id;
};

struct Parent {
  Child child;
};

auto changes = scrydantic::diff(Parent{}, Parent{});
