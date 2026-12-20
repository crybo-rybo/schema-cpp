// EXPECT: scrydantic::apply_patch checks a copy of the model before committing it
#include <memory>
#include <scrydantic/codec.hpp>
#include <utility>

class Handle {
public:
  explicit Handle(const int id) : id_{std::make_unique<int>(id)} {}
  [[nodiscard]] int id() const { return *id_; }

private:
  std::unique_ptr<int> id_;
};

template <> struct scrydantic::adapter<Handle> {
  using wire_type = int;
  static scrydantic::Result<Handle> from_wire(const int wire) { return Handle{wire}; }
  static scrydantic::Result<int> to_wire(const Handle& value) { return value.id(); }
};

struct Doc {
  Handle handle{1};
  int count{};
};

auto applied = [] {
  Doc doc{};
  scrydantic::patch_t<Doc> changes{};
  changes.count = 2;
  return scrydantic::apply_patch(doc, std::move(changes));
}();
