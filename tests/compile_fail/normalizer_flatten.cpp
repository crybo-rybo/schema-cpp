// EXPECT: place scrydantic::normalize on the flattened class or its fields
#include <scrydantic/codec.hpp>

struct Fields {
  int count;
};
void reset(Fields&);
struct Model {
  [[ = scrydantic::flatten, = scrydantic::normalize<&reset> ]] Fields fields;
};

auto schema = scrydantic::schema_v<Model>;
