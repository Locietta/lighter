module lighter.core;

import loia.core;
import loia.containers.seq;

namespace lighter {

usize RingBuffer::read(char *dest, usize len) noexcept {
    detail::check_assert(dest != nullptr || len == 0, "RingBuffer::read destination is null");

    const usize to_read = loia::min(len, size);
    if (to_read == 0) {
        return 0;
    }

    const usize first_chunk = loia::min(to_read, capacity - head);
    loia::mem_copy(dest, storage.data() + head, first_chunk);

    const usize remaining = to_read - first_chunk;
    if (remaining > 0) {
        loia::mem_copy(dest + first_chunk, storage.data(), remaining);
    }

    advance_read(to_read);
    return to_read;
}

loia::Pair<const char *, usize> RingBuffer::get_read_ptr() const noexcept {
    if (size == 0) {
        return {nullptr, 0};
    }

    // When the buffer is full, head == tail but size > 0. Using `>=` here
    // would yield contiguous = 0, causing read_chunk() to return an empty
    // span and the caller to spin forever. Use strict `>` so the full case
    // falls through to the else branch (capacity - head), which is correct.
    usize contiguous = 0;
    if (tail > head) {
        contiguous = tail - head;
    } else {
        contiguous = capacity - head;
    }

    detail::check_assert(contiguous > 0, "RingBuffer readable contiguous span must be positive");
    return {storage.data() + head, contiguous};
}

void RingBuffer::advance_read(usize len) noexcept {
    if (len > size) {
        len = size;
    }

    head = (head + len) % capacity;
    size -= len;

    // Rewind an empty buffer so the next write gets the whole capacity as
    // one contiguous span instead of the tail end of the storage.
    if (size == 0) {
        head = 0;
        tail = 0;
    }
}

loia::Pair<char *, usize> RingBuffer::get_write_ptr() noexcept {
    const usize writable = writable_bytes();
    usize contiguous = 0;
    if (writable == 0) {
        contiguous = 0;
    } else if (tail >= head) {
        contiguous = loia::min(writable, capacity - tail);
    } else {
        contiguous = head - tail;
    }

    return {storage.data() + tail, contiguous};
}

void RingBuffer::advance_write(usize len) noexcept {
    const usize writable = writable_bytes();
    if (len > writable) {
        len = writable;
    }

    tail = (tail + len) % capacity;
    size += len;
}

} // namespace lighter
