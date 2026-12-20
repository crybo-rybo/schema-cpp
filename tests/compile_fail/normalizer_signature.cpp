// EXPECT: a normalizer here takes int& and returns void or scrydantic::Status
#include <scrydantic/codec.hpp>

void copy(int);
struct Model {
  [[= scrydantic::normalize<&copy>]] int count;
};

auto value = scrydantic::decode<Model>("{}");
