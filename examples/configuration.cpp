#include <optional>
#include <print>
#include <scrydantic/scrydantic.hpp>
#include <string>

struct Configuration {
  std::string host;
  [[= scrydantic::range{.min = 1, .max = 65535}]] int port{443};
  std::optional<int> timeout;
  [[= scrydantic::skip_null]] std::optional<std::string> label;
};

int main() {
  std::println("Schema {}", scrydantic::schema_v<Configuration>);

  const auto config =
      scrydantic::decode<Configuration>(R"({"host":"localhost","timeout":null})");
  if (!config) {
    std::println("{}", config.error().message);
    return 1;
  }
  if (config->port != 443 || config->timeout || config->label) {
    return 1;
  }

  const auto bad =
      scrydantic::decode<Configuration>(R"({"host":"localhost","port":0})");
  if (bad || bad.error().issues.size() != 2) {
    return 1;
  }
  const auto& issues = bad.error().issues;
  for (const auto& issue : issues) {
    std::println("{} {}", scrydantic::json_path(issue.path), issue.reason);
  }
  if (issues[0].kind != scrydantic::IssueKind::violated_constraint ||
      scrydantic::json_path(issues[0].path) != "$.port" ||
      issues[1].kind != scrydantic::IssueKind::missing_member ||
      scrydantic::json_path(issues[1].path) != "$.timeout") {
    return 1;
  }

  Configuration local = *config;
  local.port = 8443;
  if (const auto checked = scrydantic::validate(local); !checked) {
    std::println("{}", checked.error().message);
    return 1;
  }
  const auto result = scrydantic::encode(local);
  if (!result) {
    std::println("{}", result.error().message);
    return 1;
  }
  std::println("{}", result->text);
  return result->text == R"({"host":"localhost","port":8443,"timeout":null})" ? 0 : 1;
}
