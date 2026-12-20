// Transparent single-member wrappers: schema generation, encoding, decoding,
// defaults, coercion, constraints, member and class validators, variants,
// nested transparency, and tool parameters/results.

#include "mentions.hpp"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <schemacpp/schemacpp.hpp>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace {

using schemacpp::fail;
using schemacpp::Status;

Status has_at_sign(const std::string& text) {
  return text.contains('@') ? Status{} : fail("must contain '@'");
}

struct[[
  = schemacpp::transparent, = schemacpp::description{"TCP port"},
  = schemacpp::title{"Port"}
]] Port {
  [[= schemacpp::range{.min = 1, .max = 65535}]] std::uint16_t value{};
};

struct[[= schemacpp::transparent]] Email {
  [[
    = schemacpp::length{.min = 3, .max = 254}, = schemacpp::format{"email"},
    = schemacpp::check<&has_at_sign>
  ]] std::string value;
};

struct[[= schemacpp::transparent]] Slug {
  [[= schemacpp::length{.min = 1, .max = 32}]] std::string value;

  [[= schemacpp::validator]] Status no_spaces() const {
    return !value.contains(' ') ? Status{} : fail("must not contain spaces");
  }
};

struct[[ = schemacpp::transparent, = schemacpp::description{"HTTP port"} ]] HttpPort {
  Port port{};
};

struct[[= schemacpp::transparent]] TagList {
  [[= schemacpp::items{.min = 1, .max = 4}]] std::vector<Slug> values;
};

Status unprivileged(const Port& port) {
  return port.value >= 1024 ? Status{} : fail("must be an unprivileged port");
}

struct Config {
  std::string host;
  [[= schemacpp::description{"Listen port"}]] Port port{.value = 8080};
  [[= schemacpp::check<&unprivileged>]] Port admin_port{.value = 9090};
  std::optional<Port> metrics_port{};
  std::vector<Email> admins{};
  HttpPort http{.port = {.value = 80}};
  TagList tags{};
};

struct Server {
  std::string host;
  [[= schemacpp::description{"Listen port"}]] Port port{.value = 8080};
  [[= schemacpp::check<&unprivileged>]] Port admin_port{.value = 9090};
  std::optional<Port> metrics_port{};
  std::vector<Email> admins{};
  std::map<std::string, Port> extras{};
  HttpPort http{.port = {.value = 80}};
  TagList tags{};
};

struct[[= schemacpp::transparent]] MaybeText {
  std::optional<std::string> value;
};

struct HoldsMaybeText {
  std::optional<MaybeText> text;
};

struct[[= schemacpp::transparent]][[= schemacpp::transparent]] DoubleTransparent {
  int value{};
};

struct[[= schemacpp::transparent]] EmptyTransparent {};

struct[[= schemacpp::transparent]] TwoMemberTransparent {
  int first{};
  int second{};
};

struct[[ = schemacpp::transparent, = schemacpp::tag{"port"} ]] TaggedTransparent {
  int value{};
};

struct[[= schemacpp::transparent]] NamedMemberTransparent {
  [[= schemacpp::name{"p"}]] int value{};
};

struct TransparentMemberHolder {
  [[= schemacpp::transparent]] int port{};
};

struct[[= schemacpp::transparent]] RecursiveTransparent {
  std::vector<RecursiveTransparent> items;
};

struct[[= schemacpp::transparent]] TransparentIntWrapper {
  std::uint16_t value{};
};

} // namespace

namespace port_tools {

[[= schemacpp::tool{"Listen on a port"}]] inline std::uint16_t listen(Port port) {
  return port.value;
}

[[= schemacpp::tool{"Return a port"}]] inline Port echo_port(std::uint16_t raw) {
  return Port{.value = raw};
}

} // namespace port_tools

namespace {

TEST_CASE("transparent wrappers encode, decode, validate, and emit schemas as their "
          "inner type") {
  CHECK(schemacpp::schema_v<Port> ==
        R"({"description":"TCP port","maximum":65535,"minimum":1,"title":"Port",)"
        R"("type":"integer"})");

  CHECK(schemacpp::schema_v<Email> ==
        R"({"format":"email","maxLength":254,"minLength":3,"type":"string"})");

  CHECK(schemacpp::schema_v<HttpPort> ==
        R"({"description":"HTTP port","maximum":65535,"minimum":1,"title":"Port",)"
        R"("type":"integer"})");

  const auto encoded = schemacpp::encode(Port{.value = 443});
  REQUIRE(encoded);
  CHECK(encoded->text == "443");

  const auto decoded = schemacpp::decode<Port>("443");
  REQUIRE(decoded);
  CHECK(decoded->value == 443);

  const auto out_of_range = schemacpp::decode<Port>("0");
  REQUIRE_FALSE(out_of_range);
  CHECK(out_of_range.error().model_message == "$ must be at least 1");

  const auto bad_type = schemacpp::decode<Port>(R"("443")");
  REQUIRE_FALSE(bad_type);
  CHECK(bad_type.error().model_message == "$ must be an integer");

  // Coercion works seamlessly through transparent wrappers.
  const auto coerced = schemacpp::decode<Port>(
      R"("443")", schemacpp::DecodeOptions{.coerce_scalars = true});
  REQUIRE(coerced);
  CHECK(coerced->value == 443);

  // Member and class validators both run at the wrapper's path.
  const auto bad_email = schemacpp::decode<Email>(R"("not-an-email")");
  REQUIRE_FALSE(bad_email);
  CHECK(bad_email.error().model_message == "$ must contain '@'");

  const auto bad_slug = schemacpp::decode<Slug>(R"("hello world")");
  REQUIRE_FALSE(bad_slug);
  CHECK(bad_slug.error().model_message == "$ must not contain spaces");

  CHECK_FALSE(schemacpp::validate(Port{.value = 0}).has_value());
  CHECK(schemacpp::validate(Port{.value = 8080}).has_value());
  CHECK_FALSE(schemacpp::validate(Slug{.value = "a b"}).has_value());
}

TEST_CASE(
    "transparent wrappers compose inside structs, containers, defaults, and checks") {
  CHECK(schemacpp::schema_v<Config> ==
        R"({"additionalProperties":false,"properties":{)"
        R"("admin_port":{"default":9090,"description":"TCP port","maximum":65535,)"
        R"("minimum":1,"title":"Port","type":"integer"},)"
        R"("admins":{"default":[],"items":{"format":"email","maxLength":254,)"
        R"("minLength":3,"type":"string"},"type":"array"},)"
        R"("host":{"type":"string"},)"
        R"("http":{"default":80,"description":"HTTP port","maximum":65535,)"
        R"("minimum":1,"title":"Port","type":"integer"},)"
        R"("metrics_port":{"anyOf":[{"description":"TCP port","maximum":65535,)"
        R"("minimum":1,"title":"Port","type":"integer"},{"type":"null"}],)"
        R"("default":null},)"
        R"("port":{"default":8080,"description":"Listen port","maximum":65535,)"
        R"("minimum":1,"title":"Port","type":"integer"},)"
        R"("tags":{"default":[],"items":{"maxLength":32,"minLength":1,)"
        R"("type":"string"},"maxItems":4,"minItems":1,"type":"array"}},)"
        R"("required":["host"],"type":"object"})");

  CHECK(schemacpp::schema_v<Server> ==
        R"({"additionalProperties":false,"properties":{)"
        R"("admin_port":{"description":"TCP port","maximum":65535,)"
        R"("minimum":1,"title":"Port","type":"integer"},)"
        R"("admins":{"items":{"format":"email","maxLength":254,)"
        R"("minLength":3,"type":"string"},"type":"array"},)"
        R"("extras":{"additionalProperties":{"description":"TCP port",)"
        R"("maximum":65535,"minimum":1,"title":"Port","type":"integer"},)"
        R"("type":"object"},)"
        R"("host":{"type":"string"},)"
        R"("http":{"description":"HTTP port","maximum":65535,)"
        R"("minimum":1,"title":"Port","type":"integer"},)"
        R"("metrics_port":{"anyOf":[{"description":"TCP port","maximum":65535,)"
        R"("minimum":1,"title":"Port","type":"integer"},{"type":"null"}]},)"
        R"("port":{"description":"Listen port","maximum":65535,)"
        R"("minimum":1,"title":"Port","type":"integer"},)"
        R"("tags":{"items":{"maxLength":32,"minLength":1,)"
        R"("type":"string"},"maxItems":4,"minItems":1,"type":"array"}},)"
        R"("required":["host"],"type":"object"})");

  const Server server{
      .host = "localhost",
      .port = {.value = 8080},
      .admin_port = {.value = 9090},
      .metrics_port = Port{.value = 9100},
      .admins = {Email{.value = "ada@example.com"}},
      .extras = {{"ssh", Port{.value = 22}}},
      .http = {.port = {.value = 80}},
      .tags = {.values = {Slug{.value = "prod"}}},
  };
  const auto encoded = schemacpp::encode(server);
  REQUIRE(encoded);
  CHECK(encoded->text == R"({"admin_port":9090,"admins":["ada@example.com"],)"
                         R"("extras":{"ssh":22},"host":"localhost","http":80,)"
                         R"("metrics_port":9100,"port":8080,"tags":["prod"]})");

  const auto round_trip = schemacpp::decode<Server>(encoded->text);
  REQUIRE(round_trip);
  CHECK(round_trip->port.value == 8080);
  CHECK(round_trip->http.port.value == 80);
  CHECK(round_trip->admins.size() == 1);
  CHECK(round_trip->admins[0].value == "ada@example.com");
  CHECK(round_trip->extras.at("ssh").value == 22);
  CHECK(schemacpp::validate(*round_trip).has_value());

  // Error paths point at the outer field, never at the inner member name.
  const auto invalid = schemacpp::decode<Server>(
      R"({"host":"localhost","port":0,"admin_port":80,"admins":["bad"],)"
      R"("extras":{"ssh":0},"http":0,"tags":["bad slug"]})");
  REQUIRE_FALSE(invalid);
  CHECK(invalid.error().model_message == "$.port must be at least 1\n"
                                         "$.admin_port must be an unprivileged port\n"
                                         "$.admins[0] must contain '@'\n"
                                         "$.extras.ssh must be at least 1\n"
                                         "$.http must be at least 1\n"
                                         "$.tags[0] must not contain spaces");
}

TEST_CASE("transparent wrappers participate in kind-dispatched variants") {
  using Endpoint = std::variant<Port, Email>;
  CHECK(schemacpp::schema_v<Endpoint> ==
        R"({"anyOf":[{"description":"TCP port","maximum":65535,"minimum":1,)"
        R"("title":"Port","type":"integer"},)"
        R"({"format":"email","maxLength":254,"minLength":3,"type":"string"}]})");

  const auto as_port = schemacpp::decode<Endpoint>("8080");
  REQUIRE(as_port);
  REQUIRE(std::holds_alternative<Port>(*as_port));
  CHECK(std::get<Port>(*as_port).value == 8080);

  const auto as_email = schemacpp::decode<Endpoint>(R"("ada@example.com")");
  REQUIRE(as_email);
  REQUIRE(std::holds_alternative<Email>(*as_email));
  CHECK(std::get<Email>(*as_email).value == "ada@example.com");

  // Integer + double dispatch unwraps transparent integer wrappers properly.
  using PortOrRatio = std::variant<Port, double>;
  const auto small = schemacpp::decode<PortOrRatio>("80");
  REQUIRE(small);
  REQUIRE(std::holds_alternative<Port>(*small));
  CHECK(std::get<Port>(*small).value == 80);

  const auto big = schemacpp::decode<PortOrRatio>("70000");
  REQUIRE(big);
  REQUIRE(std::holds_alternative<double>(*big));
  CHECK(std::get<double>(*big) == 70000.0);

  const auto frac = schemacpp::decode<PortOrRatio>("1.5");
  REQUIRE(frac);
  REQUIRE(std::holds_alternative<double>(*frac));
  CHECK(std::get<double>(*frac) == 1.5);
}

TEST_CASE("transparent wrappers work as lone tool parameters and validated results") {
  const auto listen_tools = schemacpp::bind<^^port_tools::listen>();
  REQUIRE(listen_tools.size() == 1);
  CHECK(listen_tools[0].input_schema.text ==
        R"({"additionalProperties":false,"properties":{)"
        R"("port":{"description":"TCP port","maximum":65535,"minimum":1,)"
        R"("title":"Port","type":"integer"}},"required":["port"],"type":"object"})");

  const auto ok = listen_tools[0].invoke(R"({"port":8080})");
  REQUIRE(ok);
  CHECK(ok->text == "8080");

  const auto bad = listen_tools[0].invoke(R"({"port":0})");
  REQUIRE_FALSE(bad);
  CHECK(bad.error().model_message == "$.port must be at least 1");

  const auto echo_tools = schemacpp::bind<^^port_tools::echo_port>();
  REQUIRE(echo_tools.size() == 1);
  REQUIRE(echo_tools[0].output_schema);
  CHECK(echo_tools[0].output_schema->text == schemacpp::schema_v<Port>);

  const auto valid_out = echo_tools[0].invoke(R"({"raw":443})");
  REQUIRE(valid_out);
  CHECK(valid_out->text == "443");

  // Returning Port{0} violates Port's constraint and fails as a host-side bug.
  const auto invalid_out = echo_tools[0].invoke(R"({"raw":0})");
  REQUIRE_FALSE(invalid_out);
  CHECK(invalid_out.error().issues.empty());
  CHECK(invalid_out.error().model_message.empty());
  CHECK(invalid_out.error().message == "result $ must be at least 1");
}

} // namespace

static_assert(mentions(schemacpp::supported_value_diagnostic<DoubleTransparent>(),
                       "has more than one schemacpp::transparent annotation"));
// A wrapper is not an optional, so the optional goes around it, and the
// diagnostic says so wherever the wrapper is reached.
constexpr std::string_view optional_transparent_member =
    "is a std::optional, which the sole member of a schemacpp::transparent "
    "wrapper cannot be; hold the value itself, and write "
    "std::optional<{anonymous}::MaybeText> where it may be null";
static_assert(mentions(schemacpp::supported_value_diagnostic<MaybeText>(),
                       optional_transparent_member));
static_assert(mentions(schemacpp::supported_value_diagnostic<HoldsMaybeText>(),
                       optional_transparent_member));
static_assert(mentions(schemacpp::supported_value_diagnostic<EmptyTransparent>(),
                       "carries schemacpp::transparent, so it must declare exactly one "
                       "data member"));
static_assert(mentions(schemacpp::supported_value_diagnostic<TwoMemberTransparent>(),
                       "carries schemacpp::transparent, so it must declare exactly one "
                       "data member"));
static_assert(
    mentions(schemacpp::supported_value_diagnostic<TaggedTransparent>(),
             "carries schemacpp::transparent together with an object annotation"));
static_assert(mentions(schemacpp::supported_value_diagnostic<NamedMemberTransparent>(),
                       "is the sole member of a schemacpp::transparent wrapper and "
                       "cannot carry schemacpp::name, flatten, skip_null, or "
                       "emit_null"));
static_assert(mentions(schemacpp::supported_value_diagnostic<TransparentMemberHolder>(),
                       "carries schemacpp::transparent, which applies to class types"));
static_assert(mentions(schemacpp::tool_arguments_diagnostic<Port>(),
                       "is a transparent wrapper, not a JSON object"));
static_assert(mentions(schemacpp::detail::keys_diagnostic<Port>(),
                       "is a transparent wrapper, so it has no JSON object keys"));
static_assert(mentions(schemacpp::supported_value_diagnostic<RecursiveTransparent>(),
                       "is a recursive transparent wrapper; only plain aggregates can "
                       "be recursive"));
static_assert(mentions(
    schemacpp::supported_value_diagnostic<std::variant<TransparentIntWrapper, int>>(),
    "that share the JSON kind integer"));
