// EXPECT: Lamp does not satisfy schemacpp::Toolbox: Lamp::dim has parameter `self`
#include <memory>
#include <schemacpp/tools.hpp>

struct Lamp {
  int level{};

  // The explicit object parameter is the toolbox, not an argument.
  [[= schemacpp::tool{"Dim the lamp"}]] int
      dim([[= schemacpp::name{"lamp"}]] this Lamp& self, int by) {
    return self.level -= by;
  }
};

auto bind_tools() { return schemacpp::bind(std::make_shared<Lamp>()); }
