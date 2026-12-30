// expected-error: constraints not satisfied|template constraint failure
#include <uarch/core/layout/soa_columns.hpp>
struct Record {
  const int value;
};
uarch::layout::SoaColumns<Record, 4> columns;
