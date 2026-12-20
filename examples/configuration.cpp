#include <optional>
#include <print>
#include <schemacpp/schemacpp.hpp>
#include <string>
#include <string_view>

using namespace schemacpp::annotations;

// clang-format off
struct Configuration {
  std::string host;

  [[= range{.min = 1, .max = 65535}]]
  int port{443};

  std::optional<int> timeout;

  [[= skip_null]]
  std::optional<std::string> label;
};
// clang-format on

int main() {
  std::println("Schema {}", schemacpp::schema_v<Configuration>);

  const std::string_view valid_json = R"({"host":"localhost","timeout":null})";
  const auto config = schemacpp::decode<Configuration>(valid_json);
  if (!config) {
    std::println("{}", config.error().message);
    return 1;
  }
  if (config->port != 443 || config->timeout || config->label) {
    return 1;
  }

  const std::string_view invalid_json = R"({"host":"localhost","port":0})";
  const auto bad = schemacpp::decode<Configuration>(invalid_json);
  if (bad || bad.error().issues.size() != 2) {
    return 1;
  }
  const auto& issues = bad.error().issues;
  for (const auto& issue : issues) {
    std::println("{} {}", schemacpp::json_path(issue.path), issue.reason);
  }
  if (issues[0].kind != schemacpp::IssueKind::violated_constraint ||
      schemacpp::json_path(issues[0].path) != "$.port" ||
      issues[1].kind != schemacpp::IssueKind::missing_member ||
      schemacpp::json_path(issues[1].path) != "$.timeout") {
    return 1;
  }

  Configuration local = *config;
  local.port = 8443;
  if (const auto checked = schemacpp::validate(local); !checked) {
    std::println("{}", checked.error().message);
    return 1;
  }
  const auto result = schemacpp::encode(local);
  if (!result) {
    std::println("{}", result.error().message);
    return 1;
  }
  std::println("{}", result->text);
  return result->text == R"({"host":"localhost","port":8443,"timeout":null})" ? 0 : 1;
}
