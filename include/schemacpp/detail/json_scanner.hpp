#pragma once

#include <array>
#include <bit>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <schemacpp/detail/json_utf.hpp>
#include <schemacpp/json.hpp>
#include <string>
#include <string_view>
#include <system_error>

// Zero-allocation C++23 pull-scanner for strict RFC 8259 JSON.
// Returns false on any syntax, UTF-8, escape, range, or depth failure so callers
// can fall back to the full DOM parser for structured diagnostics.
namespace schemacpp::detail {

class json_scanner {
public:
  struct state {
    const char* cursor{};
    std::size_t depth{};
  };

  explicit json_scanner(const std::string_view text,
                        const std::size_t depth = 0) noexcept
      : begin_(text.data()), cursor_(text.data()), end_(text.data() + text.size()),
        depth_(depth) {}

  [[nodiscard]] state save() const noexcept {
    return {.cursor = cursor_, .depth = depth_};
  }

  void restore(const state saved) noexcept {
    cursor_ = saved.cursor;
    depth_ = saved.depth;
  }

  void skip_ws() noexcept {
    while (cursor_ != end_ && is_ws(*cursor_)) {
      ++cursor_;
    }
  }

  [[nodiscard]] char peek() noexcept {
    skip_ws();
    return cursor_ == end_ ? '\0' : *cursor_;
  }

  [[nodiscard]] char peek_raw() const noexcept {
    return cursor_ == end_ ? '\0' : *cursor_;
  }

  [[nodiscard]] bool at_end() const noexcept { return cursor_ == end_; }

  [[nodiscard]] bool finish() noexcept {
    skip_ws();
    return cursor_ == end_ && depth_ == 0;
  }

  [[nodiscard]] std::size_t depth() const noexcept { return depth_; }

  [[nodiscard]] std::size_t position() const noexcept {
    return static_cast<std::size_t>(cursor_ - begin_);
  }

  [[nodiscard]] std::size_t remaining() const noexcept {
    return static_cast<std::size_t>(end_ - cursor_);
  }

  [[nodiscard]] bool consume_null() noexcept {
    skip_ws();
    return consume_literal("null");
  }

  [[nodiscard]] bool consume_bool(bool& out) noexcept {
    skip_ws();
    if (cursor_ == end_) {
      return false;
    }
    if (*cursor_ == 't') {
      if (!consume_literal("true")) {
        return false;
      }
      out = true;
      return true;
    }
    if (*cursor_ == 'f') {
      if (!consume_literal("false")) {
        return false;
      }
      out = false;
      return true;
    }
    return false;
  }

  // Consumes an exact JSON integer fitting in int64_t; rejects -0, fractions,
  // exponents.
  [[nodiscard]] bool consume_int64(std::int64_t& out) noexcept {
    skip_ws();
    if (cursor_ == end_) {
      return false;
    }
    bool negative = false;
    if (*cursor_ == '-') {
      negative = true;
      ++cursor_;
      if (cursor_ == end_ || *cursor_ == '0') {
        return false;
      }
    }
    constexpr auto max_pos =
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    const std::uint64_t limit = negative ? (max_pos + 1U) : max_pos;
    std::uint64_t magnitude = 0;
    if (!consume_integer_digits(magnitude, limit)) {
      return false;
    }
    out = negative ? static_cast<std::int64_t>(std::uint64_t{0} - magnitude)
                   : static_cast<std::int64_t>(magnitude);
    return true;
  }

  // Consumes an exact JSON non-negative integer fitting in uint64_t.
  [[nodiscard]] bool consume_uint64(std::uint64_t& out) noexcept {
    skip_ws();
    if (cursor_ == end_) {
      return false;
    }
    return consume_integer_digits(out, std::numeric_limits<std::uint64_t>::max());
  }

  // Consumes any valid JSON number (including integers and -0) into finite double.
  [[nodiscard]] bool consume_double(double& out) noexcept {
    skip_ws();
    if (cursor_ == end_) {
      return false;
    }
    number_scan scan{.start = cursor_};
    if (*cursor_ == '-') {
      scan.negative = true;
      ++cursor_;
      if (cursor_ == end_) {
        return false;
      }
    }
    if (!scan_int_part(scan)) {
      return false;
    }
    if (cursor_ != end_ && *cursor_ == '.' && !scan_frac_part(scan)) {
      return false;
    }
    if (cursor_ != end_ && (*cursor_ == 'e' || *cursor_ == 'E') &&
        !scan_exp_part(scan)) {
      return false;
    }
    return finish_double(scan, out);
  }

  // Zero-copy slice into input when unescaped; decodes into `scratch` when escaped.
  [[nodiscard]] bool consume_string_view(std::string_view& out, std::string& scratch) {
    skip_ws();
    if (cursor_ == end_ || *cursor_ != '"') {
      return false;
    }
    const char* const start = ++cursor_;
    if (scan_plain_string()) {
      out = {start, static_cast<std::size_t>((cursor_ - 1) - start)};
      return true;
    }
    if (cursor_ == end_ || *cursor_ != '\\') {
      return false;
    }
    scratch.assign(start, cursor_);
    if (!finish_escaped_string(scratch)) {
      return false;
    }
    out = scratch;
    return true;
  }

  // Decodes a JSON string directly into `out` without an intermediate scratch buffer.
  [[nodiscard]] bool consume_string(std::string& out) {
    skip_ws();
    if (cursor_ == end_ || *cursor_ != '"') {
      return false;
    }
    const char* const start = ++cursor_;
    if (scan_plain_string()) {
      out.assign(start, cursor_ - 1);
      return true;
    }
    if (cursor_ == end_ || *cursor_ != '\\') {
      return false;
    }
    out.assign(start, cursor_);
    return finish_escaped_string(out);
  }

  [[nodiscard]] bool begin_object(bool& empty) noexcept {
    return begin_container<'{', '}'>(empty);
  }

  [[nodiscard]] bool next_key(std::string_view& key, std::string& scratch) {
    if (!consume_string_view(key, scratch)) {
      return false;
    }
    skip_ws();
    if (cursor_ == end_ || *cursor_ != ':') {
      return false;
    }
    ++cursor_;
    return true;
  }

  [[nodiscard]] bool after_object_value(bool& done) noexcept {
    return after_container_item('}', done);
  }

  [[nodiscard]] bool begin_array(bool& empty) noexcept {
    return begin_container<'[', ']'>(empty);
  }

  [[nodiscard]] bool after_array_element(bool& done) noexcept {
    return after_container_item(']', done);
  }

  // Validates and skips one complete JSON value; sets `out` to its trimmed raw slice.
  [[nodiscard]] bool consume_raw_value(std::string_view& out) noexcept {
    skip_ws();
    const char* const start = cursor_;
    if (!skip_value_trimmed()) {
      return false;
    }
    out = {start, static_cast<std::size_t>(cursor_ - start)};
    return true;
  }

  [[nodiscard]] bool skip_value() noexcept {
    skip_ws();
    return skip_value_trimmed();
  }

private:
  static constexpr std::size_t word_size = sizeof(std::uint64_t);
  static constexpr std::uint64_t byte_ones = 0x0101010101010101ULL;
  static constexpr std::uint64_t byte_highs = 0x8080808080808080ULL;

  static constexpr std::array<double, 23> exact_pow10{
      1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,  1e10, 1e11,
      1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22,
  };

  struct number_scan {
    const char* start{};
    std::uint64_t mantissa{};
    std::size_t sig_digits{};
    int frac_exp{};
    int exp10{};
    bool negative{};
    bool nonzero{};
    bool exact_mantissa{true};
  };

  [[nodiscard]] static constexpr bool is_ws_low(const unsigned char byte) noexcept {
    constexpr std::uint64_t mask = (std::uint64_t{1} << static_cast<unsigned>(' ')) |
                                   (std::uint64_t{1} << static_cast<unsigned>('\t')) |
                                   (std::uint64_t{1} << static_cast<unsigned>('\n')) |
                                   (std::uint64_t{1} << static_cast<unsigned>('\r'));
    return ((std::uint64_t{1} << byte) & mask) != 0U;
  }

  [[nodiscard]] static constexpr bool is_ws(const char character) noexcept {
    const auto byte = static_cast<unsigned char>(character);
    return byte <= 0x20U && is_ws_low(byte);
  }

  [[nodiscard]] static constexpr bool is_digit(const char character) noexcept {
    return character >= '0' && character <= '9';
  }

  [[nodiscard]] static constexpr int hex_value(const char character) noexcept {
    if (is_digit(character)) {
      return character - '0';
    }
    if (character >= 'a' && character <= 'f') {
      return character - 'a' + 10;
    }
    if (character >= 'A' && character <= 'F') {
      return character - 'A' + 10;
    }
    return -1;
  }

  [[nodiscard]] static constexpr char simple_escape(const char character) noexcept {
    switch (character) {
    case '"':
    case '\\':
    case '/':
      return character;
    case 'b':
      return '\b';
    case 'f':
      return '\f';
    case 'n':
      return '\n';
    case 'r':
      return '\r';
    case 't':
      return '\t';
    default:
      return '\0';
    }
  }

  [[nodiscard]] static std::uint64_t load_word(const char* bytes) noexcept {
    std::uint64_t word = 0;
    std::memcpy(&word, bytes, word_size);
    return word;
  }

  [[nodiscard]] static constexpr std::uint64_t
  bytes_below(const std::uint64_t word, const std::uint64_t bound) noexcept {
    return (word - (byte_ones * bound)) & ~word & byte_highs;
  }

  [[nodiscard]] static constexpr std::uint64_t
  bytes_equal(const std::uint64_t word, const unsigned char byte) noexcept {
    return bytes_below(word ^ (byte_ones * byte), 1U);
  }

  [[nodiscard]] static constexpr std::uint64_t
  non_plain_mask(const std::uint64_t word) noexcept {
    return (word & byte_highs) | bytes_below(word, 0x20U) | bytes_equal(word, '"') |
           bytes_equal(word, '\\');
  }

  [[nodiscard]] static constexpr std::size_t
  first_marked_byte(const std::uint64_t mask) noexcept {
    if constexpr (std::endian::native == std::endian::little) {
      return static_cast<std::size_t>(std::countr_zero(mask)) >> 3U;
    } else {
      return static_cast<std::size_t>(std::countl_zero(mask)) >> 3U;
    }
  }

  static void append_utf8(std::string& output, const std::uint32_t code_point) {
    const auto byte = [](const std::uint32_t value) {
      return static_cast<char>(value);
    };
    if (code_point < 0x80U) {
      output.push_back(byte(code_point));
    } else if (code_point < 0x800U) {
      output.push_back(byte(0xC0U | (code_point >> 6U)));
      output.push_back(byte(0x80U | (code_point & 0x3FU)));
    } else if (code_point < 0x10000U) {
      output.push_back(byte(0xE0U | (code_point >> 12U)));
      output.push_back(byte(0x80U | ((code_point >> 6U) & 0x3FU)));
      output.push_back(byte(0x80U | (code_point & 0x3FU)));
    } else {
      output.push_back(byte(0xF0U | (code_point >> 18U)));
      output.push_back(byte(0x80U | ((code_point >> 12U) & 0x3FU)));
      output.push_back(byte(0x80U | ((code_point >> 6U) & 0x3FU)));
      output.push_back(byte(0x80U | (code_point & 0x3FU)));
    }
  }

  [[nodiscard]] bool consume_literal(const std::string_view word) noexcept {
    if (remaining() < word.size() ||
        std::memcmp(cursor_, word.data(), word.size()) != 0) {
      return false;
    }
    cursor_ += word.size();
    return true;
  }

  [[nodiscard]] static constexpr bool is_float_suffix(const char character) noexcept {
    return character == '.' || character == 'e' || character == 'E';
  }

  [[nodiscard]] bool consume_integer_digits(std::uint64_t& out,
                                            const std::uint64_t limit) noexcept {
    if (*cursor_ == '0') {
      ++cursor_;
      if (cursor_ != end_ && (is_digit(*cursor_) || is_float_suffix(*cursor_))) {
        return false;
      }
      out = 0;
      return true;
    }
    if (!is_digit(*cursor_)) {
      return false;
    }
    const std::uint64_t max_before = limit / 10U;
    const std::uint64_t max_last = limit % 10U;
    std::uint64_t value = 0;
    while (cursor_ != end_ && is_digit(*cursor_)) {
      const auto digit = static_cast<std::uint64_t>(*cursor_ - '0');
      if (value > max_before || (value == max_before && digit > max_last)) {
        return false;
      }
      value = (value * 10U) + digit;
      ++cursor_;
    }
    if (cursor_ != end_ && is_float_suffix(*cursor_)) {
      return false;
    }
    out = value;
    return true;
  }

  [[nodiscard]] bool scan_int_part(number_scan& scan) noexcept {
    if (*cursor_ == '0') {
      ++cursor_;
      return cursor_ == end_ || !is_digit(*cursor_);
    }
    const char* const start = cursor_;
    while (cursor_ != end_ && is_digit(*cursor_)) {
      const auto digit = static_cast<std::uint64_t>(*cursor_++ - '0');
      if (scan.sig_digits < 15U) {
        scan.mantissa = (scan.mantissa * 10U) + digit;
        ++scan.sig_digits;
      } else {
        scan.exact_mantissa = false;
      }
    }
    if (cursor_ == start) {
      return false;
    }
    scan.nonzero = true;
    return true;
  }

  [[nodiscard]] bool scan_frac_part(number_scan& scan) noexcept {
    ++cursor_;
    const char* const start = cursor_;
    while (cursor_ != end_ && is_digit(*cursor_)) {
      const auto digit = static_cast<std::uint64_t>(*cursor_++ - '0');
      if (!scan.nonzero && digit == 0U) {
        continue;
      }
      scan.nonzero = true;
      const auto offset = static_cast<std::size_t>(cursor_ - start);
      if (scan.exact_mantissa && scan.sig_digits < 15U && offset <= 64U) {
        scan.mantissa = (scan.mantissa * 10U) + digit;
        ++scan.sig_digits;
        scan.frac_exp = -static_cast<int>(offset);
      } else {
        scan.exact_mantissa = false;
      }
    }
    return cursor_ != start;
  }

  [[nodiscard]] bool scan_exp_part(number_scan& scan) noexcept {
    ++cursor_;
    bool neg_exp = false;
    if (cursor_ != end_ && (*cursor_ == '+' || *cursor_ == '-')) {
      neg_exp = *cursor_++ == '-';
    }
    const char* const start = cursor_;
    int exp_mag = 0;
    while (cursor_ != end_ && is_digit(*cursor_)) {
      if (exp_mag <= 1000) {
        exp_mag = (exp_mag * 10) + (*cursor_ - '0');
      } else {
        scan.exact_mantissa = false;
      }
      ++cursor_;
    }
    if (cursor_ == start) {
      return false;
    }
    scan.exp10 = neg_exp ? -exp_mag : exp_mag;
    return true;
  }

  [[nodiscard]] bool finish_double(const number_scan& scan,
                                   double& out) const noexcept {
    if (!scan.nonzero) {
      out = scan.negative ? -0.0 : 0.0;
      return true;
    }
    if (scan.exact_mantissa) {
      const int total_exp = scan.frac_exp + scan.exp10;
      if (total_exp >= -22 && total_exp <= 22) {
        auto result = static_cast<double>(scan.mantissa);
        if (total_exp > 0) {
          result *= exact_pow10[static_cast<std::size_t>(total_exp)];
        } else if (total_exp < 0) {
          result /= exact_pow10[static_cast<std::size_t>(-total_exp)];
        }
        out = scan.negative ? -result : result;
        return true;
      }
    }
    double parsed = 0.0;
    const auto [ptr, ec] =
        std::from_chars(scan.start, cursor_, parsed, std::chars_format::general);
    if (ec != std::errc{} || ptr != cursor_) {
      return false;
    }
    out = parsed;
    return true;
  }

  // Advances over ASCII plain characters (no '"', '\\', control, or >= 0x80).
  void advance_plain() noexcept {
    while (remaining() >= word_size) {
      const std::uint64_t mask = non_plain_mask(load_word(cursor_));
      if (mask != 0U) {
        cursor_ += first_marked_byte(mask);
        return;
      }
      cursor_ += word_size;
    }
    while (cursor_ != end_) {
      const auto byte = static_cast<unsigned char>(*cursor_);
      if (byte < 0x20U || byte >= 0x80U || byte == '"' || byte == '\\') {
        return;
      }
      ++cursor_;
    }
  }

  [[nodiscard]] bool skip_utf8() noexcept {
    const auto length = utf8_sequence_length({cursor_, remaining()});
    if (length == 0) {
      return false;
    }
    cursor_ += length;
    return true;
  }

  // Scans from after opening '"'; returns true if closing '"' is reached without '\\'.
  // On false: cursor_ points at '\\' if escaped, or at the offending byte / end_.
  [[nodiscard]] bool scan_plain_string() noexcept {
    while (cursor_ != end_) {
      advance_plain();
      if (cursor_ == end_) {
        return false;
      }
      const auto byte = static_cast<unsigned char>(*cursor_);
      if (byte == '"') [[likely]] {
        ++cursor_;
        return true;
      }
      if (byte < 0x80U) {
        return false;
      }
      if (!skip_utf8()) {
        return false;
      }
    }
    return false;
  }

  [[nodiscard]] bool read_hex_quad(std::uint32_t& out) noexcept {
    if (remaining() < 4U) {
      return false;
    }
    std::uint32_t value = 0;
    for (int i = 0; i < 4; ++i) {
      const int digit = hex_value(*cursor_++);
      if (digit < 0) {
        return false;
      }
      value = (value << 4U) | static_cast<std::uint32_t>(digit);
    }
    out = value;
    return true;
  }

  [[nodiscard]] bool read_unicode_escape(std::uint32_t& code_point) noexcept {
    if (!read_hex_quad(code_point)) {
      return false;
    }
    if (code_point >= 0xDC00U && code_point <= 0xDFFFU) {
      return false;
    }
    if (code_point >= 0xD800U && code_point <= 0xDBFFU) {
      if (remaining() < 2U || cursor_[0] != '\\' || cursor_[1] != 'u') {
        return false;
      }
      cursor_ += 2;
      std::uint32_t low = 0;
      if (!read_hex_quad(low) || low < 0xDC00U || low > 0xDFFFU) {
        return false;
      }
      code_point = 0x10000U + ((code_point - 0xD800U) << 10U) + (low - 0xDC00U);
    }
    return true;
  }

  [[nodiscard]] bool decode_escape(std::string& out) {
    ++cursor_; // skip '\\'
    if (cursor_ == end_) {
      return false;
    }
    const char escaped = *cursor_++;
    if (escaped == 'u') {
      std::uint32_t code_point = 0;
      if (!read_unicode_escape(code_point)) {
        return false;
      }
      append_utf8(out, code_point);
      return true;
    }
    const char decoded = simple_escape(escaped);
    if (decoded == '\0') {
      return false;
    }
    out.push_back(decoded);
    return true;
  }

  [[nodiscard]] bool finish_escaped_string(std::string& out) {
    while (cursor_ != end_) {
      if (*cursor_ == '\\') {
        if (!decode_escape(out)) {
          return false;
        }
        continue;
      }
      const char* const run = cursor_;
      advance_plain();
      out.append(run, cursor_);
      if (cursor_ == end_) {
        return false;
      }
      const auto byte = static_cast<unsigned char>(*cursor_);
      if (byte == '"') {
        ++cursor_;
        return true;
      }
      if (byte == '\\') {
        continue;
      }
      if (byte < 0x80U) {
        return false;
      }
      const char* const utf_start = cursor_;
      if (!skip_utf8()) {
        return false;
      }
      out.append(utf_start, cursor_);
    }
    return false;
  }

  [[nodiscard]] bool skip_escape() noexcept {
    ++cursor_; // skip '\\'
    if (cursor_ == end_) {
      return false;
    }
    const char escaped = *cursor_++;
    if (escaped == 'u') {
      std::uint32_t code_point = 0;
      return read_unicode_escape(code_point);
    }
    return simple_escape(escaped) != '\0';
  }

  [[nodiscard]] bool skip_string() noexcept {
    if (cursor_ == end_ || *cursor_ != '"') {
      return false;
    }
    ++cursor_;
    while (cursor_ != end_) {
      advance_plain();
      if (cursor_ == end_) {
        return false;
      }
      const auto byte = static_cast<unsigned char>(*cursor_);
      if (byte == '"') [[likely]] {
        ++cursor_;
        return true;
      }
      if (byte == '\\') {
        if (!skip_escape()) {
          return false;
        }
        continue;
      }
      if (byte < 0x80U || !skip_utf8()) {
        return false;
      }
    }
    return false;
  }

  template <char Open, char Close>
  [[nodiscard]] bool begin_container(bool& empty) noexcept {
    skip_ws();
    if (cursor_ == end_ || *cursor_ != Open || depth_ >= max_json_depth) {
      return false;
    }
    ++depth_;
    ++cursor_;
    skip_ws();
    if (cursor_ != end_ && *cursor_ == Close) {
      ++cursor_;
      --depth_;
      empty = true;
      return true;
    }
    empty = false;
    return true;
  }

  [[nodiscard]] bool after_container_item(const char close, bool& done) noexcept {
    skip_ws();
    if (cursor_ == end_) {
      return false;
    }
    if (*cursor_ == close) {
      ++cursor_;
      --depth_;
      done = true;
      return true;
    }
    if (*cursor_ == ',') {
      ++cursor_;
      done = false;
      return true;
    }
    return false;
  }

  [[nodiscard]] bool skip_array() noexcept {
    bool empty = false;
    if (!begin_array(empty)) {
      return false;
    }
    if (empty) {
      return true;
    }
    bool done = false;
    while (!done) {
      if (!skip_value() || !after_array_element(done)) {
        return false;
      }
    }
    return true;
  }

  [[nodiscard]] bool skip_object() noexcept {
    bool empty = false;
    if (!begin_object(empty)) {
      return false;
    }
    if (empty) {
      return true;
    }
    bool done = false;
    while (!done) {
      skip_ws();
      if (!skip_string()) {
        return false;
      }
      skip_ws();
      if (cursor_ == end_ || *cursor_ != ':') {
        return false;
      }
      ++cursor_;
      if (!skip_value() || !after_object_value(done)) {
        return false;
      }
    }
    return true;
  }

  [[nodiscard]] bool skip_value_trimmed() noexcept {
    if (cursor_ == end_) {
      return false;
    }
    switch (*cursor_) {
    case '{':
      return skip_object();
    case '[':
      return skip_array();
    case '"':
      return skip_string();
    case 't':
      return consume_literal("true");
    case 'f':
      return consume_literal("false");
    case 'n':
      return consume_literal("null");
    default: {
      double ignored = 0.0;
      return consume_double(ignored);
    }
    }
  }

  const char* begin_{};
  const char* cursor_{};
  const char* end_{};
  std::size_t depth_{};
};

} // namespace schemacpp::detail
