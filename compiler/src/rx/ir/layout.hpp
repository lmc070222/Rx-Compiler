#pragma once
#include <cstdint>
#include "rx/sema/model.hpp"
#include "rx/sema/types.hpp"
namespace rx::ir {
struct Layout {
    int64_t size = 0;
    int align = 1;
};
Layout layoutOf(const sema::SemaType* t, const sema::SemanticModel& model);

int64_t fieldOffset(const sema::Symbol& symbol, int index,
                    const sema::SemanticModel& model);

} // namespace rx::ir
