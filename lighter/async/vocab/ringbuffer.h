#pragma once

#include <memory>
#include <utility>

#include <lighter/types.hpp>
#include <lighter/utils/panic.h>

namespace lighter {

struct RingBuffer {
    explicit RingBuffer(usize cap = 64 * 1024) : storage(std::make_unique_for_overwrite<char[]>(cap)), capacity(cap) {
        LIGHTER_ASSERT(cap > 0);
    }

    usize readable_bytes() const { return size; }

    usize writable_bytes() const { return capacity - size; }

    usize read(char *dest, usize len);

    std::pair<const char *, usize> get_read_ptr() const;
    void advance_read(usize len);

    std::pair<char *, usize> get_write_ptr();
    void advance_write(usize len);

private:
    std::unique_ptr<char[]> storage;
    usize capacity;
    usize head = 0;
    usize tail = 0;
    usize size = 0;
};

} // namespace lighter
