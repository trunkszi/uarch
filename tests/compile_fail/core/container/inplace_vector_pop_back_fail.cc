// expected-error: use try_pop_back or unchecked_pop_back
#include <uarch/core/container/inplace_vector.hpp>
void rejected() {
  uarch::container::freestanding::inplace_vector<int, 4> value;
  value.pop_back();
}
