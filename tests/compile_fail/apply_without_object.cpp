// EXPECT: schemacpp::apply<^^Lamp::dim>(): Lamp::dim is a non-static member function
#include <schemacpp/tools.hpp>

struct Lamp {
  int level{};
  int dim(int by) { return level -= by; }
};

// A non-static member function has an argument object, but no object to call
// it on here.
auto dim_lamp() {
  return schemacpp::apply<^^Lamp::dim>(schemacpp::arguments_t<^^Lamp::dim>{.by = 1});
}
