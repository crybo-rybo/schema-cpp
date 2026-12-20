#pragma once

#include <catch2/catch_test_macros.hpp>
#include <scrydantic/error.hpp>
#include <string_view>

namespace test_helpers {

inline void expect_one_issue(const scrydantic::Error& error,
                             const scrydantic::IssueKind kind,
                             const std::string_view path) {
  REQUIRE(error.issues.size() == 1);
  CHECK(error.issues.front().kind == kind);
  CHECK(scrydantic::json_path(error.issues.front().path) == path);
}

} // namespace test_helpers
