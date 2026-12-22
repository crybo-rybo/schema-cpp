// Tools that throw: a handler does not catch, so what a tool throws reaches the
// caller of BoundTool::invoke as it was thrown, from a function, a toolbox member,
// a typed handler and a validator of the arguments. A call by name through a tool
// set answers with an Error instead.

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <cstdint>
#include <memory>
#include <schemacpp/schemacpp.hpp>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using Catch::Matchers::Message;

// Thrown by the tools below and by nothing else, so catching one shows that the
// exception arrived as its own type and not as a base class or an Error.
struct Jam : std::runtime_error {
  using std::runtime_error::runtime_error;
};

// Not a std::exception: a handler has no base class to catch it by.
struct Fault {
  std::int32_t code{};
};

// A host's call context, which can only be moved. schemacpp passes it through.
struct Operator {
  std::unique_ptr<std::string> name{};
};

struct Badge {
  std::string name;
};

[[nodiscard]] schemacpp::Json json(std::string text) {
  return schemacpp::Json{.text = std::move(text)};
}

} // namespace

template <> struct schemacpp::supplier<Badge, Operator> {
  static Badge supply(const Operator& by) {
    if (!by.name) {
      throw Jam{"nobody is on duty"};
    }
    return {.name = *by.name};
  }
};

namespace press_tools {

[[= schemacpp::tool{"Print some sheets"}]] inline std::int32_t
    print(std::int32_t sheets) {
  if (sheets > 3) {
    throw Jam{"jammed at sheet 4"};
  }
  return sheets;
}

[[= schemacpp::tool{"Cut a sheet"}]] inline schemacpp::Status cut(std::int32_t sheet) {
  if (sheet < 0) {
    throw Fault{.code = sheet};
  }
  return {};
}

} // namespace press_tools

namespace staffed_tools {

[[= schemacpp::tool{"Sign the run off"}]] inline std::string sign(const Badge& by,
                                                                  bool clean) {
  if (!clean) {
    throw Jam{by.name + " will not sign a spoiled run"};
  }
  return by.name;
}

} // namespace staffed_tools

namespace {

// A toolbox whose tool throws after changing it.
class Tray {
public:
  [[= schemacpp::tool{"Take sheets from the tray"}]] std::int32_t
      take(std::int32_t sheets) {
    if (sheets > left_) {
      left_ = 0;
      throw Jam{"the tray ran out"};
    }
    left_ -= sheets;
    return left_;
  }

  [[nodiscard]] std::int32_t left() const noexcept { return left_; }

private:
  std::int32_t left_{5};
};

// A validator that breaks the rule that it reports by returning.
inline schemacpp::Status stocked(const std::string& colour) {
  if (colour == "gold") {
    throw Jam{"no gold ink was ever stocked"};
  }
  return {};
}

struct Ink {
  [[= schemacpp::check<&stocked>]] std::string colour;
};

// The argument object of a typed handler.
struct Sheets {
  std::int32_t sheets{};
};

} // namespace

namespace ink_tools {

[[= schemacpp::tool{"Load an ink"}]] inline std::string load(Ink ink) {
  return ink.colour;
}

} // namespace ink_tools

TEST_CASE("an exception from a function tool leaves its handler as thrown") {
  const auto tools = schemacpp::bind<^^press_tools>();
  REQUIRE(tools.size() == 2);

  CHECK_THROWS_MATCHES(tools[0].invoke(json(R"({"sheets":4})")), Jam,
                       Message("jammed at sheet 4"));
  // The handler holds nothing a throw could leave behind: it serves the next call.
  CHECK(tools[0].invoke(json(R"({"sheets":3})")).value().text == "3");

  // Whatever is thrown, not only a std::exception.
  try {
    (void)tools[1].invoke(json(R"({"sheet":-7})"));
    FAIL("the tool's Fault did not reach the caller");
  } catch (const Fault& fault) {
    CHECK(fault.code == -7);
  }
}

TEST_CASE("an exception from a toolbox member leaves its handler as thrown") {
  const auto tray = std::make_shared<Tray>();
  const auto tools = schemacpp::bind(tray);
  REQUIRE(tools.size() == 1);

  CHECK(tools[0].invoke(json(R"({"sheets":2})")).value().text == "3");
  CHECK_THROWS_MATCHES(tools[0].invoke(json(R"({"sheets":4})")), Jam,
                       Message("the tray ran out"));
  // What the tool did before it threw stays done, and the toolbox stays bound.
  CHECK(tray->left() == 0);
  CHECK(tools[0].invoke(json(R"({"sheets":0})")).value().text == "0");
}

TEST_CASE("an exception from a typed handler's callable leaves it as thrown") {
  const auto fold = schemacpp::bind_handler<Sheets>([](Sheets given) {
    if (given.sheets > 3) {
      throw Jam{"too thick to fold"};
    }
    return given.sheets;
  });

  CHECK_THROWS_MATCHES(fold(json(R"({"sheets":4})")), Jam,
                       Message("too thick to fold"));
  CHECK(fold(json(R"({"sheets":1})")).value().text == "1");
}

TEST_CASE("an exception from a validator of the arguments leaves the handler") {
  const auto tools = schemacpp::bind<^^ink_tools>();
  REQUIRE(tools.size() == 1);

  CHECK_THROWS_MATCHES(tools[0].invoke(json(R"({"colour":"gold"})")), Jam,
                       Message("no gold ink was ever stocked"));
  CHECK(tools[0].invoke(json(R"({"colour":"black"})")).value().text == R"("black")");
}

TEST_CASE("a tool set makes an Error of a std::exception, for the host alone") {
  const auto tray = std::make_shared<Tray>();
  const auto set =
      schemacpp::ToolSet<>::make(schemacpp::bind<^^press_tools>(),
                                 schemacpp::bind(tray), schemacpp::bind<^^ink_tools>());
  REQUIRE(set);

  // From a function, a member and a validator of the arguments.
  for (const auto& [name, arguments, what] :
       {std::array{"print", R"({"sheets":4})", "jammed at sheet 4"},
        std::array{"take", R"({"sheets":9})", "the tray ran out"},
        std::array{"load", R"({"colour":"gold"})", "no gold ink was ever stocked"}}) {
    const auto failed = set->invoke(name, arguments);
    REQUIRE_FALSE(failed);
    CHECK(failed.error().stage == schemacpp::ErrorStage::exception);
    CHECK(failed.error().message == std::string{"uncaught exception: "} + what);
    CHECK(failed.error().model_message.empty());
  }

  // The set is as it was.
  CHECK(set->invoke("print", R"({"sheets":1})").value().text == "1");
  const auto unknown = set->invoke("staple", "{}");
  REQUIRE_FALSE(unknown);
  CHECK(unknown.error().stage == schemacpp::ErrorStage::unknown_tool);
}

TEST_CASE("a host can have an exception as it was thrown") {
  const auto set = schemacpp::ToolSet<>::make(schemacpp::bind<^^press_tools>());
  REQUIRE(set);

  // What is not a std::exception passes, so a host can cancel a call with one.
  try {
    (void)set->invoke("cut", R"({"sheet":-7})");
    FAIL("the tool's Fault did not reach the caller");
  } catch (const Fault& fault) {
    CHECK(fault.code == -7);
  }
  // The tool itself catches nothing.
  CHECK_THROWS_MATCHES(set->find("print")->invoke(R"({"sheets":4})"), Jam,
                       Message("jammed at sheet 4"));
}

TEST_CASE("a tool set with a context makes an Error of a std::exception") {
  const auto set =
      schemacpp::ToolSet<Operator>::make(schemacpp::bind<^^staffed_tools, Operator>());
  REQUIRE(set);
  const Operator ada{.name = std::make_unique<std::string>("ada")};

  const auto spoiled = set->invoke("sign", ada, R"({"clean":false})");
  REQUIRE_FALSE(spoiled);
  CHECK(spoiled.error().stage == schemacpp::ErrorStage::exception);
  CHECK(spoiled.error().message ==
        "uncaught exception: ada will not sign a spoiled run");
  CHECK(set->invoke("sign", ada, R"({"clean":true})").value().text == R"("ada")");

  // A supplier runs inside the call too.
  const auto nobody = set->invoke("sign", Operator{}, R"({"clean":true})");
  REQUIRE_FALSE(nobody);
  CHECK(nobody.error().message == "uncaught exception: nobody is on duty");
}
