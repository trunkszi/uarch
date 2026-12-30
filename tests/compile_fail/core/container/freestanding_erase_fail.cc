// expected-error: erase
#include <uarch/core/container/inplace_vector.hpp>
void rejected() {
  uarch::container::freestanding::inplace_vector<int, 4> values;
  values.erase(values.begin());
}
