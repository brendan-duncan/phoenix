#pragma once

#include "../util/parallel.h"

#include <cstddef>

namespace phx {

/// Runs \a work(i) for every i below \a count on Phoenix's kept threads, and
/// returns when all are done. Never on threads of its own: in a browser those
/// come from a few the page made, and waiting for one more than there are
/// would wait forever.
template <typename Work>
void parallelFor(size_t count, Work work)
{
    fla::parallelFor(count, 1, [&work](size_t from, size_t to) {
        for (size_t i = from; i < to; ++i)
            work(i);
    });
}

} // namespace phx
