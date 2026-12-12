#pragma once

#include <concepts>
#include <deque>
#include <optional>
#include <utility>

#include <lighter/types.hpp>
#include <lighter/utils/panic.h>
#include <lighter/async/detail/libuv_helper.h>
#include <lighter/async/io/stream.h>
#include <lighter/async/runtime/node.h>
#include <lighter/async/vocab/error.h>
#include <lighter/async/vocab/outcome.h>
#include <lighter/async/vocab/ringbuffer.h>

namespace lighter::uv {

template <typename StatusT>
inline bool is_cancelled_status(StatusT status) noexcept {
    return static_cast<i64>(status) == static_cast<i64>(UV_ECANCELED);
}

struct SingleWaiter {
    IoOp *waiter = nullptr;

    bool has_waiter() const noexcept { return waiter != nullptr; }

    void arm(IoOp &op) noexcept { waiter = &op; }

    void disarm() noexcept { waiter = nullptr; }
};

template <typename ResultT>
struct WaiterBinding : SingleWaiter {
    ResultT *active = nullptr;

    void arm(IoOp &op, ResultT &slot) noexcept {
        this->waiter = &op;
        active = &slot;
    }

    void disarm() noexcept {
        SingleWaiter::disarm();
        active = nullptr;
    }

    bool try_deliver(ResultT &&value) {
        if (this->waiter == nullptr || active == nullptr) {
            return false;
        }

        *active = std::move(value);
        auto *w = this->waiter;
        disarm();
        w->complete();
        return true;
    }
};

template <typename Derived, AsyncNode::NodeKind Kind = AsyncNode::NodeKind::SYSTEM_IO>
struct AwaitOp : IoOp {
    AwaitOp() : IoOp(Kind) { this->action = &Derived::on_cancel; }

    template <typename CleanupFn>
    static void complete_cancel(IoOp *op, CleanupFn &&cleanup) noexcept {
        LIGHTER_ASSERT(op != nullptr);
        auto *aw = static_cast<Derived *>(op);
        cleanup(*aw);
        aw->complete();
    }

    template <typename StatusT>
    bool mark_cancelled_if(StatusT status) noexcept {
        if (!is_cancelled_status(status)) {
            return false;
        }

        this->state = AsyncNode::CANCELLED;
        return true;
    }
};

template <typename ResultT>
struct QueuedDelivery : WaiterBinding<ResultT> {
    std::deque<ResultT> pending;

    bool has_pending() const noexcept { return !pending.empty(); }

    ResultT take_pending() {
        LIGHTER_ASSERT(!pending.empty());
        auto out = std::move(pending.front());
        pending.pop_front();
        return out;
    }

    void deliver(ResultT &&value) {
        if (!this->try_deliver(std::move(value))) {
            pending.push_back(std::move(value));
        }
    }

    void deliver(Error err)
        requires(!std::same_as<ResultT, Error>)
    {
        deliver(ResultT(outcome_error(err)));
    }
};

template <typename ResultT>
struct LatchedDelivery : WaiterBinding<ResultT> {
    std::optional<ResultT> pending;

    bool has_pending() const noexcept { return pending.has_value(); }

    const ResultT &peek_pending() const noexcept {
        LIGHTER_ASSERT(pending.has_value());
        return *pending;
    }

    void deliver(ResultT value) {
        pending = value;
        this->try_deliver(std::move(value));
    }

    void deliver(Error err)
        requires(!std::same_as<ResultT, Error>)
    {
        deliver(ResultT(outcome_error(err)));
    }
};

template <typename ValueT>
struct LatestValueDelivery : WaiterBinding<Result<ValueT>> {
    std::optional<Result<ValueT>> pending;

    bool has_pending() const noexcept { return pending.has_value(); }

    Result<ValueT> take_pending() {
        LIGHTER_ASSERT(pending.has_value());
        Result<ValueT> out(std::move(*pending));
        pending.reset();
        return out;
    }

    void deliver(Result<ValueT> &&value) {
        if (this->waiter != nullptr && this->active != nullptr) {
            this->try_deliver(std::move(value));
            return;
        }

        pending = std::move(value);
    }

    void deliver(Error err)
        requires(!std::same_as<ValueT, void>)
    {
        deliver(Result<ValueT>(outcome_error(err)));
    }
};

} // namespace lighter::uv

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

    uv::SingleWaiter reader;
    uv::SingleWaiter writer;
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
    void abort_waiters() noexcept { abort_reader(Error::k_operation_aborted); }
};

template <typename Stream>
struct Acceptor<Stream>::Self : uv::handle<Acceptor<Stream>::Self, uv_stream_t>, StreamHandle, uv::QueuedDelivery<Result<Stream>> {
    i32 pipe_ipc = 0;

    /// Called by destroy(): completes a pending accept().
    void abort_waiters() noexcept {
        if (this->has_waiter()) {
            this->try_deliver(Result<Stream>(outcome_error(Error::k_operation_aborted)));
        }
    }
};

} // namespace lighter
