// expected-error: inplace_vector
#include <uarch/core/container/inplace_vector.hpp>
void rejected() {
  uarch::container::freestanding::inplace_vector<int, 4> values;
  uarch::container::inplace_vector<int, 4>& rejected = values;
  (void)rejected;
}
