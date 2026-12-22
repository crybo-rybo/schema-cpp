#pragma once

#include <bit>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <meta>
#include <optional>
#include <random>
#include <schemacpp/codec.hpp>
#include <schemacpp/json.hpp>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

template <typename Type>
concept raw_json =
    std::same_as<Type, schemacpp::Json> || std::same_as<Type, schemacpp::JsonObject> ||
    std::same_as<Type, schemacpp::JsonArray>;

template <typename Type>
concept tuple_like = requires { std::tuple_size<Type>::value; };
template <typename Type>
concept growing = !std::same_as<Type, std::string> &&
                  requires(Type value, typename Type::value_type element) {
                    value.insert(value.end(), element);
                  };

// Makes a value of any type that a model uses. Reflection fills in a class member by
// member, so a member added to a model is covered without a change here.
class Generator {
public:
  explicit Generator(const std::uint64_t seed) : engine_{seed} {}

  // Not a standard distribution, whose results are the library's own to choose.
  [[nodiscard]] std::size_t below(const std::size_t count) { return engine_() % count; }

  template <typename Value>
  [[nodiscard]] Value pick(const std::initializer_list<Value> values) {
    return values.begin()[below(values.size())];
  }

  template <std::integral Type> [[nodiscard]] Type make() {
    using limits = std::numeric_limits<Type>;
    const auto any = static_cast<Type>(engine_());
    return pick({any, any, Type{0}, Type{1}, limits::min(), limits::max()});
  }

  template <std::floating_point Type> [[nodiscard]] Type make() {
    using limits = std::numeric_limits<Type>;
    using Bits = std::conditional_t<sizeof(Type) == 4, std::uint32_t, std::uint64_t>;
    const auto any = std::bit_cast<Type>(static_cast<Bits>(engine_()));
    return pick({std::isfinite(any) ? any : Type{0}, static_cast<Type>(make<int>()) / 8,
                 -Type{0}, static_cast<Type>(0.1), Type{0x1p53F}, Type{0x1p64F},
                 limits::max(), limits::lowest(), limits::min(), limits::denorm_min()});
  }

  template <typename Type>
    requires std::is_enum_v<Type>
  [[nodiscard]] Type make() {
    if constexpr (std::same_as<Type, std::byte>) {
      return static_cast<Type>(engine_());
    } else {
      constexpr auto names = schemacpp::enumerators_v<Type>;
      return schemacpp::enumerator_named<Type>(names[below(names.size())]).value();
    }
  }

  template <std::same_as<std::string> Type> [[nodiscard]] Type make() {
    using namespace std::string_view_literals;
    Type text{};
    for (auto count = below(4); count > 0; --count) {
      text += pick({"a"sv, "Zz 9"sv, "\""sv, "\\"sv, "/"sv, "\n"sv, "\0"sv, "\x1F"sv,
                    "\x7F"sv, "}"sv, "~1"sv, "\u00E9"sv, "\u2028"sv, "\U0001F600"sv});
    }
    return text;
  }

  template <raw_json Type> [[nodiscard]] Type make() {
    using namespace std::string_view_literals;
    const auto object =
        pick({"{}"sv, R"({ "z":1.50, "a":{"\u0061":[]} })"sv, R"({"a":1,"a":2})"sv});
    const auto array = pick({"[]"sv, "[ 1 ,\t[ ], -0, true]"sv});
    const auto scalar = pick(
        {"null"sv, "123456789012345678901234"sv, "1e-7"sv, R"("\ud83d\ude00\/")"sv});
    if constexpr (std::same_as<Type, schemacpp::JsonObject>) {
      return {std::string{object}};
    } else if constexpr (std::same_as<Type, schemacpp::JsonArray>) {
      return {std::string{array}};
    } else {
      return {std::string{pick({object, array, scalar})}};
    }
  }

  template <typename Type>
    requires requires(Type value) { value.has_value(); }
  [[nodiscard]] Type make() {
    if (below(3) == 0 || depth_ == max_depth) {
      return std::nullopt;
    }
    return make<typename Type::value_type>();
  }

  template <typename Type>
    requires requires(Type value) { value.valueless_after_move(); }
  [[nodiscard]] Type make() {
    return Type{make<typename Type::value_type>()};
  }

  template <growing Type> [[nodiscard]] Type make() {
    Type values{};
    for (auto count = depth_ == max_depth ? 0 : below(4); count > 0; --count) {
      values.insert(values.end(), make<typename Type::value_type>());
    }
    return values;
  }

  template <tuple_like Type> [[nodiscard]] Type make() {
    return [&]<std::size_t... Index>(std::index_sequence<Index...>) {
      return Type{make<std::remove_const_t<std::tuple_element_t<Index, Type>>>()...};
    }(std::make_index_sequence<std::tuple_size_v<Type>>{});
  }

  template <typename Type>
    requires requires(Type value) { value.valueless_by_exception(); }
  [[nodiscard]] Type make() {
    auto chosen = below(std::variant_size_v<Type>);
    template for (constexpr auto alternative :
                  std::define_static_array(std::meta::template_arguments_of(^^Type))) {
      if (chosen-- == 0) {
        return make<typename[:alternative:]>();
      }
    }
    std::unreachable();
  }

  // An aggregate, or one with nothing to fill in, such as a literal.
  template <typename Type> [[nodiscard]] Type make() {
    Type value{};
    ++depth_;
    template for (constexpr auto member :
                  std::define_static_array(std::meta::nonstatic_data_members_of(
                      ^^Type, std::meta::access_context::current()))) {
      value.[:member:] = make<typename[:std::meta::type_of(member):]>();
    }
    --depth_;
    return value;
  }

private:
  // Objects this deep hold empty containers, which ends a recursive model.
  static constexpr int max_depth = 4;

  std::mt19937_64 engine_;
  int depth_{};
};
