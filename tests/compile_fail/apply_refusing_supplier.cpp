// EXPECT: schemacpp::apply<^^reports::purge>(): reports::purge has parameter `admin`
#include <expected>
#include <schemacpp/tools.hpp>
#include <string>

struct Admin {
  std::string name{};
};

struct Session {
  std::string user{};
};

template <> struct schemacpp::supplier<Admin, Session> {
  static schemacpp::Result<Admin> supply(const Session& session) {
    if (session.user.empty()) {
      return std::unexpected(schemacpp::tool_error("nobody is signed in"));
    }
    return Admin{.name = session.user};
  }
};

namespace reports {
inline int purge(Admin admin, int count) {
  return count + static_cast<int>(admin.name.size());
}
} // namespace reports

// apply() returns the int that purge returns, which has no place for the
// supplier's refusal: try_apply() returns it.
auto purge_reports(const Session& session) {
  return schemacpp::apply<^^reports::purge, Session>(
      session, schemacpp::arguments_t<^^reports::purge, Session>{});
}
