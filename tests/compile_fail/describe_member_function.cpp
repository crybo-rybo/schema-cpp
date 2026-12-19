// EXPECT: scrydantic::describe<^^Lamp::switch_on>(): Lamp::switch_on is a non-static
#include <scrydantic/tools.hpp>

// A non-static member function needs an object to be called on, which only a
// toolbox binding supplies.
struct Lamp {
  [[= scrydantic::tool{"Switch the lamp on"}]] bool switch_on() { return true; }
};

auto describe_tools() { return scrydantic::describe<^^Lamp::switch_on>(); }
