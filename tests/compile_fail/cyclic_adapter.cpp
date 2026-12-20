// EXPECT: has a cyclic scrydantic::adapter wire_type
#include <scrydantic/codec.hpp>

class Cycle {
public:
  Cycle() = default;
};

template <> struct scrydantic::adapter<Cycle> {
  using wire_type = Cycle;
  static scrydantic::Result<Cycle> from_wire(Cycle);
  static scrydantic::Result<Cycle> to_wire(const Cycle&);
};

auto schema = scrydantic::schema_v<Cycle>;
