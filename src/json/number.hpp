#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace schemacpp::detail::json {

// Parses a scanner-validated number [first, last) to nearest double (ties to even);
// returns empty on overflow to inf or nonzero underflow to zero.
[[nodiscard]] std::optional<double> parse_double(const char* first,
                                                 const char* last) noexcept;

// Appends shortest round-trip decimal: positional for exponent in [-4, 15] (no ".0"),
// else scientific with 'E' and no '+'; -0.0 writes "-0".
void append_double(std::string& output, double value);

// Appends shortest round-trip decimal matching std::to_chars(first, last, value).
void append_double_shortest(std::string& output, double value);

} // namespace schemacpp::detail::json
