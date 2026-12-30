// expected-error: constraints not satisfied|template constraint failure
#include <uarch/core/layout/soa_columns.hpp>
struct Member {
  Member() = delete;
  int value;
};
struct Record {
  Member value;
};
uarch::layout::SoaColumns<Record, 4> columns;
