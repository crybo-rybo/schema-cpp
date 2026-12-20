// EXPECT: schemacpp::apply_patch checks a copy of the model before committing it
#include <memory>
#include <schemacpp/codec.hpp>
#include <utility>

class Handle {
public:
  explicit Handle(const int id) : id_{std::make_unique<int>(id)} {}
  [[nodiscard]] int id() const { return *id_; }

private:
  std::unique_ptr<int> id_;
};

template <> struct schemacpp::adapter<Handle> {
  using wire_type = int;
  static schemacpp::Result<Handle> from_wire(const int wire) { return Handle{wire}; }
  static schemacpp::Result<int> to_wire(const Handle& value) { return value.id(); }
};

struct Doc {
  Handle handle{1};
  int count{};
};

auto applied = [] {
  Doc doc{};
  schemacpp::patch_t<Doc> changes{};
  changes.count = 2;
  return schemacpp::apply_patch(doc, std::move(changes));
}();
