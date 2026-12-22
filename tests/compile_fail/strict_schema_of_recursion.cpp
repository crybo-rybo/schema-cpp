// EXPECT: Tree has no strict schema: Tree::children[]: Tree contains itself, and a
// strict schema cannot be recursive; use a flat std::vector whose items each name their
// parent
#include <schemacpp/codec.hpp>
#include <string_view>
#include <vector>

// Claude rejects a recursive schema, and the generator must stop at this message
// instead of writing the tree inside itself without end.
struct Tree {
  int value{};
  std::vector<Tree> children;
};

constexpr std::string_view schema =
    schemacpp::schema_v<Tree, schemacpp::SchemaMode::strict>;
