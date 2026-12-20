#include "json/core.hpp" // IWYU pragma: keep

#include "json/document.hpp"

#include "json/number.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <schemacpp/detail/json_text.hpp>
#include <schemacpp/error.hpp>
#include <schemacpp/json.hpp>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace schemacpp::detail::json {

class Builder {
public:
  [[nodiscard]] static Value make(std::nullptr_t) noexcept { return {}; }

  [[nodiscard]] static Value make(const bool data) noexcept {
    return {JsonKind::boolean, 0, {.boolean = data}};
  }

  [[nodiscard]] static Value make(const std::int64_t data) noexcept {
    return {JsonKind::signed_integer, 0, {.signed_integer = data}};
  }

  [[nodiscard]] static Value make(const std::uint64_t data) noexcept {
    return {JsonKind::unsigned_integer, 0, {.unsigned_integer = data}};
  }

  [[nodiscard]] static Value make(const double data) noexcept {
    return {JsonKind::number, 0, {.number = data}};
  }

  [[nodiscard]] static Value make(const std::string_view data) noexcept {
    Value::Payload payload{};
    payload.text = data.data();
    return {JsonKind::string, data.size(), payload};
  }

  [[nodiscard]] static Value make(const Array data) noexcept {
    return {JsonKind::array, data.size(), {.elements = data.data()}};
  }

  [[nodiscard]] static Value make(const Object data, const bool repeated) noexcept {
    Value object{JsonKind::object, data.size(), {.members = data.data()}};
    if (repeated) {
      object.meta_ |= Value::duplicate_bit;
    }
    return object;
  }

  static void set_source(Value& value, const std::string_view source) noexcept {
    value.source_ = source;
  }

  [[nodiscard]] static bool raw_boolean(const Value& value) noexcept {
    return value.payload_.boolean;
  }

  [[nodiscard]] static std::int64_t raw_signed(const Value& value) noexcept {
    return value.payload_.signed_integer;
  }

  [[nodiscard]] static std::uint64_t raw_unsigned(const Value& value) noexcept {
    return value.payload_.unsigned_integer;
  }

  [[nodiscard]] static double raw_number(const Value& value) noexcept {
    return value.payload_.number;
  }

  [[nodiscard]] static std::string_view raw_string(const Value& value) noexcept {
    return {value.payload_.text, value.extent()};
  }
};

// Header of a chunk whose payload bytes immediately follow it.
struct alignas(std::max_align_t) Chunk {
  Chunk* next{};
};

void* Arena::take(const std::size_t bytes, const std::align_val_t alignment) {
  // Chunk base is max_align_t-aligned, so aligning `used_` yields an aligned address.
  const auto multiple = static_cast<std::size_t>(alignment);
  std::size_t start = (used_ + multiple - 1U) & ~(multiple - 1U);
  if (start > capacity_ || bytes > capacity_ - start) {
    if (bytes > next_chunk_) {
      return allocate_oversized(bytes);
    }
    add_chunk(bytes);
    start = 0;
  }
  used_ = start + bytes;
  return base_ + start;
}

void* Arena::allocate_oversized(const std::size_t bytes) {
  // Exact-sized side chunk: keeps the active chunk's remaining slack and does
  // not inflate next_chunk_ for later small allocations.
  void* const memory = ::operator new(sizeof(Chunk) + bytes);
  chunks_.reset(::new (memory) Chunk{.next = chunks_.release()});
  return static_cast<char*>(memory) + sizeof(Chunk);
}

void Arena::add_chunk(const std::size_t bytes) {
  const std::size_t size = std::max(next_chunk_, bytes);
  next_chunk_ = std::min(size * 2U, max_chunk);
  void* const memory = ::operator new(sizeof(Chunk) + size);
  chunks_.reset(::new (memory) Chunk{.next = chunks_.release()});
  base_ = static_cast<char*>(memory) + sizeof(Chunk);
  used_ = 0;
  capacity_ = size;
}

void ReleaseChunks::operator()(Chunk* head) const noexcept {
  while (head != nullptr) {
    Chunk* const next = head->next;
    ::operator delete(head);
    head = next;
  }
}

namespace {

// Placeholder value type for validation-only Reader<false>.
struct Discard {};

[[nodiscard]] bool is_whitespace(const char character) noexcept {
  return character == ' ' || character == '\t' || character == '\n' ||
         character == '\r';
}

[[nodiscard]] bool is_digit(const char character) noexcept {
  return character >= '0' && character <= '9';
}

[[nodiscard]] int hex_value(const char character) noexcept {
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

// SWAR 8-byte string scan; bytes_below/bytes_equal assume bound <= 0x80.
constexpr std::size_t word_size = sizeof(std::uint64_t);
constexpr std::uint64_t byte_ones = 0x0101010101010101U;
constexpr std::uint64_t byte_highs = 0x8080808080808080U;

[[nodiscard]] std::uint64_t load_word(const char* bytes) noexcept {
  std::uint64_t word = 0;
  std::memcpy(&word, bytes, word_size);
  return word;
}

[[nodiscard]] constexpr std::uint64_t bytes_below(const std::uint64_t word,
                                                  const std::uint64_t bound) noexcept {
  return (word - (byte_ones * bound)) & ~word & byte_highs;
}

[[nodiscard]] constexpr std::uint64_t bytes_equal(const std::uint64_t word,
                                                  const unsigned char byte) noexcept {
  return bytes_below(word ^ (byte_ones * byte), 1U);
}

[[nodiscard]] constexpr std::uint64_t escape_mask(const std::uint64_t word) noexcept {
  return bytes_below(word, 0x20U) | bytes_equal(word, '"') | bytes_equal(word, '\\');
}

[[nodiscard]] constexpr std::uint64_t
non_plain_mask(const std::uint64_t word) noexcept {
  return (word & byte_highs) | escape_mask(word);
}

[[nodiscard]] constexpr std::size_t
first_marked_byte(const std::uint64_t mask) noexcept {
  if constexpr (std::endian::native == std::endian::little) {
    return static_cast<std::size_t>(std::countr_zero(mask)) >> 3U;
  } else {
    return static_cast<std::size_t>(std::countl_zero(mask)) >> 3U;
  }
}

// Sizing for owning parses (input copy + nodes + unescaped strings in one chunk).
[[nodiscard]] std::size_t first_chunk_for_owned(const std::size_t size) noexcept {
  constexpr std::size_t smallest = 128;
  constexpr std::size_t small_limit = 256;
  constexpr std::size_t medium_limit = std::size_t{512} << 10U;
  constexpr std::size_t slack = std::size_t{64} << 10U;
  if (size <= small_limit) {
    return std::max(size * 5U, smallest);
  }
  if (size <= medium_limit) {
    return (size * 4U) + 64U;
  }
  return size + slack;
}

[[nodiscard]] std::size_t next_chunk_for_owned(const std::size_t size,
                                               const std::size_t first) noexcept {
  constexpr std::size_t medium_limit = std::size_t{512} << 10U;
  constexpr std::size_t large_step = std::size_t{64} << 10U;
  constexpr std::size_t max_step = std::size_t{1} << 20U;
  if (size > medium_limit) {
    return large_step;
  }
  return std::clamp(first / 2U, std::size_t{256}, max_step);
}

// Sizing for borrowed parses (input is not copied; local stack handles small inputs).
[[nodiscard]] std::size_t first_chunk_for_borrowed(const std::size_t size) noexcept {
  constexpr std::size_t smallest = 512;
  constexpr std::size_t largest = std::size_t{1} << 20U;
  constexpr std::size_t scale = 3U;
  if (size >= largest / scale) {
    return largest;
  }
  return std::max(size * scale, smallest);
}

[[nodiscard]] std::string_view stored_text(Arena& arena, const char* const first,
                                           const char* const last) {
  const auto size = static_cast<std::size_t>(last - first);
  if (size == 0) {
    // Non-null "" view: an empty string must remain distinguishable from null.
    return std::string_view{""};
  }
  auto* const stored = arena.allocate<char>(size);
  std::memcpy(stored, first, size);
  return {stored, size};
}

template <class T>
[[nodiscard]] std::span<const T> stored_contents(Arena& arena,
                                                 const std::span<const T> values) {
  if (values.empty()) {
    return {};
  }
  auto* const stored = arena.allocate<T>(values.size());
  std::uninitialized_copy_n(values.data(), values.size(), stored);
  return {stored, values.size()};
}

template <class Sink> void append_utf8(Sink& output, const std::uint32_t code_point) {
  const auto byte = [](const std::uint32_t value) { return static_cast<char>(value); };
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

[[nodiscard]] char simple_escape(const char escape) noexcept {
  switch (escape) {
  case '"':
  case '\\':
  case '/':
    return escape;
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

[[nodiscard]] bool in_key_order(const std::span<const Member> members) noexcept {
  return std::ranges::adjacent_find(members,
                                    [](const Member& left, const Member& right) {
                                      return !(left.key < right.key);
                                    }) == members.end();
}

// Between two values in source order, the first quote opens the latter key.
// Keep only its decoded name and a slice ending there, even for escaped keys.
[[nodiscard]] Member repeated_key(const std::span<const Member> members,
                                  const std::size_t index, const char* const begin) {
  const std::string_view gap{members[index - 1].value.source().end(),
                             members[index].value.source().begin()};
  const std::string_view prefix{begin, gap.data() + gap.find('"')};
  Member diagnostic{.key = members[index].key};
  Builder::set_source(diagnostic.value, prefix);
  return diagnostic;
}

// Stack-first scratch buffer for trivial items; frees old heap storage on growth
// instead of leaking prior capacities into a bump arena.
template <typename T, std::size_t InlineCapacity> class ScratchStack {
  static_assert(std::is_trivially_copyable_v<T>);
  static_assert(std::is_trivially_destructible_v<T>);
  static_assert(alignof(T) <= alignof(std::max_align_t));

public:
  ScratchStack() noexcept = default;
  ~ScratchStack() noexcept { ::operator delete(heap_); }
  ScratchStack(const ScratchStack&) = delete;
  ScratchStack& operator=(const ScratchStack&) = delete;

  [[nodiscard]] const T* data() const noexcept { return data_; }
  [[nodiscard]] std::size_t size() const noexcept { return size_; }

  void clear() noexcept { size_ = 0; }

  [[nodiscard]] std::span<T> reserve(const std::size_t count) {
    if (count > capacity_) [[unlikely]] {
      grow(count);
    }
    return {data_, count};
  }

  void push(const T& value) {
    if (size_ == capacity_) [[unlikely]] {
      grow(size_ + 1);
    }
    std::construct_at(data_ + size_, value);
    ++size_;
  }

  void push_back(const T value) { push(value); }

  void append(const T* const first, const T* const last) {
    const auto count = static_cast<std::size_t>(last - first);
    if (count == 0) {
      return;
    }
    const std::size_t next_size = size_ + count;
    if (next_size > capacity_) [[unlikely]] {
      grow(next_size);
    }
    std::uninitialized_copy_n(first, count, data_ + size_);
    size_ = next_size;
  }

  [[nodiscard]] std::span<const T> pop(const std::size_t first) noexcept {
    const auto end = std::exchange(size_, first);
    return {data_ + first, end - first};
  }

private:
  void grow(const std::size_t needed) {
    const std::size_t next_cap = std::max(needed, capacity_ * 2U);
    auto* const next = static_cast<T*>(::operator new(next_cap * sizeof(T)));
    if (size_ != 0) {
      std::uninitialized_copy_n(data_, size_, next);
    }
    ::operator delete(heap_);
    heap_ = next;
    data_ = next;
    capacity_ = next_cap;
  }

  // Deliberately uninitialized so scalar-only parses do not memset scratch storage.
  alignas(T) std::array<char, InlineCapacity * sizeof(T)> local_;
  T* data_{reinterpret_cast<T*>(local_.data())};
  T* heap_{};
  std::size_t size_{};
  std::size_t capacity_{InlineCapacity};
};

// Copies members sorted by key (last occurrence wins for duplicates); sorts indices
// to preserve document order stability without moving Member structs.
[[nodiscard]] Value stored_object(Arena& arena, const std::span<const Member> members,
                                  ScratchStack<std::uint32_t, 32>& indices,
                                  const char* const begin) {
  if (in_key_order(members)) {
    return Builder::make(stored_contents(arena, members), false);
  }
  const auto order = indices.reserve(members.size());
  for (std::size_t position = 0; position < order.size(); ++position) {
    std::construct_at(order.data() + position, static_cast<std::uint32_t>(position));
  }
  std::ranges::sort(order,
                    [members](const std::uint32_t left, const std::uint32_t right) {
                      const auto compared = members[left].key <=> members[right].key;
                      return std::is_eq(compared) ? left < right : std::is_lt(compared);
                    });
  auto* const stored = arena.allocate<Member>(members.size());
  std::size_t kept = 0;
  std::size_t repeated = members.size();
  for (std::size_t index = 0; index < order.size(); ++index) {
    const Member& member = members[order[index]];
    const bool replaced =
        index + 1 < order.size() && members[order[index + 1]].key == member.key;
    if (replaced) {
      repeated = std::min(repeated, static_cast<std::size_t>(order[index + 1]));
    } else {
      std::construct_at(stored + kept, member);
      ++kept;
    }
  }
  // When keys repeat, one already allocated slot after the visible members
  // can hold the diagnostic. A later view need never reparse the source.
  if (kept < members.size()) {
    std::construct_at(stored + kept, repeated_key(members, repeated, begin));
  }
  return Builder::make(Object{stored, kept}, kept < members.size());
}

struct Workspace {
  explicit Workspace(Arena& document_arena) noexcept : arena{&document_arena} {}

  Arena* arena;
  // Stacks of open container items; finished containers pop their tail slice.
  ScratchStack<Value, 32> values{};
  ScratchStack<Member, 32> members{};
  ScratchStack<std::uint32_t, 32> order{};
  // Scratch buffer for unescaping a string.
  ScratchStack<char, 256> text{};
};

// Shared recursive-descent grammar for parser (Build=true) and allocation-free
// validator (Build=false); fail() isolates rejection state from the hot path.
template <bool Build> class Reader {
public:
  using Out = std::conditional_t<Build, Value, Discard>;
  using Text = std::conditional_t<Build, std::string_view, Discard>;
  using Work = std::conditional_t<Build, Workspace*, Discard>;

  explicit Reader(const std::string_view text, const std::size_t depth = 0) noexcept
    requires(!Build)
      : begin_(text.data()), cursor_(text.data()), end_(text.data() + text.size()),
        depth_(depth) {}

  Reader(const std::string_view text, Workspace* const workspace) noexcept
    requires Build
      : begin_(text.data()), cursor_(text.data()), end_(text.data() + text.size()),
        work_(workspace) {}

  [[nodiscard]] bool document(Out& out) {
    skip_whitespace();
    if (at_end()) {
      return fail(Fault::empty_input, cursor_);
    }
    if (!value(out)) {
      return false;
    }
    skip_whitespace();
    return at_end() || fail(Fault::text_after_value, cursor_);
  }

  [[nodiscard]] Rejection rejection() const noexcept {
    return {.fault = fault_, .offset = static_cast<std::size_t>(stop_ - begin_)};
  }

private:
  // Cold so GCC lays out error-recording paths off the hot parse path.
  [[gnu::cold]] [[nodiscard]] bool fail(const Fault fault,
                                        const char* const at) noexcept {
    fault_ = fault;
    stop_ = at;
    return false;
  }

  [[nodiscard]] bool fail_here(const Fault fault) noexcept {
    return fail(at_end() ? Fault::end_of_input : fault, cursor_);
  }

  [[nodiscard]] bool at_end() const noexcept { return cursor_ == end_; }

  [[nodiscard]] std::size_t remaining() const noexcept {
    return static_cast<std::size_t>(end_ - cursor_);
  }

  [[nodiscard]] bool next_is(const char character) const noexcept {
    return cursor_ != end_ && *cursor_ == character;
  }

  void skip_whitespace() noexcept {
    while (cursor_ != end_ && is_whitespace(*cursor_)) {
      ++cursor_;
    }
  }

  template <class T> static void emit(Out& out, const T data) {
    if constexpr (Build) {
      out = Builder::make(data);
    }
  }

  // Current stack depth marking where the newly opened container's items begin.
  [[nodiscard]] std::size_t open_values() const noexcept {
    if constexpr (Build) {
      return work_->values.size();
    } else {
      return 0;
    }
  }

  [[nodiscard]] std::size_t open_members() const noexcept {
    if constexpr (Build) {
      return work_->members.size();
    } else {
      return 0;
    }
  }

  [[nodiscard]] bool value(Out& out) {
    skip_whitespace();
    if (at_end()) {
      return fail(Fault::end_of_input, cursor_);
    }
    // `start` (here) and `first` (array/object) are used only when Build == true.
    [[maybe_unused]] const char* const start = cursor_;
    if (!parse_value(out)) {
      return false;
    }
    if constexpr (Build) {
      Builder::set_source(out, std::string_view{start, cursor_});
    }
    return true;
  }

  [[nodiscard]] bool parse_value(Out& out) {
    switch (*cursor_) {
    case '{':
      return object(out);
    case '[':
      return array(out);
    case '"':
      return string_value(out);
    case 't':
      return literal("true", out, true);
    case 'f':
      return literal("false", out, false);
    case 'n':
      return literal("null", out, nullptr);
    default:
      return number(out);
    }
  }

  template <class T>
  [[nodiscard]] bool literal(const std::string_view word, Out& out, T data) {
    if (remaining() < word.size() ||
        std::memcmp(cursor_, word.data(), word.size()) != 0) {
      return wrong_literal(word);
    }
    cursor_ += word.size();
    emit(out, data);
    return true;
  }

  // Distinguish truncated literal prefix (end_of_input) from invalid token.
  [[nodiscard]] bool wrong_literal(const std::string_view word) noexcept {
    const std::string_view rest{cursor_, remaining()};
    if (rest.size() < word.size() && word.starts_with(rest)) {
      return fail(Fault::end_of_input, end_);
    }
    return fail(Fault::expected_value, cursor_);
  }

  [[nodiscard]] bool enter() noexcept {
    if (++depth_ > max_depth) {
      return fail(Fault::too_deep, cursor_);
    }
    ++cursor_;
    return true;
  }

  [[nodiscard]] bool separator(const char close, bool& closed) noexcept {
    skip_whitespace();
    if (at_end()) {
      return fail(Fault::end_of_input, cursor_);
    }
    const char character = *cursor_;
    closed = character == close;
    if (!closed && character != ',') {
      return fail(close == ']' ? Fault::expected_comma_or_bracket
                               : Fault::expected_comma_or_brace,
                  cursor_);
    }
    ++cursor_;
    return true;
  }

  [[nodiscard]] bool array(Out& out) {
    if (!enter()) {
      return false;
    }
    [[maybe_unused]] const std::size_t first = open_values();
    skip_whitespace();
    bool closed = next_is(']');
    if (closed) {
      ++cursor_;
    }
    while (!closed) {
      Out element{};
      if (!value(element) || !separator(']', closed)) {
        return false;
      }
      if constexpr (Build) {
        work_->values.push(element);
      }
    }
    --depth_;
    if constexpr (Build) {
      emit(out, stored_contents(*work_->arena, work_->values.pop(first)));
    }
    return true;
  }

  [[nodiscard]] bool member() {
    skip_whitespace();
    Text key{};
    if (!next_is('"')) {
      return fail_here(Fault::expected_key);
    }
    if (!read_string(key)) {
      return false;
    }
    skip_whitespace();
    if (!next_is(':')) {
      return fail_here(Fault::expected_colon);
    }
    ++cursor_;
    Out element{};
    if (!value(element)) {
      return false;
    }
    if constexpr (Build) {
      work_->members.push(Member{.key = key, .value = element});
    }
    return true;
  }

  [[nodiscard]] bool object(Out& out) {
    if (!enter()) {
      return false;
    }
    [[maybe_unused]] const std::size_t first = open_members();
    skip_whitespace();
    bool closed = next_is('}');
    if (closed) {
      ++cursor_;
    }
    while (!closed) {
      if (!member() || !separator('}', closed)) {
        return false;
      }
    }
    --depth_;
    if constexpr (Build) {
      out =
          stored_object(*work_->arena, work_->members.pop(first), work_->order, begin_);
    }
    return true;
  }

  [[nodiscard]] bool string_value(Out& out) {
    Text text{};
    if (!read_string(text)) {
      return false;
    }
    emit(out, text);
    return true;
  }

  // Unescaped strings slice directly into the arena's input copy; escaped strings
  // assemble runs in work_->text before copying into the arena.
  [[nodiscard]] bool read_string(Text& text) {
    const char* const quote = cursor_++;
    const char* run = cursor_;
    bool escaped = false;
    while (cursor_ != end_) {
      if (remaining() >= word_size) {
        const std::uint64_t mask = non_plain_mask(load_word(cursor_));
        if (mask == 0U) {
          cursor_ += word_size;
          continue;
        }
        cursor_ += first_marked_byte(mask);
      }
      const auto byte = static_cast<unsigned char>(*cursor_);
      if (byte == '"') {
        finish_text(text, run, escaped);
        ++cursor_;
        return true;
      }
      if (byte == '\\') {
        keep_run(run, escaped);
        if (!escape()) {
          return fail_inside(quote);
        }
        run = cursor_;
        continue;
      }
      if (byte < 0x20U) {
        return fail(Fault::control_character, cursor_);
      }
      if (byte < 0x80U) {
        ++cursor_;
      } else if (!utf8_sequence(byte)) {
        return fail_inside(quote);
      }
    }
    return fail(Fault::unterminated_string, quote);
  }

  void keep_run(const char* const run, bool& escaped) {
    if constexpr (Build) {
      if (!escaped) {
        work_->text.clear();
        escaped = true;
      }
      work_->text.append(run, cursor_);
    } else {
      static_cast<void>(run);
      static_cast<void>(escaped);
    }
  }

  void finish_text(Text& text, const char* const run, const bool escaped) {
    if constexpr (Build) {
      if (!escaped) {
        text = std::string_view{run, cursor_};
        return;
      }
      work_->text.append(run, cursor_);
      text = stored_text(*work_->arena, work_->text.data(),
                         work_->text.data() + work_->text.size());
    } else {
      static_cast<void>(text);
      static_cast<void>(run);
      static_cast<void>(escaped);
    }
  }

  // Remap premature EOF inside a string to unterminated_string at opening quote.
  [[nodiscard]] bool fail_inside(const char* const quote) noexcept {
    return fault_ == Fault::end_of_input && fail(Fault::unterminated_string, quote);
  }

  [[nodiscard]] bool utf8_sequence(const unsigned char lead) noexcept {
    const auto expected = utf8_lead_of(lead);
    if (expected.length == 0) {
      return fail(Fault::invalid_utf8, cursor_);
    }
    if (remaining() < expected.length) {
      return cut_short(expected);
    }
    if (!utf8_follows(cursor_, expected, expected.length)) {
      return fail(Fault::invalid_utf8, cursor_);
    }
    cursor_ += expected.length;
    return true;
  }

  // Truncated UTF-8 is end_of_input only if the prefix bytes are valid.
  [[nodiscard]] bool cut_short(const utf8_lead& expected) noexcept {
    return utf8_follows(cursor_, expected, remaining())
               ? fail(Fault::end_of_input, end_)
               : fail(Fault::invalid_utf8, cursor_);
  }

  [[nodiscard]] bool escape() {
    const char* const backslash = cursor_++;
    if (at_end()) {
      return fail(Fault::end_of_input, cursor_);
    }
    const char escaped = *cursor_++;
    if (escaped == 'u') {
      return unicode_escape(backslash);
    }
    const char decoded = simple_escape(escaped);
    if (decoded == '\0') {
      return fail(Fault::invalid_escape, backslash);
    }
    if constexpr (Build) {
      work_->text.push_back(decoded);
    }
    return true;
  }

  [[nodiscard]] bool hex_quad(const char* const backslash,
                              std::uint32_t& value) noexcept {
    if (remaining() < 4) {
      // EOF unless a remaining byte is already non-hex.
      const bool digits_so_far = std::ranges::all_of(
          std::string_view{cursor_, remaining()},
          [](const char character) { return hex_value(character) >= 0; });
      return digits_so_far ? fail(Fault::end_of_input, end_)
                           : fail(Fault::invalid_escape, backslash);
    }
    value = 0;
    for (int index = 0; index < 4; ++index) {
      const int digit = hex_value(*cursor_++);
      if (digit < 0) {
        return fail(Fault::invalid_escape, backslash);
      }
      value = (value << 4U) | static_cast<std::uint32_t>(digit);
    }
    return true;
  }

  [[nodiscard]] bool unicode_escape(const char* const backslash) {
    std::uint32_t code_point = 0;
    if (!hex_quad(backslash, code_point)) {
      return false;
    }
    if (code_point >= 0xDC00U && code_point <= 0xDFFFU) {
      return fail(Fault::invalid_escape, backslash);
    }
    if (code_point >= 0xD800U && code_point <= 0xDBFFU &&
        !low_surrogate(backslash, code_point)) {
      return false;
    }
    if constexpr (Build) {
      append_utf8(work_->text, code_point);
    }
    return true;
  }

  // Expect \uXXXX low surrogate immediately after high surrogate; errors blame high.
  [[nodiscard]] bool low_surrogate(const char* const backslash,
                                   std::uint32_t& code_point) noexcept {
    constexpr std::string_view introducer = "\\u";
    const std::string_view next{cursor_, std::min(remaining(), introducer.size())};
    if (next != introducer) {
      return introducer.starts_with(next) ? fail(Fault::end_of_input, end_)
                                          : fail(Fault::invalid_escape, backslash);
    }
    cursor_ += introducer.size();
    std::uint32_t low = 0;
    if (!hex_quad(backslash, low)) {
      return false;
    }
    if (low < 0xDC00U || low > 0xDFFFU) {
      return fail(Fault::invalid_escape, backslash);
    }
    code_point = 0x10000U + ((code_point - 0xD800U) << 10U) + (low - 0xDC00U);
    return true;
  }

  [[nodiscard]] bool digits() noexcept {
    const char* start = cursor_;
    while (cursor_ != end_ && is_digit(*cursor_)) {
      ++cursor_;
    }
    return cursor_ != start;
  }

  [[nodiscard]] bool required_digits() noexcept {
    return digits() || fail_here(Fault::expected_digit);
  }

  [[nodiscard]] bool exponent() noexcept {
    ++cursor_;
    if (next_is('+') || next_is('-')) {
      ++cursor_;
    }
    return required_digits();
  }

  // Scans RFC 8259 number syntax; clears `plain` on fraction or exponent.
  [[nodiscard]] bool scan_number(bool& plain) noexcept {
    const bool negative = next_is('-');
    if (negative) {
      ++cursor_;
    }
    if (next_is('0')) {
      ++cursor_;
    } else if (!digits()) {
      // Missing digit after '-', else value() routed an invalid starting byte here.
      return negative ? fail_here(Fault::expected_digit)
                      : fail(Fault::expected_value, cursor_);
    }
    if (next_is('.')) {
      ++cursor_;
      if (!required_digits()) {
        return false;
      }
      plain = false;
    }
    if (next_is('e') || next_is('E')) {
      plain = false;
      return exponent();
    }
    return true;
  }

  [[nodiscard]] bool number(Out& out) {
    const char* start = cursor_;
    bool plain = true;
    if (!scan_number(plain)) {
      return false;
    }
    const std::string_view token{start, cursor_};
    if (plain && integer(token, out)) {
      return true;
    }
    const auto converted = parse_double(start, cursor_);
    if (!converted) {
      return fail(Fault::number_out_of_range, start);
    }
    emit(out, *converted);
    return true;
  }

  // Fast-path plain integer parsing; returns false to fall back to double.
  [[nodiscard]] static bool integer(std::string_view token, Out& out) {
    const bool negative = token.front() == '-';
    if (negative) {
      token.remove_prefix(1);
    }
    constexpr auto max = std::numeric_limits<std::uint64_t>::max();
    std::uint64_t magnitude = 0;
    for (const char digit : token) {
      const auto value = static_cast<std::uint64_t>(digit - '0');
      if (magnitude > (max - value) / 10U) {
        return false;
      }
      magnitude = (magnitude * 10U) + value;
    }
    if (!negative) {
      emit(out, magnitude);
      return true;
    }
    constexpr auto min_magnitude = std::uint64_t{1} << 63U;
    if (magnitude == 0 || magnitude > min_magnitude) {
      return false;
    }
    // Two's complement negation; 2^63 becomes the minimum int64.
    emit(out, static_cast<std::int64_t>(~magnitude + 1U));
    return true;
  }

  const char* begin_{};
  const char* cursor_{};
  const char* end_{};
  std::size_t depth_{};
  Fault fault_{};
  const char* stop_{};
  [[no_unique_address]] Work work_{};
};

// Fixed model-facing fault phrases in Fault enum order.
constexpr std::array<std::string_view, 15> fault_reasons{
    "empty input",         "unexpected end of input", "unexpected text after the value",
    "expected a value",    "expected a string key",   "expected ':'",
    "expected ',' or ']'", "expected ',' or '}'",     "expected a digit",
    "number out of range", "unterminated string",     "unescaped control character",
    "invalid escape",      "invalid UTF-8",           "nesting deeper than 256",
};
static_assert(fault_reasons.size() == std::to_underlying(Fault::too_deep) + 1U);
static_assert(max_depth == 256, "the too_deep phrase spells max_depth");

// Stable machine-readable classifications in Fault enum order.
constexpr std::array<JsonErrorKind, 15> fault_kinds{
    JsonErrorKind::empty_input,         JsonErrorKind::unexpected_end_of_input,
    JsonErrorKind::trailing_text,       JsonErrorKind::invalid_syntax,
    JsonErrorKind::invalid_syntax,      JsonErrorKind::invalid_syntax,
    JsonErrorKind::invalid_syntax,      JsonErrorKind::invalid_syntax,
    JsonErrorKind::invalid_syntax,      JsonErrorKind::number_out_of_range,
    JsonErrorKind::unterminated_string, JsonErrorKind::control_character,
    JsonErrorKind::invalid_escape,      JsonErrorKind::invalid_utf8,
    JsonErrorKind::nesting_too_deep,
};
static_assert(fault_kinds.size() == fault_reasons.size());

[[nodiscard]] bool is_continuation(const char byte) noexcept {
  return (static_cast<unsigned char>(byte) & 0xC0U) == 0x80U;
}

constexpr std::string_view digit_pairs =
    "00010203040506070809101112131415161718192021222324252627282930313233343536373839"
    "40414243444546474849505152535455565758596061626364656667686970717273747576777879"
    "8081828384858687888990919293949596979899";

void append_unsigned(std::string& output, std::uint64_t value, const bool negative) {
  std::array<char, 24> buffer;
  char* const end = buffer.data() + buffer.size();
  char* cursor = end;
  while (value >= 100U) {
    const auto pair = static_cast<std::size_t>((value % 100U) * 2U);
    value /= 100U;
    cursor -= 2;
    cursor[0] = digit_pairs[pair];
    cursor[1] = digit_pairs[pair + 1U];
  }
  if (value >= 10U) {
    const auto pair = static_cast<std::size_t>(value * 2U);
    cursor -= 2;
    cursor[0] = digit_pairs[pair];
    cursor[1] = digit_pairs[pair + 1U];
  } else {
    *--cursor = static_cast<char>('0' + value);
  }
  if (negative) {
    *--cursor = '-';
  }
  output.append(cursor, end);
}

void append_integer(std::string& output, const std::uint64_t value) {
  append_unsigned(output, value, false);
}

void append_integer(std::string& output, const std::int64_t value) {
  const bool negative = value < 0;
  const std::uint64_t magnitude =
      negative ? (std::uint64_t{0} - static_cast<std::uint64_t>(value))
               : static_cast<std::uint64_t>(value);
  append_unsigned(output, magnitude, negative);
}

void append_plain_quoted(std::string& output, const std::string_view text) {
  const std::size_t old_size = output.size();
  const std::size_t total = old_size + text.size() + 2U;
  output.resize_and_overwrite(
      total, [old_size, text](char* const buffer, const std::size_t) noexcept {
        buffer[old_size] = '"';
        if (!text.empty()) {
          std::memcpy(buffer + old_size + 1U, text.data(), text.size());
        }
        buffer[old_size + 1U + text.size()] = '"';
        return old_size + text.size() + 2U;
      });
}

[[nodiscard]] const char* short_escape(const unsigned char byte) noexcept {
  switch (byte) {
  case '"':
    return "\\\"";
  case '\\':
    return "\\\\";
  case '\b':
    return "\\b";
  case '\f':
    return "\\f";
  case '\n':
    return "\\n";
  case '\r':
    return "\\r";
  case '\t':
    return "\\t";
  default:
    return nullptr;
  }
}

[[nodiscard]] bool needs_escape(const char character) noexcept {
  const auto byte = static_cast<unsigned char>(character);
  return byte < 0x20U || byte == '"' || byte == '\\';
}

void append_escape(std::string& output, const unsigned char byte) {
  if (const char* escape = short_escape(byte)) {
    output.append(escape);
    return;
  }
  constexpr std::string_view hexadecimal = "0123456789ABCDEF";
  output.append("\\u00");
  output.push_back(hexadecimal[byte >> 4U]);
  output.push_back(hexadecimal[byte & 0x0FU]);
}

void write_value(const Value& value, std::string& output);

void write_array(const Array elements, std::string& output) {
  output.push_back('[');
  for (std::size_t index = 0; index < elements.size(); ++index) {
    if (index > 0) {
      output.push_back(',');
    }
    write_value(elements[index], output);
  }
  output.push_back(']');
}

void write_object(const Object members, std::string& output) {
  output.push_back('{');
  for (std::size_t index = 0; index < members.size(); ++index) {
    if (index > 0) {
      output.push_back(',');
    }
    append_quoted(output, members[index].key);
    output.push_back(':');
    write_value(members[index].value, output);
  }
  output.push_back('}');
}

void write_value(const Value& value, std::string& output) {
  switch (value.kind()) {
  case JsonKind::null:
    output.append("null", 4);
    break;
  case JsonKind::boolean:
    if (Builder::raw_boolean(value)) {
      output.append("true", 4);
    } else {
      output.append("false", 5);
    }
    break;
  case JsonKind::signed_integer:
    append_integer(output, Builder::raw_signed(value));
    break;
  case JsonKind::unsigned_integer:
    append_integer(output, Builder::raw_unsigned(value));
    break;
  case JsonKind::number:
    append_double(output, Builder::raw_number(value));
    break;
  case JsonKind::string:
    append_quoted(output, Builder::raw_string(value));
    break;
  case JsonKind::array:
    write_array(value.elements(), output);
    break;
  case JsonKind::object:
    write_object(value.members(), output);
    break;
  }
}

} // namespace

const Value* Value::find(const std::string_view key) const noexcept {
  const Object all = members();
  const auto found = std::ranges::lower_bound(all, key, {}, &Member::key);
  if (found == all.end() || found->key != key) {
    return nullptr;
  }
  return &found->value;
}

bool parse_scalar(const std::string_view text, Value& out) {
  if (text.empty() || is_whitespace(text.back())) {
    return false;
  }
  const char first = text.front();
  if (first != 't' && first != 'f' && first != '-' && !is_digit(first)) {
    return false;
  }
  // Only a literal or number can start this way. Neither uses the
  // container stacks, unescaping buffer or document arena.
  return Reader<true>{text, nullptr}.document(out);
}

std::expected<Document, Rejection> parse(const std::string_view text) {
  if (text.empty()) {
    return std::unexpected(Rejection{.fault = Fault::empty_input, .offset = 0});
  }
  Arena arena{first_chunk_for_owned(text.size())};
  // Copy input once into the arena so source spans and unescaped strings borrow it.
  const std::string_view owned =
      stored_text(arena, text.data(), text.data() + text.size());
  Value root{};
  Workspace workspace{arena};
  Reader<true> reader{owned, &workspace};
  if (!reader.document(root)) {
    return std::unexpected(reader.rejection());
  }
  return Document{root, std::move(arena)};
}

bool validate(const std::string_view text) noexcept {
  return !diagnose(text).has_value();
}

std::optional<Rejection> diagnose(const std::string_view text,
                                  const std::size_t depth) noexcept {
  Discard discarded{};
  Reader<false> reader{text, depth};
  if (reader.document(discarded)) {
    return std::nullopt;
  }
  return reader.rejection();
}

Validity check(const std::string_view text, const std::size_t depth) noexcept {
  const auto rejection = diagnose(text, depth);
  if (!rejection) {
    return Validity::valid;
  }
  return rejection->fault == Fault::too_deep ? Validity::too_deep : Validity::invalid;
}

std::size_t nesting(const Value& value) noexcept {
  std::size_t deepest = 0;
  switch (value.kind()) {
  case JsonKind::array:
    for (const auto& element : value.elements()) {
      deepest = std::max(deepest, nesting(element));
    }
    return deepest + 1;
  case JsonKind::object:
    for (const auto& member : value.members()) {
      deepest = std::max(deepest, nesting(member.value));
    }
    return deepest + 1;
  default:
    return 0;
  }
}

std::string_view reason(const Fault fault) noexcept {
  return fault_reasons[std::to_underlying(fault)];
}

JsonLocation locate(const std::string_view text, const std::size_t offset) noexcept {
  const auto before = text.substr(0, offset);
  const auto line_feed = before.rfind('\n');
  const auto line =
      line_feed == std::string_view::npos ? before : before.substr(line_feed + 1);
  return {
      .offset = offset,
      .line = 1U + static_cast<std::size_t>(std::ranges::count(before, '\n')),
      .column = 1U + static_cast<std::size_t>(std::ranges::count_if(
                         line, [](const char byte) { return !is_continuation(byte); })),
  };
}

namespace {

[[nodiscard]] json_parse_error describe(std::string description,
                                        const JsonLocation position,
                                        const JsonErrorKind kind) {
  description.append(" at line ");
  description.append(std::to_string(position.line));
  description.append(", column ");
  description.append(std::to_string(position.column));
  return {.description = std::move(description), .location = position, .kind = kind};
}

} // namespace

json_parse_error describe(const std::string_view text, const Rejection rejection) {
  return describe(std::string{reason(rejection.fault)}, locate(text, rejection.offset),
                  fault_kinds[std::to_underlying(rejection.fault)]);
}

const Member* Value::repeated_key() const noexcept {
  if ((meta_ & duplicate_bit) != 0) {
    return payload_.members + extent();
  }
  for (const auto& member : members()) {
    if (member.value.size() != 0) {
      if (const auto* repeated = member.value.repeated_key()) {
        return repeated;
      }
    }
  }
  for (const auto& element : elements()) {
    if (element.size() != 0) {
      if (const auto* repeated = element.repeated_key()) {
        return repeated;
      }
    }
  }
  return nullptr;
}

std::optional<json_parse_error> Value::duplicate_error() const {
  const auto* repeated = repeated_key();
  if (repeated == nullptr) {
    return std::nullopt;
  }
  const auto prefix = repeated->value.source();
  return describe("duplicate key " + quote(repeated->key),
                  locate(prefix, prefix.size()), JsonErrorKind::duplicate_key);
}

void write(const Value& value, std::string& output) { write_value(value, output); }

std::string write(const Value& value) {
  std::string output{};
  const JsonKind kind = value.kind();
  if (kind == JsonKind::array || kind == JsonKind::object) {
    output.reserve(value.source().size());
  } else if (kind == JsonKind::string) {
    output.reserve(Builder::raw_string(value).size() + 2U);
  }
  write_value(value, output);
  return output;
}

namespace {

[[nodiscard]] const char* find_first_escape(const char* cursor,
                                            const char* const end) noexcept {
  while (cursor != end) {
    if (std::cmp_greater_equal(end - cursor, word_size)) {
      const std::uint64_t mask = escape_mask(load_word(cursor));
      if (mask == 0U) {
        cursor += word_size;
        continue;
      }
      return cursor + first_marked_byte(mask);
    }
    if (needs_escape(*cursor)) {
      return cursor;
    }
    ++cursor;
  }
  return end;
}

[[nodiscard]] const char* find_first_non_plain(const char* cursor,
                                               const char* const end) noexcept {
  while (cursor != end) {
    if (std::cmp_greater_equal(end - cursor, word_size)) {
      const std::uint64_t mask = non_plain_mask(load_word(cursor));
      if (mask == 0U) {
        cursor += word_size;
        continue;
      }
      return cursor + first_marked_byte(mask);
    }
    const auto byte = static_cast<unsigned char>(*cursor);
    if (byte >= 0x80U || needs_escape(*cursor)) {
      return cursor;
    }
    ++cursor;
  }
  return end;
}

} // namespace

void append_quoted(std::string& output, const std::string_view text) {
  const auto* const begin = text.data();
  const auto* const end = begin + text.size();
  const auto* cursor = find_first_escape(begin, end);
  if (cursor == end) [[likely]] {
    append_plain_quoted(output, text);
    return;
  }
  output.reserve(output.size() + text.size() + 3U);
  output.push_back('"');
  const auto* run = begin;
  while (cursor != end) {
    output.append(run, cursor);
    append_escape(output, static_cast<unsigned char>(*cursor));
    run = cursor + 1;
    cursor = find_first_escape(run, end);
  }
  output.append(run, end);
  output.push_back('"');
}

bool append_quoted_utf8(std::string& output, const std::string_view text) {
  const auto* const begin = text.data();
  const auto* const end = begin + text.size();
  const auto* cursor = find_first_non_plain(begin, end);
  if (cursor == end) [[likely]] {
    append_plain_quoted(output, text);
    return true;
  }
  const auto size = output.size();
  output.push_back('"');
  const auto* run = begin;
  while (cursor != end) {
    const auto byte = static_cast<unsigned char>(*cursor);
    if (byte >= 0x80U) {
      const auto length = utf8_sequence_length({cursor, end});
      if (length == 0) {
        output.resize(size);
        return false;
      }
      cursor += length;
    } else {
      output.append(run, cursor);
      append_escape(output, byte);
      run = cursor + 1;
      cursor = run;
    }
    cursor = find_first_non_plain(cursor, end);
  }
  output.append(run, end);
  output.push_back('"');
  return true;
}

std::string quote(const std::string_view text) {
  std::string output{};
  output.reserve(text.size() + 2U);
  append_quoted(output, text);
  return output;
}

} // namespace schemacpp::detail::json

namespace schemacpp::detail {

// Single-allocation owner for JsonView: header + root Value + inline initial chunk.
struct alignas(std::max_align_t) json_document_header {
  std::atomic<std::size_t> refs{1};
  json::Chunks chunks{};
  json::Value root{};
};

void retain_json_document(json_document_header* const owner) noexcept {
  owner->refs.fetch_add(1U, std::memory_order_relaxed);
}

void release_json_document(json_document_header* const owner) noexcept {
  if (owner->refs.fetch_sub(1U, std::memory_order_acq_rel) == 1U) {
    owner->~json_document_header();
    ::operator delete(owner);
  }
}

namespace json {

namespace {

struct DestroyHeader {
  void operator()(json_document_header* const header) const noexcept {
    header->~json_document_header();
    ::operator delete(header);
  }
};

} // namespace

std::expected<std::pair<const Value*, json_document_header*>, Rejection>
parse_shared(const std::string_view text) {
  if (text.empty()) {
    return std::unexpected(Rejection{.fault = Fault::empty_input, .offset = 0});
  }
  const std::size_t first_cap = first_chunk_for_owned(text.size());
  const std::size_t next_cap = next_chunk_for_owned(text.size(), first_cap);
  void* const raw = ::operator new(sizeof(json_document_header) + first_cap);
  std::unique_ptr<json_document_header, DestroyHeader> header{
      ::new (raw) json_document_header{}};
  auto* const inline_base = static_cast<char*>(raw) + sizeof(json_document_header);
  Arena arena{next_cap, {inline_base, first_cap}};
  const std::string_view owned =
      stored_text(arena, text.data(), text.data() + text.size());
  Workspace workspace{arena};
  Reader<true> reader{owned, &workspace};
  if (!reader.document(header->root)) {
    return std::unexpected(reader.rejection());
  }
  header->chunks = std::move(arena).take_chunks();
  auto* const owned_header = header.release();
  return std::pair{&owned_header->root, owned_header};
}

} // namespace json

std::expected<json_node, json_parse_error>
json_input::parse(const std::string_view text) & {
  json::Arena arena{json::first_chunk_for_borrowed(text.size()), local_};
  json::Workspace workspace{arena};
  json::Reader<true> reader{text, &workspace};
  if (!reader.document(root_)) {
    return std::unexpected(json::describe(text, reader.rejection()));
  }
  chunks_ = std::move(arena).take_chunks();
  return json_node{&root_};
}

} // namespace schemacpp::detail
