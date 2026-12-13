module lighter.async;

import :native;
import lighter.internal.uv;
import loia.core;
import loia.text;
import loia.containers.seq;

namespace lighter {

namespace {

Error ensure_reading(Stream::Self *self, Stream::Self::ReadMode mode, uv_alloc_cb alloc_cb, uv_read_cb read_cb) {
    if (self == nullptr) {
        return Error::k_invalid_argument;
    }

    // Closed by a cancelled write (see StreamWriteAwait::on_cancel).
    if (uv::is_closing(self->stream)) {
        return Error::k_bad_file_descriptor;
    }

    if (self->active_read_mode == mode) {
        return {};
    }

    if (self->active_read_mode != Stream::Self::ReadMode::NONE) {
        uv::read_stop(self->stream);
        self->active_read_mode = Stream::Self::ReadMode::NONE;
    }

    if (auto err = uv::read_start(self->stream, alloc_cb, read_cb)) {
        return err;
    }

    self->active_read_mode = mode;
    return {};
}

/// Latches a terminal read status even when no reader is waiting, so a reset
/// that arrives between reads is not later mistaken for EOF. UV_ENOBUFS only
/// means on_alloc paused reading (full buffer, or no direct reader) and is
/// not a stream error.
void latch_read_error(Stream::Self &self, isize nread) noexcept {
    if (nread < 0 && nread != UV_ENOBUFS && !self.read_error) {
        self.read_error = uv::status_to_error(nread);
    }
}

struct StreamReadAwait : detail::AwaitOp<StreamReadAwait> {
    using await_base = detail::AwaitOp<StreamReadAwait>;
    // Stream self used to register reader waiter and store Error status.
    Stream::Self *self;

    explicit StreamReadAwait(Stream::Self *self) : self(self) {}

    static void on_cancel(IoOp *op) {
        await_base::complete_cancel(op, [](auto &aw) {
            if (aw.self) {
                if (aw.self->active_read_mode != Stream::Self::ReadMode::NONE) {
                    uv::read_stop(aw.self->stream);
                    aw.self->active_read_mode = Stream::Self::ReadMode::NONE;
                }
                aw.self->reader.disarm();
            }
        });
    }

    static void on_alloc(uv_handle_t *handle, usize, uv_buf_t *buf) {
        auto s = static_cast<Stream::Self *>(handle->data);
        detail::check_assert(s != nullptr, "s != nullptr");

        auto [dst, writable] = s->buffer.get_write_ptr();
        if (writable == 0) {
            // Do not call uv_read_stop() here: libuv clears read_cb before
            // invoking it with UV_ENOBUFS when alloc_cb returns an empty buffer.
            buf->base = nullptr;
            buf->len = 0;
            return;
        }
        buf->base = dst;
        buf->len = static_cast<decltype(buf->len)>(writable);
    }

    // When nread=0, it means no data was read but the Stream is still alive (e.g., EAGAIN).
    static void on_read(uv_stream_t *stream, isize nread, const uv_buf_t *) {
        auto s = static_cast<Stream::Self *>(stream->data);
        detail::check_assert(s != nullptr, "s != nullptr");
        if (nread == UV_ENOBUFS) {
            uv::read_stop(*stream);
            s->active_read_mode = Stream::Self::ReadMode::NONE;
            if (s->reader.has_waiter() && s->buffer.readable_bytes() > 0) {
                auto *reader = s->reader.waiter;
                s->reader.disarm();
                s->error_code = {};
                reader->complete();
            }
            return;
        }
        if (auto err = uv::status_to_error(nread)) {
            uv::read_stop(*stream);
            s->active_read_mode = Stream::Self::ReadMode::NONE;
            latch_read_error(*s, nread);
            // A UV_ECANCELED here is never our own cancel (that disarms the
            // reader synchronously), so it is reported as an Error.
            if (s->reader.has_waiter()) {
                auto *reader = s->reader.waiter;
                s->reader.disarm();
                s->error_code = err;
                reader->complete();
            }
            return;
        }
        if (nread == 0) {
            return;
        }

        s->buffer.advance_write(static_cast<usize>(nread));

        if (s->reader.has_waiter()) {
            auto *reader = s->reader.waiter;
            s->reader.disarm();
            s->error_code = {};
            reader->complete();
        }
    }

    inline bool await_ready() const noexcept { return false; }

    template <typename Promise>
    CoroutineHandle<> await_suspend(CoroutineHandle<Promise> waiting, SourceLocation loc = SourceLocation::current()) noexcept {
        if (!self) {
            return waiting;
        }

        // Buffered reads intentionally leave libuv reading across await boundaries so later
        // read_chunk()/read() calls can wait for more bytes without tearing the watcher down.
        // If we are already in buffered mode, there is nothing to restart. If another read style
        // was active, switch callbacks by stopping that watcher first.
        if (auto err = ensure_reading(self, Stream::Self::ReadMode::BUFFERED, on_alloc, on_read)) {
            self->error_code = err;
            return waiting;
        }
        self->reader.arm(*this);
        return this->attach(waiting.promise(), loc);
    }

    inline Error await_resume() noexcept { return self->error_code; }
};

struct StreamReadSomeAwait : detail::AwaitOp<StreamReadSomeAwait> {
    using await_base = detail::AwaitOp<StreamReadSomeAwait>;
    using promise_t = Task<usize, Error>::promise_type;

    // Stream self that owns the active read waiter.
    Stream::Self *self;
    // Destination buffer provided by the caller.
    loia::Span<char> dst;
    // Final read result observed by await_resume().
    Result<usize> out = outcome_error(Error());

    StreamReadSomeAwait(Stream::Self *self, loia::Span<char> buffer) : self(self), dst(buffer) {}

    static void on_cancel(IoOp *op) {
        await_base::complete_cancel(op, [](auto &aw) {
            if (aw.self) {
                if (aw.self->active_read_mode != Stream::Self::ReadMode::NONE) {
                    uv::read_stop(aw.self->stream);
                    aw.self->active_read_mode = Stream::Self::ReadMode::NONE;
                }
                aw.self->reader.disarm();
            }
        });
    }

    static void on_alloc(uv_handle_t *handle, usize, uv_buf_t *buf) {
        auto s = static_cast<Stream::Self *>(handle->data);
        detail::check_assert(s != nullptr, "s != nullptr");

        // stop() calls uv_read_stop then disarm(), but libuv may still invoke
        // a queued on_alloc callback after the stop. Tolerate waiter == nullptr
        // by returning a zero-length buffer so the subsequent on_read sees EOF
        // or nread==0 and exits harmlessly.
        auto *aw = static_cast<StreamReadSomeAwait *>(s->reader.waiter);
        if (!aw || aw->dst.empty()) {
            buf->base = nullptr;
            buf->len = 0;
            return;
        }

        // Clamp rather than wrap: a destination over 4 GiB just reads short.
        buf->base = aw->dst.data();
        buf->len = static_cast<u32>(loia::min<usize>(aw->dst.size(), ~u32{0}));
    }

    // When nread=0, it means no data was read but the Stream is still alive (e.g., EAGAIN).
    static void on_read(uv_stream_t *stream, isize nread, const uv_buf_t *) {
        auto s = static_cast<Stream::Self *>(stream->data);
        detail::check_assert(s != nullptr, "s != nullptr");

        latch_read_error(*s, nread);

        // stop() may have already disarmed the waiter. If a queued on_read
        // fires after stop(), there is nothing left to complete - just bail out.
        auto *aw = static_cast<StreamReadSomeAwait *>(s->reader.waiter);
        if (!aw) {
            if (nread == UV_ENOBUFS && s->active_read_mode != Stream::Self::ReadMode::NONE) {
                uv::read_stop(*stream);
                s->active_read_mode = Stream::Self::ReadMode::NONE;
            }
            return;
        }

        if (nread == UV_EOF) {
            aw->out = usize{0};
        } else if (auto err = uv::status_to_error(nread)) {
            // Includes UV_ECANCELED, which our own cancel never produces.
            aw->out = outcome_error(err);
        } else if (nread > 0) {
            aw->out = static_cast<usize>(nread);
        } else {
            // nread=0 with no Error means no data was read, but the Stream is still alive (e.g.,
            // EAGAIN).
            return;
        }

        uv::read_stop(*stream);
        s->active_read_mode = Stream::Self::ReadMode::NONE;
        s->reader.disarm();
        aw->complete();
    }

    inline bool await_ready() const noexcept { return false; }

    template <typename Promise>
    CoroutineHandle<> await_suspend(CoroutineHandle<Promise> waiting, SourceLocation loc = SourceLocation::current()) noexcept {
        if (!self) {
            return waiting;
        }

        self->reader.arm(*this);
        if (auto err = ensure_reading(self, Stream::Self::ReadMode::DIRECT, on_alloc, on_read)) {
            out = outcome_error(err);
            self->reader.disarm();
            return waiting;
        }

        return this->attach(waiting.promise(), loc);
    }

    Result<usize> await_resume() noexcept {
        if (self) {
            self->reader.disarm();
        }
        return loia::move(out);
    }
};

struct StreamWriteAwait : detail::AwaitOp<StreamWriteAwait> {
    using promise_t = Task<void, Error>::promise_type;

    // Stream self that owns the active write waiter.
    Stream::Self *self;
    // Owns outbound bytes until libuv invokes on_write().
    loia::Vec<char> storage;
    // libuv write request; req.data points back to this Awaiter.
    uv_write_t req{};
    // Completion status returned from await_resume().
    Error error_code;

    StreamWriteAwait(Stream::Self *self, loia::Span<const char> data) : self(self), storage(data.begin(), data.end()) {}

    // uv_write_t is not cancellable via uv_cancel(), and on_write() owns the
    // completion because `storage` and `req` must outlive the request. If the
    // kernel already took every byte, on_write() follows on the next loop
    // iteration. Otherwise the write can wait forever on a peer that stops
    // reading, so close the stream: libuv then retires the request (normally
    // with UV_ECANCELED) and on_write() completes this already-CANCELLED op.
    //
    // The stream is closed for good afterwards: some of the data may have
    // been sent, a pending read completes with k_operation_aborted, and later
    // reads and writes fail with k_bad_file_descriptor. The Stream object
    // must still be destroyed as usual.
    static void on_cancel(IoOp *op) {
        auto *aw = static_cast<StreamWriteAwait *>(op);
        auto *self = aw->self;
        if (!self || uv::stream_write_queue_size(self->stream) == 0) {
            return;
        }

        self->close_early();
        // Closing never fires the read callback; abort the reader after the
        // close so a read it starts right away fails instead of hanging.
        self->abort_reader(Error::k_operation_aborted);
    }

    static void on_write(uv_write_t *req, i32 status) {
        auto *aw = static_cast<StreamWriteAwait *>(req->data);
        detail::check_assert(aw != nullptr, "aw != nullptr");
        detail::check_assert(aw->self != nullptr, "aw->self != nullptr");

        // UV_ECANCELED from a handle closed under the write is an Error. A
        // cancelled write already is CANCELLED: AsyncNode::cancel() marks the
        // op before invoking on_cancel.
        if (auto err = uv::status_to_error(status)) {
            aw->error_code = err;
        }

        if (aw->self->writer.has_waiter()) {
            auto *w = aw->self->writer.waiter;
            aw->self->writer.disarm();
            w->complete();
        }
    }

    inline bool await_ready() const noexcept { return false; }

    CoroutineHandle<> await_suspend(CoroutineHandle<promise_t> waiting, SourceLocation loc = SourceLocation::current()) noexcept {
        if (!self) {
            return waiting;
        }

        // Closed by a cancelled write (see on_cancel).
        if (uv::is_closing(self->stream)) {
            error_code = Error::k_bad_file_descriptor;
            return waiting;
        }

        self->writer.arm(*this);
        req.data = this;

        uv_buf_t buf = uv::buf_init(storage.empty() ? nullptr : storage.data(), static_cast<u32>(storage.size()));
        if (auto err = uv::write(req, self->stream, loia::Span<const uv_buf_t>{&buf, 1}, on_write)) {
            error_code = err;
            self->writer.disarm();
            return waiting;
        }

        return this->attach(waiting.promise(), loc);
    }

    inline Error await_resume() noexcept {
        if (self) {
            self->writer.disarm();
        }
        return this->error_code;
    }
};

} // namespace

Stream::Stream() noexcept = default;

Stream::Stream(Stream &&other) noexcept = default;

Stream &Stream::operator=(Stream &&other) noexcept = default;

Stream::~Stream() = default;

Stream::Self *Stream::operator->() noexcept { return self.get(); }

void *Stream::handle() noexcept { return self ? &self->stream : nullptr; }

const void *Stream::handle() const noexcept { return self ? &self->stream : nullptr; }

Task<loia::String, Error> Stream::read() {
    if (!self) {
        co_await fail(Error::k_invalid_argument);
    }

    if (self->buffer.readable_bytes() == 0) {
        if (self->read_error) {
            co_await fail(self->read_error);
        }
        // Single reader: a second waiter would replace the first, which
        // then never resumes.
        if (self->reader.has_waiter()) {
            co_await fail(Error::k_connection_already_in_progress);
        }
        if (auto err = co_await StreamReadAwait{self.get()}) {
            co_await fail(err);
        }
    }

    loia::String out;
    out.resize(self->buffer.readable_bytes());
    self->buffer.read(out.data(), out.size());
    co_return out;
}

Task<usize, Error> Stream::read_some(loia::Span<char> dst) {
    if (!self) {
        co_await fail(Error::k_invalid_argument);
    }

    if (dst.empty()) {
        co_return usize{0};
    }

    if (self->buffer.readable_bytes() != 0) {
        const auto available = self->buffer.readable_bytes();
        const auto to_read = loia::min(dst.size(), available);
        self->buffer.read(dst.data(), to_read);
        co_return to_read;
    }

    if (self->read_error == Error::k_end_of_file) {
        co_return usize{0};
    }
    if (self->read_error) {
        co_await fail(self->read_error);
    }

    if (self->reader.has_waiter()) {
        co_await fail(Error::k_connection_already_in_progress);
    }

    co_return co_await StreamReadSomeAwait{self.get(), dst};
}

Task<Stream::Chunk, Error> Stream::read_chunk() {
    Chunk out{};
    if (!self) {
        co_await fail(Error::k_invalid_argument);
    }

    if (self->buffer.readable_bytes() == 0) {
        if (self->read_error) {
            co_await fail(self->read_error);
        }
        if (self->reader.has_waiter()) {
            co_await fail(Error::k_connection_already_in_progress);
        }
        if (auto err = co_await StreamReadAwait{self.get()}) {
            co_await fail(err);
        }
    }

    auto [ptr, len] = self->buffer.get_read_ptr();
    out = loia::Span<const char>(ptr, len);
    co_return out;
}

void Stream::consume(usize n) {
    if (!self) {
        return;
    }

    self->buffer.advance_read(n);
}

void Stream::Self::abort_reader(Error err) noexcept {
    // Capture the mode before resetting - we need it to pick the right
    // Error-delivery path for the pending Awaiter below.
    auto mode = active_read_mode;

    if (mode != ReadMode::NONE) {
        uv::read_stop(stream);
        active_read_mode = ReadMode::NONE;
    }

    if (reader.has_waiter()) {
        auto *waiter = reader.waiter;
        reader.disarm();

        // For buffered reads (StreamReadAwait), await_resume() returns
        // error_code, so setting it here is sufficient.
        error_code = err;

        // For direct reads (StreamReadSomeAwait), await_resume() returns
        // aw->out instead of error_code. Propagate the Error there too so the
        // caller observes it rather than a default Error.
        if (mode == ReadMode::DIRECT) {
            static_cast<StreamReadSomeAwait *>(waiter)->out = outcome_error(err);
        }

        waiter->complete();
    }
}

void Stream::stop() {
    // Runtime guard: match all other public methods. assert alone compiles
    // out in NDEBUG builds, leaving UB on default-constructed/moved-from streams.
    if (!self || !self->initialized()) {
        return;
    }

    self->abort_reader(Error::k_operation_aborted);
}

Task<void, Error> Stream::write(loia::Span<const char> data) {
    if (!self || !self->initialized() || data.empty()) {
        co_await fail(Error::k_invalid_argument);
    }

    if (self->writer.has_waiter()) {
        co_await fail(Error::k_invalid_argument);
    }

    // uv_buf_t lengths are 32-bit on Windows; reject instead of truncating,
    // the same way try_write() does.
    if (data.size() > static_cast<usize>(~u32{0})) {
        co_await fail(Error::k_value_too_large_for_defined_data_type);
    }

    if (auto err = co_await StreamWriteAwait{self.get(), data}) {
        co_await fail(loia::move(err));
    }
}

Result<usize> Stream::try_write(loia::Span<const char> data) {
    if (!self || !self->initialized()) {
        return outcome_error(Error::k_invalid_argument);
    }

    if (data.empty()) {
        return usize{0};
    }

    if (data.size() > static_cast<usize>(~u32{0})) {
        return outcome_error(Error::k_value_too_large_for_defined_data_type);
    }

    if (uv::is_closing(self->stream)) {
        return outcome_error(Error::k_bad_file_descriptor);
    }

    uv_buf_t buf = uv::buf_init(const_cast<char *>(data.data()), static_cast<u32>(data.size()));
    auto res = uv::try_write(self->stream, loia::Span<const uv_buf_t>{&buf, 1});
    if (!res) {
        return outcome_error(res.error());
    }

    return *res;
}

bool Stream::readable() const noexcept {
    if (!self || !self->initialized()) {
        return false;
    }

    return uv::is_readable(self->stream);
}

bool Stream::writable() const noexcept {
    if (!self || !self->initialized()) {
        return false;
    }

    return uv::is_writable(self->stream);
}

Error Stream::set_blocking(bool enabled) {
    if (!self || !self->initialized()) {
        return Error::k_invalid_argument;
    }

    if (auto err = uv::stream_set_blocking(self->stream, enabled)) {
        return err;
    }

    return {};
}

Stream::Stream(UniqueHandle<Self> self) noexcept : self(loia::move(self)) {}

} // namespace lighter
