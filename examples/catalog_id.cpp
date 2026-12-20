// A domain ID with a private constructor and a checked string representation.
#include <iostream>
#include <optional>
#include <scrydantic/scrydantic.hpp>
#include <string>
#include <utility>

class ProductId {
public:
  [[nodiscard]] static std::optional<ProductId> parse(std::string text) {
    if (!text.starts_with("sku-") || text.size() == 4) {
      return std::nullopt;
    }
    return ProductId{std::move(text)};
  }

  [[nodiscard]] const std::string& text() const { return text_; }

private:
  explicit ProductId(std::string text) : text_{std::move(text)} {}
  std::string text_;
};

struct[[= scrydantic::transparent]] ProductCode {
  [[= scrydantic::length{.min = 5, .max = 16}]] std::string text;
};

// Put the specialization in a header included by every user of this model.
template <> struct scrydantic::adapter<ProductId> {
  using wire_type = ProductCode;

  static scrydantic::Result<ProductId> from_wire(ProductCode code) {
    auto id = ProductId::parse(std::move(code.text));
    if (!id) {
      return scrydantic::fail("must start with sku-");
    }
    return std::move(*id);
  }

  static scrydantic::Result<ProductCode> to_wire(const ProductId& id) {
    if (id.text().empty()) {
      return scrydantic::fail("must identify a product", "empty product ID");
    }
    return ProductCode{id.text()};
  }
};

struct Cart {
  std::optional<ProductId> featured{};
};

int main() {
  static_assert(scrydantic::schema_v<ProductId> == scrydantic::schema_v<ProductCode>);
  const auto cart = scrydantic::decode<Cart>(R"({"featured":"sku-42"})");
  if (!cart || !cart->featured || cart->featured->text() != "sku-42") {
    return 1;
  }
  const auto json = scrydantic::encode_checked(*cart);
  if (!json || json->text != R"({"featured":"sku-42"})") {
    return 1;
  }
  const auto bad = scrydantic::decode<Cart>(R"({"featured":"item-42"})");
  if (bad || bad.error().model_message != "$.featured must start with sku-") {
    return 1;
  }
  std::cout << json->text << '\n' << bad.error().model_message << '\n';
}
