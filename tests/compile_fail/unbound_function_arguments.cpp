// EXPECT: schemacpp::apply<^^catalog::weigh>(): catalog::weigh has the unnamed
#include <schemacpp/tools.hpp>

namespace catalog {
// An argument synthesized from a parameter is named after it, and this one has
// no name.
inline int weigh(int) { return 0; }
} // namespace catalog

auto weigh_crate() {
  return schemacpp::apply<^^catalog::weigh>(schemacpp::arguments_t<^^catalog::weigh>{});
}
