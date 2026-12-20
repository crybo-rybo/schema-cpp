// EXPECT: has more than one scrydantic::normalize annotation
#include <scrydantic/codec.hpp>

void clamp(int&);
void increment(int&);
struct Model {
  [[ = scrydantic::normalize<&clamp>, = scrydantic::normalize<&increment> ]] int count;
};

auto schema = scrydantic::schema_v<Model>;
