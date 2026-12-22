// What a failed call says to a model. A host sends `model_message` whenever it is not
// empty, so no failure may fill it that the model can do nothing about, or that tells
// it of the host's own data.

#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <schemacpp/schemacpp.hpp>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace {

using schemacpp::ErrorStage;

// A row of the host's, which no caller sent.
struct Door {
  [[= schemacpp::range{.min = 1}]] std::int32_t number;
};

// How a host's code can fail: over its own data, or with a refusal for the caller.
[[nodiscard]] std::optional<schemacpp::Error> trouble(const std::string_view how) {
  if (how == "refusal") {
    return schemacpp::tool_error("come back later", "the guard is asleep");
  }
  if (how == "bad row") {
    return schemacpp::decode<Door>(R"({"number":"one"})").error();
  }
  if (how == "invalid row") {
    return schemacpp::validate(Door{.number = 0}).error();
  }
  if (how == "bad text") {
    return schemacpp::JsonView::parse("{").error();
  }
  if (how == "repeated key") {
    return schemacpp::JsonView::parse(R"({"a":1,"a":2})",
                                      {.reject_duplicate_keys = true})
        .error();
  }
  if (how == "unwritable value") {
    return schemacpp::encode(std::numeric_limits<double>::infinity()).error();
  }
  return std::nullopt;
}

// A host's call context: what goes wrong while it supplies the badge.
struct Night {
  std::string_view trouble{};
};

struct Badge {};

} // namespace

template <> struct schemacpp::supplier<Badge, Night> {
  static schemacpp::Result<Badge> supply(const Night& night) {
    if (auto error = trouble(night.trouble)) {
      return std::unexpected(*std::move(error));
    }
    return Badge{};
  }
};

namespace door_tools {

[[= schemacpp::tool{"Go through a door"}]] inline schemacpp::Result<double>
    enter(const Badge&, std::string way) {
  if (auto error = trouble(way)) {
    return std::unexpected(*std::move(error));
  }
  if (way == "wall") {
    throw std::runtime_error{"there is no door in the wall"};
  }
  return way == "nowhere" ? std::numeric_limits<double>::quiet_NaN() : 1.0;
}

[[= schemacpp::tool{"Count the doors"}]] inline Door count(Door door) {
  return Door{.number = door.number - 1};
}

struct Plan {
  [[= schemacpp::length{.min = 1}]] std::string floor{};
};

[[= schemacpp::tool{"Draw a floor"}]] inline std::string draw(Plan plan) {
  return plan.floor;
}

} // namespace door_tools

namespace {

[[nodiscard]] schemacpp::Error failure(const Night& night, const std::string_view tool,
                                       const std::string_view arguments) {
  static const auto set = schemacpp::ToolSet<Night>::make(
      schemacpp::bind<^^door_tools, Night>({.validate_defaults = true}));
  REQUIRE(set);
  auto failed = set->invoke(tool, night, arguments);
  REQUIRE_FALSE(failed);
  CHECK_FALSE(failed.error().message.empty());
  return std::move(failed).error();
}

} // namespace

TEST_CASE("a model hears a refusal, and nothing of the host's other failures") {
  for (const std::string_view how : {"refusal", "bad row", "invalid row", "bad text",
                                     "repeated key", "unwritable value"}) {
    CAPTURE(how);
    const std::string_view expected = how == "refusal" ? "come back later" : "";

    const auto supplied = failure(Night{.trouble = how}, "enter", R"({"way":"door"})");
    CHECK(supplied.stage == ErrorStage::supplier);
    CHECK(supplied.model_message == expected);

    const auto handled =
        failure(Night{}, "enter", R"({"way":")" + std::string{how} + R"("})");
    CHECK(handled.stage == ErrorStage::handler);
    CHECK(handled.model_message == expected);
  }
}

TEST_CASE("a model hears of its own mistakes, and not of the tool's") {
  struct Case {
    std::string_view tool;
    std::string_view arguments;
    ErrorStage stage;
    std::string_view model_message;
  };
  for (const auto& [tool, arguments, stage, model_message] : {
           Case{"close", "{}", ErrorStage::unknown_tool,
                R"(unknown tool "close"; known tools: enter, count, draw)"},
           Case{"enter", "[", ErrorStage::arguments,
                "tool arguments are not valid JSON: unexpected end of input at line 1, "
                "column 2"},
           Case{"enter", R"({"way":7})", ErrorStage::arguments,
                "$.way must be a string"},
           // The program's default, not an argument, is too short.
           Case{"draw", "{}", ErrorStage::invalid_default, ""},
           Case{"count", R"({"number":1})", ErrorStage::result_validation, ""},
           Case{"enter", R"({"way":"nowhere"})", ErrorStage::result_encoding, ""},
           Case{"enter", R"({"way":"wall"})", ErrorStage::exception, ""},
       }) {
    CAPTURE(tool, arguments);
    const auto error = failure(Night{}, tool, arguments);
    CHECK(error.stage == stage);
    CHECK(error.model_message == model_message);
  }
}
