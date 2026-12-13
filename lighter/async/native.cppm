module lighter.async:native;

import :task;
import :sync;
import :time;
import :io;
import lighter.internal.uv;
import loia.core;
import loia.containers.seq;
import loia.sys;

namespace lighter {

struct StreamHandle {
    union {
        uv_handle_t handle;
        uv_stream_t stream;
        uv_pipe_t pipe;
        uv_tcp_t tcp;
    };
};

struct Stream::Self : uv::handle<Stream::Self, uv_stream_t>, StreamHandle {
    enum class ReadMode { NONE, BUFFERED, DIRECT };

    detail::SingleWaiter reader;
    detail::SingleWaiter writer;
    RingBuffer buffer{};
    /// Result of the current buffered read await.
    Error error_code{};
    /// First terminal read status (EOF or an error), latched even when no
    /// reader was waiting so later reads report it instead of restarting.
    Error read_error{};
    ReadMode active_read_mode = ReadMode::NONE;

    /// Stops reading and completes a pending read with `err`.
    void abort_reader(Error err) noexcept;

    /// Called by destroy(): aborts a pending read. A pending write is retired
    /// by libuv with UV_ECANCELED when the handle closes.
    inline void abort_waiters() noexcept { abort_reader(Error::k_operation_aborted); }
};

// Explicit specializations keep xclang from instantiating an incomplete
// nested Self when it imports this implementation partition.
template <typename Stream>
struct AcceptorState : uv::handle<typename Acceptor<Stream>::Self, uv_stream_t>, StreamHandle, detail::QueuedDelivery<Result<Stream>> {
    i32 pipe_ipc = 0;

    /// Called by destroy(): completes a pending accept().
    inline void abort_waiters() noexcept {
        if (this->has_waiter()) {
            this->try_deliver(Result<Stream>(outcome_error(Error::k_operation_aborted)));
        }
    }
};

template <>
struct Acceptor<Pipe>::Self : AcceptorState<Pipe> {};

template <>
struct Acceptor<Tcp>::Self : AcceptorState<Tcp> {};

namespace detail {

/// Loop-affine delivery queue for events produced by a native worker thread.
/// Producers post push() through Relay; consumers await next() on the loop.
template <typename T>
struct NativeEventQueue {
    loia::Mutex<> mutex;
    loia::Ring<T> pending;
    Event ready;
    bool reading = false;

    inline void push(T event) {
        {
            auto lock = mutex.lock();
            pending.push_back(loia::move(event));
        }
        // set() may resume a consumer synchronously.
        ready.set();
    }

    inline bool empty() {
        auto lock = mutex.lock();
        return pending.empty();
    }

    inline T take() {
        auto lock = mutex.lock();
        auto event = loia::move(pending.front());
        pending.pop_front();
        if (pending.empty()) {
            ready.reset();
        }
        return event;
    }

    inline Task<T, Error> next(Relay &relay, bool keep_loop_alive) {
        if (empty()) {
            if (reading) {
                co_await fail(Error::k_connection_already_in_progress);
            }

            reading = true;
            if (keep_loop_alive) {
                relay.hold();
            }

            while (empty()) {
                auto woken = co_await ready.wait().catch_cancel();
                if (woken.is_cancelled()) {
                    if (keep_loop_alive) {
                        relay.release();
                    }
                    reading = false;
                    co_await cancel();
                }
            }

            if (keep_loop_alive) {
                relay.release();
            }
            reading = false;
        }

        co_return take();
    }
};

} // namespace detail

} // namespace lighter
