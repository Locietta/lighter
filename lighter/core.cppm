export module lighter.core;

import loia.core;
import loia.mem;
import loia.text;
import loia.containers.seq;

#if defined(_MSC_VER) && !defined(__MINGW32__)
#define LIGHTER_NO_UNIQUE_ADDRESS [[msvc::no_unique_address]]
#else
#define LIGHTER_NO_UNIQUE_ADDRESS [[no_unique_address]]
#endif

// ============================================================================
// Primitive types & aliases
// ============================================================================

export namespace lighter {

namespace types {

using loia::types::f32;
using loia::types::f64;
using loia::types::i16;
using loia::types::i32;
using loia::types::i64;
using loia::types::i8;
using loia::types::isize;
using loia::types::u16;
using loia::types::u32;
using loia::types::u64;
using loia::types::u8;
using loia::types::usize;

} // namespace types

using namespace types;

using loia::FnRef;
using loia::UniqueFn;

template <typename T>
using vector = loia::Vec<T>;

// ============================================================================
// Type matching helpers
// ============================================================================

template <typename T, typename... Ts>
concept is_one_of = (loia::SameAs<T, Ts> || ...);

template <template <typename...> typename Template, typename T>
inline constexpr bool is_specialization_of = false;

template <template <typename...> typename Template, typename... Args>
inline constexpr bool is_specialization_of<Template, Template<Args...>> = true;

// ============================================================================
// SourceLocation (re-exported from loia.core)
// ============================================================================

using loia::SourceLocation;

// ============================================================================
// Panic & assertion runtime
// ============================================================================

using PanicHook = void (*)() noexcept;
using PanicHandler = PanicHook;

[[noreturn]] void panic(loia::StrView message, SourceLocation location = SourceLocation::current()) noexcept;

/// Installs a process-wide hook that runs once, before the diagnostic is
/// printed, when the process panics. It exists for last-chance cleanup that
/// must precede abort, such as restoring a raw-mode terminal so the diagnostic
/// is readable. A null hook removes the current one. Returns the previous hook.
PanicHook set_panic_hook(PanicHook hook) noexcept;

inline PanicHandler set_panic_handler(PanicHandler hook) noexcept { return set_panic_hook(hook); }

inline void check(bool condition, loia::StrView message, SourceLocation location = SourceLocation::current()) noexcept {
    if (!condition) [[unlikely]] {
        lighter::panic(message, location);
    }
}

namespace detail {

[[noreturn]] inline void assert_fail(loia::StrView expr, SourceLocation location = SourceLocation::current()) noexcept {
    lighter::panic(expr, location);
}

inline void check_assert([[maybe_unused]] bool condition, [[maybe_unused]] loia::StrView expr,
                         [[maybe_unused]] SourceLocation location = SourceLocation::current()) noexcept {
#ifndef NDEBUG
    if (!condition) [[unlikely]] {
        assert_fail(expr, location);
    }
#endif
}

struct EmptySlot {};

} // namespace detail

// ============================================================================
// Outcome<T, E, C>
// ============================================================================

template <typename T, typename E = void, typename C = void>
struct [[nodiscard]] Outcome;

template <typename T>
inline constexpr bool is_outcome_v = false;

template <typename T, typename E, typename C>
inline constexpr bool is_outcome_v<Outcome<T, E, C>> = true;

struct OutcomeOkTag {};

[[nodiscard]] constexpr OutcomeOkTag outcome_value() noexcept { return {}; }

template <typename E>
struct OutcomeError {
    E value;
};

template <typename E>
[[nodiscard]] constexpr OutcomeError<loia::decay_t<E>>
outcome_error(E &&e) noexcept(loia::is_nothrow_constructible_v<loia::decay_t<E>, E &&>) {
    return {loia::forward<E>(e)};
}

template <typename C>
struct OutcomeCancel {
    C value;
};

template <typename C>
[[nodiscard]] constexpr OutcomeCancel<loia::decay_t<C>>
outcome_cancel(C &&c) noexcept(loia::is_nothrow_constructible_v<loia::decay_t<C>, C &&>) {
    return {loia::forward<C>(c)};
}

template <typename T, typename E, typename C>
struct [[nodiscard]] Outcome {
    using value_type = T;
    using error_type = E;
    using cancel_type = C;

    enum class State : u8 { OK, ERR, CANCELLED };

private:
    template <typename X>
    using member_t = loia::conditional_t<loia::is_void_v<X>, detail::EmptySlot, X>;

public:
    template <typename U = T>
        requires(!loia::is_void_v<T>) && loia::is_destructible_v<T> && loia::is_constructible_v<T, U &&> &&
                (!is_outcome_v<loia::decay_t<U>> || loia::SameAs<loia::decay_t<U>, T>)
    constexpr Outcome(U &&value) noexcept(loia::is_nothrow_constructible_v<T, U &&> && loia::is_nothrow_move_constructible_v<T>)
        : variant(loia::in_place_index<0>, T(loia::forward<U>(value))) {}

    constexpr Outcome() noexcept
        requires loia::is_void_v<T>
        : variant(loia::in_place_index<0>) {}

    template <typename U>
        requires(!loia::is_void_v<E>) && loia::is_destructible_v<E> && loia::is_constructible_v<E, U>
    constexpr Outcome(OutcomeError<U> e) noexcept(loia::is_nothrow_constructible_v<E, U &&> && loia::is_nothrow_move_constructible_v<E>)
        : variant(loia::in_place_index<1>, E(loia::move(e.value))) {}

    template <typename U>
        requires(!loia::is_void_v<C>) && loia::is_destructible_v<C> && loia::is_constructible_v<C, U>
    constexpr Outcome(OutcomeCancel<U> c) noexcept(loia::is_nothrow_constructible_v<C, U &&> && loia::is_nothrow_move_constructible_v<C>)
        : variant(loia::in_place_index<2>, C(loia::move(c.value))) {}

    constexpr Outcome(OutcomeOkTag) noexcept
        requires loia::is_void_v<T>
        : variant(loia::in_place_index<0>) {}

    [[nodiscard]] constexpr State state() const noexcept { return State(variant.index()); }

    [[nodiscard]] constexpr bool has_value() const noexcept { return variant.index() == 0; }

    [[nodiscard]] constexpr bool has_error() const noexcept
        requires(!loia::is_void_v<E>)
    {
        return variant.index() == 1;
    }

    [[nodiscard]] constexpr bool is_cancelled() const noexcept
        requires(!loia::is_void_v<C>)
    {
        return variant.index() == 2;
    }

    [[nodiscard]] constexpr explicit operator bool() const noexcept { return has_value(); }

    template <typename Self>
    [[nodiscard]] inline decltype(auto) value(this Self &&self) noexcept
        requires(!loia::is_void_v<T>)
    {
        detail::check_assert(self.has_value(), "Outcome::value() called without value");
        return loia::get<0>(loia::forward<Self>(self).variant);
    }

    template <typename Self>
    [[nodiscard]] inline decltype(auto) operator*(this Self &&self) noexcept
        requires(!loia::is_void_v<T>)
    {
        return loia::forward<Self>(self).value();
    }

    [[nodiscard]] inline auto *operator->() noexcept
        requires(!loia::is_void_v<T>)
    {
        return loia::addressof(value());
    }

    [[nodiscard]] inline const auto *operator->() const noexcept
        requires(!loia::is_void_v<T>)
    {
        return loia::addressof(value());
    }

    template <typename Self>
    [[nodiscard]] inline decltype(auto) error(this Self &&self) noexcept
        requires(!loia::is_void_v<E>)
    {
        detail::check_assert(self.has_error(), "Outcome::error() called without error");
        return loia::get<1>(loia::forward<Self>(self).variant);
    }

    template <typename Self>
    [[nodiscard]] inline decltype(auto) cancellation(this Self &&self) noexcept
        requires(!loia::is_void_v<C>)
    {
        detail::check_assert(self.is_cancelled(), "Outcome::cancellation() called without cancellation");
        return loia::get<2>(loia::forward<Self>(self).variant);
    }

private:
    loia::Variant<member_t<T>, member_t<E>, member_t<C>> variant;
};

template <typename T>
struct [[nodiscard]] Outcome<T, void, void> {
    using value_type = T;
    using error_type = void;
    using cancel_type = void;

    template <typename U = T>
        requires(!loia::is_void_v<T>) && loia::is_destructible_v<T> && loia::is_constructible_v<T, U &&> &&
                (!is_outcome_v<loia::decay_t<U>> || loia::SameAs<loia::decay_t<U>, T>)
    constexpr Outcome(U &&value) noexcept(loia::is_nothrow_constructible_v<T, U &&>) : data(T(loia::forward<U>(value))) {}

    constexpr Outcome() noexcept
        requires loia::is_void_v<T>
    {}

    constexpr Outcome(OutcomeOkTag) noexcept
        requires loia::is_void_v<T>
    {}

    [[nodiscard]] constexpr bool has_value() const noexcept { return true; }

    [[nodiscard]] constexpr explicit operator bool() const noexcept { return true; }

    template <typename Self>
    [[nodiscard]] constexpr decltype(auto) value(this Self &&self) noexcept
        requires(!loia::is_void_v<T>)
    {
        // Parentheses preserve the reference category for decltype(auto).
        return (loia::forward<Self>(self).data);
    }

    template <typename Self>
    [[nodiscard]] constexpr decltype(auto) operator*(this Self &&self) noexcept
        requires(!loia::is_void_v<T>)
    {
        return loia::forward<Self>(self).value();
    }

    [[nodiscard]] constexpr auto *operator->() noexcept
        requires(!loia::is_void_v<T>)
    {
        return loia::addressof(value());
    }

    [[nodiscard]] constexpr const auto *operator->() const noexcept
        requires(!loia::is_void_v<T>)
    {
        return loia::addressof(value());
    }

private:
    LIGHTER_NO_UNIQUE_ADDRESS
    loia::conditional_t<loia::is_void_v<T>, detail::EmptySlot, T> data;
};

// ============================================================================
// Error, Cancellation, Result<T>
// ============================================================================

struct Error {
    constexpr Error() noexcept = default;

    constexpr Error(const Error &) noexcept = default;
    constexpr Error &operator=(const Error &) noexcept = default;

    constexpr explicit Error(i32 code) noexcept : code_(code) {}

    [[nodiscard]] static constexpr Error from_uv(i32 status) noexcept { return status < 0 ? Error(status) : Error{}; }

    [[nodiscard]] constexpr i32 value() const noexcept { return code_; }

    [[nodiscard]] constexpr i32 code() const noexcept { return code_; }

    constexpr void clear() noexcept { code_ = 0; }

    [[nodiscard]] constexpr bool ok() const noexcept { return code_ == 0; }

    [[nodiscard]] constexpr bool has_error() const noexcept { return code_ != 0; }

    [[nodiscard]] constexpr explicit operator bool() const noexcept { return has_error(); }

    [[nodiscard]] loia::StrView name() const noexcept;

    [[nodiscard]] loia::StrView message() const noexcept;

    friend constexpr bool operator==(const Error &lhs, const Error &rhs) noexcept = default;
    friend constexpr bool operator!=(const Error &lhs, const Error &rhs) noexcept = default;

    /// lighter-specific Error codes:
    const static Error k_operation_aborted;

    /// libuv Error codes:
    const static Error k_argument_list_too_long;
    const static Error k_permission_denied;
    const static Error k_address_already_in_use;
    const static Error k_address_not_available;
    const static Error k_address_family_not_supported;
    const static Error k_resource_temporarily_unavailable;
    const static Error k_addrinfo_address_family_not_supported;
    const static Error k_addrinfo_temporary_failure;
    const static Error k_addrinfo_bad_flags_value;
    const static Error k_addrinfo_invalid_value_for_hints;
    const static Error k_addrinfo_request_canceled;
    const static Error k_addrinfo_permanent_failure;
    const static Error k_addrinfo_family_not_supported;
    const static Error k_addrinfo_out_of_memory;
    const static Error k_addrinfo_no_address;
    const static Error k_addrinfo_unknown_node_or_service;
    const static Error k_addrinfo_argument_buffer_overflow;
    const static Error k_addrinfo_resolved_protocol_unknown;
    const static Error k_addrinfo_service_not_available_for_socket_type;
    const static Error k_addrinfo_socket_type_not_supported;
    const static Error k_connection_already_in_progress;
    const static Error k_bad_file_descriptor;
    const static Error k_resource_busy_or_locked;
    const static Error k_invalid_unicode_character;
    const static Error k_software_caused_connection_abort;
    const static Error k_connection_refused;
    const static Error k_connection_reset_by_peer;
    const static Error k_destination_address_required;
    const static Error k_file_already_exists;
    const static Error k_bad_address_in_system_call_argument;
    const static Error k_file_too_large;
    const static Error k_host_is_unreachable;
    const static Error k_interrupted_system_call;
    const static Error k_invalid_argument;
    const static Error k_io_error;
    const static Error k_socket_is_already_connected;
    const static Error k_illegal_operation_on_a_directory;
    const static Error k_too_many_symbolic_links_encountered;
    const static Error k_too_many_open_files;
    const static Error k_message_too_long;
    const static Error k_name_too_long;
    const static Error k_network_is_down;
    const static Error k_network_is_unreachable;
    const static Error k_file_table_overflow;
    const static Error k_no_buffer_space_available;
    const static Error k_no_such_device;
    const static Error k_no_such_file_or_directory;
    const static Error k_not_enough_memory;
    const static Error k_machine_is_not_on_the_network;
    const static Error k_protocol_not_available;
    const static Error k_no_space_left_on_device;
    const static Error k_function_not_implemented;
    const static Error k_socket_is_not_connected;
    const static Error k_not_a_directory;
    const static Error k_directory_not_empty;
    const static Error k_socket_operation_on_non_socket;
    const static Error k_operation_not_supported_on_socket;
    const static Error k_value_too_large_for_defined_data_type;
    const static Error k_operation_not_permitted;
    const static Error k_broken_pipe;
    const static Error k_protocol_error;
    const static Error k_protocol_not_supported;
    const static Error k_protocol_wrong_type_for_socket;
    const static Error k_result_too_large;
    const static Error k_read_only_file_system;
    const static Error k_cannot_send_after_transport_endpoint_shutdown;
    const static Error k_invalid_seek;
    const static Error k_no_such_process;
    const static Error k_connection_timed_out;
    const static Error k_text_file_is_busy;
    const static Error k_cross_device_link_not_permitted;
    const static Error k_unknown_error;
    const static Error k_end_of_file;
    const static Error k_no_such_device_or_address;
    const static Error k_too_many_links;
    const static Error k_host_is_down;
    const static Error k_remote_io_error;
    const static Error k_inappropriate_ioctl_for_device;
    const static Error k_inappropriate_file_type_or_format;
    const static Error k_illegal_byte_sequence;
    const static Error k_socket_type_not_supported;
    const static Error k_no_data_available;
    const static Error k_protocol_driver_not_attached;
    const static Error k_exec_format_error;

private:
    i32 code_ = 0;
};

[[nodiscard]] bool is_uv_canceled(i64 status) noexcept;

struct Cancellation {
    loia::String message;

    constexpr Cancellation() noexcept = default;

    inline explicit Cancellation(loia::String reason) noexcept : message(loia::move(reason)) {}

    inline explicit Cancellation(loia::StrView reason) noexcept : message(reason) {}

    inline explicit Cancellation(const char *reason) noexcept : message(reason) {}

    [[nodiscard]] inline loia::StrView reason() const noexcept { return message.view(); }
};

/// Result<T>: value-or-Error (no cancel channel). I/O functions use this.
template <typename T>
using Result = Outcome<T, Error, void>;

// ============================================================================
// UniqueHandle<T> (thin move-only owning handle calling T::destroy(ptr))
// ============================================================================

template <typename T>
struct UniqueHandle {
    constexpr UniqueHandle() noexcept = default;

    constexpr UniqueHandle(loia::nullptr_t) noexcept {}

    constexpr explicit UniqueHandle(T *ptr) noexcept : ptr_(ptr) {}

    UniqueHandle(const UniqueHandle &) = delete;
    UniqueHandle &operator=(const UniqueHandle &) = delete;

    constexpr UniqueHandle(UniqueHandle &&other) noexcept : ptr_(loia::exchange(other.ptr_, nullptr)) {}

    inline UniqueHandle &operator=(UniqueHandle &&other) noexcept {
        if (this != loia::addressof(other)) {
            reset(loia::exchange(other.ptr_, nullptr));
        }
        return *this;
    }

    inline UniqueHandle &operator=(loia::nullptr_t) noexcept {
        reset();
        return *this;
    }

    inline ~UniqueHandle() noexcept { reset(); }

    [[nodiscard]] constexpr T *get() const noexcept { return ptr_; }

    [[nodiscard]] constexpr T *release() noexcept { return loia::exchange(ptr_, nullptr); }

    inline void reset(T *ptr = nullptr) noexcept {
        if (T *old = loia::exchange(ptr_, ptr); old != nullptr) {
            T::destroy(old);
        }
    }

    [[nodiscard]] constexpr T &operator*() const noexcept { return *ptr_; }

    [[nodiscard]] constexpr T *operator->() const noexcept { return ptr_; }

    [[nodiscard]] constexpr explicit operator bool() const noexcept { return ptr_ != nullptr; }

    constexpr void swap(UniqueHandle &other) noexcept { loia::swap(ptr_, other.ptr_); }

    friend constexpr bool operator==(const UniqueHandle &lhs, const UniqueHandle &rhs) noexcept { return lhs.ptr_ == rhs.ptr_; }

    friend constexpr bool operator!=(const UniqueHandle &lhs, const UniqueHandle &rhs) noexcept { return lhs.ptr_ != rhs.ptr_; }

    friend constexpr bool operator==(const UniqueHandle &lhs, loia::nullptr_t) noexcept { return lhs.ptr_ == nullptr; }

    friend constexpr bool operator!=(const UniqueHandle &lhs, loia::nullptr_t) noexcept { return lhs.ptr_ != nullptr; }

    friend constexpr bool operator==(loia::nullptr_t, const UniqueHandle &rhs) noexcept { return rhs.ptr_ == nullptr; }

    friend constexpr bool operator!=(loia::nullptr_t, const UniqueHandle &rhs) noexcept { return rhs.ptr_ != nullptr; }

private:
    T *ptr_ = nullptr;
};

// ============================================================================
// RingBuffer
// ============================================================================

struct RingBuffer {
    inline explicit RingBuffer(usize cap = 64 * 1024) noexcept : capacity(cap) {
        detail::check_assert(cap > 0, "RingBuffer capacity must be positive");
        storage.reserve_exact(cap);
        storage.resize_for_overwrite(cap);
    }

    RingBuffer(const RingBuffer &) = delete;
    RingBuffer &operator=(const RingBuffer &) = delete;

    inline RingBuffer(RingBuffer &&other) noexcept
        : storage(loia::move(other.storage)), capacity(loia::exchange(other.capacity, 0)), head(loia::exchange(other.head, 0)),
          tail(loia::exchange(other.tail, 0)), size(loia::exchange(other.size, 0)) {}

    inline RingBuffer &operator=(RingBuffer &&other) noexcept {
        if (this != loia::addressof(other)) {
            storage = loia::move(other.storage);
            capacity = loia::exchange(other.capacity, 0);
            head = loia::exchange(other.head, 0);
            tail = loia::exchange(other.tail, 0);
            size = loia::exchange(other.size, 0);
        }
        return *this;
    }

    inline ~RingBuffer() noexcept = default;

    [[nodiscard]] constexpr usize readable_bytes() const noexcept { return size; }

    [[nodiscard]] constexpr usize writable_bytes() const noexcept { return capacity - size; }

    usize read(char *dest, usize len) noexcept;

    [[nodiscard]] inline usize read(loia::Span<char> dest) noexcept { return read(dest.data(), dest.size()); }

    [[nodiscard]] loia::Pair<const char *, usize> get_read_ptr() const noexcept;

    [[nodiscard]] inline loia::Span<const char> readable_span() const noexcept {
        auto [ptr, len] = get_read_ptr();
        return {ptr, len};
    }

    void advance_read(usize len) noexcept;

    [[nodiscard]] loia::Pair<char *, usize> get_write_ptr() noexcept;

    [[nodiscard]] inline loia::Span<char> writable_span() noexcept {
        auto [ptr, len] = get_write_ptr();
        return {ptr, len};
    }

    void advance_write(usize len) noexcept;

private:
    loia::Vec<char> storage;
    usize capacity = 0;
    usize head = 0;
    usize tail = 0;
    usize size = 0;
};

// ============================================================================
// UTF-8 encoding primitives
// ============================================================================

/// UTF-8 primitives: validation, decoding, and sanitization with the Unicode
/// "maximal subpart" replacement policy (one U+FFFD per maximal subpart of an
/// ill-formed sequence; Unicode 3.9, matches the WHATWG encoding spec).
namespace encoding::utf8 {

/// U+FFFD REPLACEMENT CHARACTER, encoded.
inline constexpr loia::StrView k_replacement = "\xEF\xBF\xBD";

inline constexpr char32_t k_replacement_codepoint = 0xFFFD;

enum struct DecodeStatus : u8 {
    OK,         ///< a well-formed sequence was decoded
    INVALID,    ///< ill-formed bytes; `size` is the maximal subpart length
    INCOMPLETE, ///< the input ends with a valid proper prefix of a sequence
};

struct Decoded {
    char32_t codepoint; ///< decoded scalar value; U+FFFD unless OK
    u8 size;            ///< bytes consumed; for INCOMPLETE, all remaining bytes
    DecodeStatus status;
};

/// Decode the sequence starting at bytes[0]. `bytes` must be non-empty.
/// INVALID consumes exactly the maximal subpart (>= 1 byte), so repeated
/// calls implement per-subpart U+FFFD replacement.
[[nodiscard]] Decoded decode_one(loia::StrView bytes) noexcept;

struct Encoded {
    loia::Array<char, 4> bytes;
    u8 size; ///< 0 for invalid scalar values (surrogates, > U+10FFFF)

    [[nodiscard]] constexpr loia::StrView view() const noexcept { return {bytes.data(), size}; }
};

/// Encode one Unicode scalar value.
[[nodiscard]] Encoded encode_one(char32_t codepoint) noexcept;

/// Offset of the first ill-formed byte, or nullopt when the whole input is
/// well-formed. A truncated trailing sequence counts as ill-formed here;
/// use complete_prefix_len() when more input may still arrive.
[[nodiscard]] loia::Optional<usize> find_invalid(loia::StrView bytes) noexcept;

[[nodiscard]] inline bool is_valid(loia::StrView bytes) noexcept { return !find_invalid(bytes).has_value(); }

/// Length of the longest prefix that does not end inside a multi-byte
/// sequence. The (at most 3) bytes past the returned offset are a valid
/// proper prefix that later input may complete; ill-formed bytes never count
/// as pending. This is the streaming split point: emit bytes[0..len), carry
/// the rest.
[[nodiscard]] usize complete_prefix_len(loia::StrView bytes) noexcept;

/// Append `bytes` to `out`, replacing each maximal ill-formed subpart
/// (including a truncated trailing sequence) with U+FFFD.
void append_sanitized(loia::String &out, loia::StrView bytes) noexcept;

/// Copy of `bytes` with every maximal ill-formed subpart replaced by U+FFFD.
/// The result is always well-formed UTF-8.
[[nodiscard]] loia::String sanitize(loia::StrView bytes) noexcept;

/// Incremental sanitizer for byte streams chunked at arbitrary boundaries
/// (TCP, pipes, curl bursts). feed() emits only whole sequences - a trailing
/// incomplete sequence is carried until later input completes it - and
/// replaces ill-formed bytes with U+FFFD exactly like sanitize(). finish()
/// flushes a carried tail that can no longer complete as one U+FFFD.
///
/// Feeding the same bytes under any chunking yields byte-identical output to
/// sanitize() over the whole stream.
struct Sanitizer {
    void feed(loia::StrView bytes, loia::String &out) noexcept;

    void finish(loia::String &out) noexcept;

    /// Bytes held back waiting for the rest of a sequence.
    [[nodiscard]] constexpr usize pending() const noexcept { return carry_len; }

private:
    char carry[3] = {}; // a valid proper prefix is at most 3 bytes
    u8 carry_len = 0;
};

} // namespace encoding::utf8

} // namespace lighter

#undef LIGHTER_NO_UNIQUE_ADDRESS
