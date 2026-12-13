module;

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif
#include <curl/curl.h>

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

export module lighter.internal.curl;

import loia.core;
import loia.mem;
import loia.text;
import lighter.core;

// ============================================================================
// Re-exported libcurl C types and enum enumerators (zero macros)
// ============================================================================

export {

    // Opaque handles, structs, and scalar typedefs
    using ::CURL;
    using ::CURLINFO;
    using ::CURLM;
    using ::CURLMSG;
    using ::CURLMcode;
    using ::CURLMoption;
    using ::CURLMsg;
    using ::CURLSH;
    using ::CURLSHcode;
    using ::CURLSHoption;
    using ::CURLcode;
    using ::CURLoption;
    using ::curl_lock_access;
    using ::curl_lock_data;
    using ::curl_off_t;
    using ::curl_slist;
    using ::curl_socket_t;

    // Easy error codes
    using ::CURLE_ABORTED_BY_CALLBACK;
    using ::CURLE_FAILED_INIT;
    using ::CURLE_FILESIZE_EXCEEDED;
    using ::CURLE_OK;
    using ::CURLE_OPERATION_TIMEDOUT;
    using ::CURLE_OUT_OF_MEMORY;
    using ::CURLE_TOO_LARGE;

    // Multi / Share error codes & message types
    using ::CURLM_OK;
    using ::CURLMSG_DONE;
    using ::CURLSHE_OK;

    // Share options & lock data enumerators
    using ::CURLSHOPT_LOCKFUNC;
    using ::CURLSHOPT_SHARE;
    using ::CURLSHOPT_UNLOCKFUNC;
    using ::CURLSHOPT_UNSHARE;
    using ::CURLSHOPT_USERDATA;
    using ::CURL_LOCK_DATA_COOKIE;
    using ::CURL_LOCK_DATA_DNS;
    using ::CURL_LOCK_DATA_LAST;
    using ::CURL_LOCK_DATA_SSL_SESSION;

    // Multi options
    using ::CURLMOPT_SOCKETDATA;
    using ::CURLMOPT_SOCKETFUNCTION;
    using ::CURLMOPT_TIMERDATA;
    using ::CURLMOPT_TIMERFUNCTION;

    // Easy info keys
    using ::CURLINFO_EFFECTIVE_URL;
    using ::CURLINFO_PRIVATE;
    using ::CURLINFO_RESPONSE_CODE;

    // Easy options
    using ::CURLOPT_AUTOREFERER;
    using ::CURLOPT_CAINFO;
    using ::CURLOPT_CAPATH;
    using ::CURLOPT_CONNECTTIMEOUT_MS;
    using ::CURLOPT_COOKIE;
    using ::CURLOPT_COOKIEFILE;
    using ::CURLOPT_CUSTOMREQUEST;
    using ::CURLOPT_FOLLOWLOCATION;
    using ::CURLOPT_HEADERDATA;
    using ::CURLOPT_HEADERFUNCTION;
    using ::CURLOPT_HTTPHEADER;
    using ::CURLOPT_HTTP_VERSION;
    using ::CURLOPT_MAXFILESIZE_LARGE;
    using ::CURLOPT_MAXREDIRS;
    using ::CURLOPT_NOBODY;
    using ::CURLOPT_NOSIGNAL;
    using ::CURLOPT_POST;
    using ::CURLOPT_POSTFIELDS;
    using ::CURLOPT_POSTFIELDSIZE_LARGE;
    using ::CURLOPT_PRIVATE;
    using ::CURLOPT_PROXY;
    using ::CURLOPT_PROXYPASSWORD;
    using ::CURLOPT_PROXYUSERNAME;
    using ::CURLOPT_SHARE;
    using ::CURLOPT_SSLVERSION;
    using ::CURLOPT_SSL_VERIFYHOST;
    using ::CURLOPT_SSL_VERIFYPEER;
    using ::CURLOPT_SUPPRESS_CONNECT_HEADERS;
    using ::CURLOPT_TIMEOUT_MS;
    using ::CURLOPT_URL;
    using ::CURLOPT_USERAGENT;
    using ::CURLOPT_WRITEDATA;
    using ::CURLOPT_WRITEFUNCTION;

#if LIBCURL_VERSION_NUM >= 0x075500
    using ::CURLOPT_PROTOCOLS_STR;
    using ::CURLOPT_REDIR_PROTOCOLS_STR;
#else
    using ::CURLOPT_PROTOCOLS;
    using ::CURLOPT_REDIR_PROTOCOLS;
#endif

} // export

export namespace lighter::curl {

// ============================================================================
// Macro-origin constants exposed cleanly across module boundaries
// ============================================================================

inline constexpr u32 k_version_num = LIBCURL_VERSION_NUM;

inline constexpr long k_global_default = CURL_GLOBAL_DEFAULT;

inline constexpr i32 k_poll_none = CURL_POLL_NONE;
inline constexpr i32 k_poll_in = CURL_POLL_IN;
inline constexpr i32 k_poll_out = CURL_POLL_OUT;
inline constexpr i32 k_poll_inout = CURL_POLL_INOUT;
inline constexpr i32 k_poll_remove = CURL_POLL_REMOVE;

inline constexpr i32 k_cselect_in = CURL_CSELECT_IN;
inline constexpr i32 k_cselect_out = CURL_CSELECT_OUT;
inline constexpr i32 k_cselect_err = CURL_CSELECT_ERR;

inline constexpr curl_socket_t k_socket_timeout = CURL_SOCKET_TIMEOUT;

inline constexpr i32 k_pause_cont = CURLPAUSE_CONT;
inline constexpr usize k_writefunc_pause = CURL_WRITEFUNC_PAUSE;

inline constexpr usize k_lock_data_last = static_cast<usize>(CURL_LOCK_DATA_LAST);

inline constexpr long k_sslversion_default = CURL_SSLVERSION_DEFAULT;
inline constexpr long k_sslversion_tls1_0 = CURL_SSLVERSION_TLSv1_0;
inline constexpr long k_sslversion_tls1_1 = CURL_SSLVERSION_TLSv1_1;
inline constexpr long k_sslversion_tls1_2 = CURL_SSLVERSION_TLSv1_2;
inline constexpr long k_sslversion_tls1_3 = CURL_SSLVERSION_TLSv1_3;

#ifdef CURL_SSLVERSION_MAX_TLSv1_0
inline constexpr long k_sslversion_max_tls1_0 = CURL_SSLVERSION_MAX_TLSv1_0;
#else
inline constexpr long k_sslversion_max_tls1_0 = 0;
#endif

#ifdef CURL_SSLVERSION_MAX_TLSv1_1
inline constexpr long k_sslversion_max_tls1_1 = CURL_SSLVERSION_MAX_TLSv1_1;
#else
inline constexpr long k_sslversion_max_tls1_1 = 0;
#endif

#ifdef CURL_SSLVERSION_MAX_TLSv1_2
inline constexpr long k_sslversion_max_tls1_2 = CURL_SSLVERSION_MAX_TLSv1_2;
#else
inline constexpr long k_sslversion_max_tls1_2 = 0;
#endif

#ifdef CURL_SSLVERSION_MAX_TLSv1_3
inline constexpr long k_sslversion_max_tls1_3 = CURL_SSLVERSION_MAX_TLSv1_3;
#else
inline constexpr long k_sslversion_max_tls1_3 = 0;
#endif

inline constexpr long k_http_version_none = CURL_HTTP_VERSION_NONE;
inline constexpr long k_http_version_1_0 = CURL_HTTP_VERSION_1_0;
inline constexpr long k_http_version_1_1 = CURL_HTTP_VERSION_1_1;
inline constexpr long k_http_version_2_0 = CURL_HTTP_VERSION_2_0;
inline constexpr long k_http_version_2tls = CURL_HTTP_VERSION_2TLS;
#ifdef CURL_HTTP_VERSION_3
inline constexpr long k_http_version_3 = CURL_HTTP_VERSION_3;
#else
inline constexpr long k_http_version_3 = 0;
#endif

// ============================================================================
// Error helpers & thin C wrappers
// ============================================================================

using EasyError = CURLcode;
using MultiError = CURLMcode;
using ShareError = CURLSHcode;

[[nodiscard]] constexpr bool ok(EasyError code) noexcept { return code == CURLE_OK; }

[[nodiscard]] constexpr bool ok(MultiError code) noexcept { return code == CURLM_OK; }

[[nodiscard]] constexpr bool ok(ShareError code) noexcept { return code == CURLSHE_OK; }

[[nodiscard]] constexpr EasyError to_easy_error(MultiError code) noexcept { return ok(code) ? CURLE_OK : CURLE_FAILED_INIT; }

[[nodiscard]] constexpr EasyError to_easy_error(ShareError code) noexcept { return ok(code) ? CURLE_OK : CURLE_FAILED_INIT; }

[[nodiscard]] inline loia::StrView message(EasyError code) noexcept {
    const char *text = ::curl_easy_strerror(code);
    return text ? loia::StrView(text) : loia::StrView{};
}

[[nodiscard]] inline loia::StrView message(MultiError code) noexcept {
    const char *text = ::curl_multi_strerror(code);
    return text ? loia::StrView(text) : loia::StrView{};
}

[[nodiscard]] inline loia::StrView message(ShareError code) noexcept {
    const char *text = ::curl_share_strerror(code);
    return text ? loia::StrView(text) : loia::StrView{};
}

[[nodiscard]] inline EasyError global_init(long flags = k_global_default) noexcept { return ::curl_global_init(flags); }

inline void global_cleanup() noexcept { ::curl_global_cleanup(); }

[[nodiscard]] inline CURL *easy_init() noexcept { return ::curl_easy_init(); }

inline void easy_cleanup(CURL *handle) noexcept {
    if (handle) {
        ::curl_easy_cleanup(handle);
    }
}

[[nodiscard]] inline CURLM *multi_init() noexcept { return ::curl_multi_init(); }

[[nodiscard]] inline CURLSH *share_init() noexcept { return ::curl_share_init(); }

inline void multi_cleanup(CURLM *handle) noexcept {
    if (handle) {
        ::curl_multi_cleanup(handle);
    }
}

inline void share_cleanup(CURLSH *handle) noexcept {
    if (handle) {
        ::curl_share_cleanup(handle);
    }
}

inline void slist_free_all(curl_slist *list) noexcept {
    if (list) {
        ::curl_slist_free_all(list);
    }
}

template <typename T>
[[nodiscard]] inline EasyError setopt(CURL *handle, CURLoption option, T value) noexcept {
    lighter::detail::check_assert(handle != nullptr, "curl::setopt handle is null");
    return static_cast<EasyError>(::curl_easy_setopt(handle, option, value));
}

template <typename T>
[[nodiscard]] inline EasyError getinfo(CURL *handle, CURLINFO info, T value) noexcept {
    lighter::detail::check_assert(handle != nullptr, "curl::getinfo handle is null");
    return static_cast<EasyError>(::curl_easy_getinfo(handle, info, value));
}

inline EasyError easy_pause(CURL *handle, i32 bitmask) noexcept {
    lighter::detail::check_assert(handle != nullptr, "curl::easy_pause handle is null");
    return static_cast<EasyError>(::curl_easy_pause(handle, bitmask));
}

template <typename T>
[[nodiscard]] inline MultiError multi_setopt(CURLM *handle, CURLMoption option, T value) noexcept {
    lighter::detail::check_assert(handle != nullptr, "curl::multi_setopt handle is null");
    return static_cast<MultiError>(::curl_multi_setopt(handle, option, value));
}

template <typename T>
[[nodiscard]] inline ShareError share_setopt(CURLSH *handle, CURLSHoption option, T value) noexcept {
    lighter::detail::check_assert(handle != nullptr, "curl::share_setopt handle is null");
    return static_cast<ShareError>(::curl_share_setopt(handle, option, value));
}

[[nodiscard]] inline MultiError multi_add_handle(CURLM *multi, CURL *easy) noexcept {
    lighter::detail::check_assert(multi != nullptr && easy != nullptr, "curl::multi_add_handle null handle");
    return static_cast<MultiError>(::curl_multi_add_handle(multi, easy));
}

[[nodiscard]] inline MultiError multi_remove_handle(CURLM *multi, CURL *easy) noexcept {
    lighter::detail::check_assert(multi != nullptr && easy != nullptr, "curl::multi_remove_handle null handle");
    return static_cast<MultiError>(::curl_multi_remove_handle(multi, easy));
}

[[nodiscard]] inline MultiError multi_assign(CURLM *multi, curl_socket_t socket, void *ptr) noexcept {
    lighter::detail::check_assert(multi != nullptr, "curl::multi_assign multi is null");
    return static_cast<MultiError>(::curl_multi_assign(multi, socket, ptr));
}

[[nodiscard]] inline MultiError multi_socket_action(CURLM *multi, curl_socket_t socket, i32 events, i32 *running_handles) noexcept {
    lighter::detail::check_assert(multi != nullptr && running_handles != nullptr, "curl::multi_socket_action null argument");
    return static_cast<MultiError>(::curl_multi_socket_action(multi, socket, events, running_handles));
}

[[nodiscard]] inline CURLMsg *multi_info_read(CURLM *multi, i32 *msgs_in_queue) noexcept {
    lighter::detail::check_assert(multi != nullptr && msgs_in_queue != nullptr, "curl::multi_info_read null argument");
    return ::curl_multi_info_read(multi, msgs_in_queue);
}

[[nodiscard]] inline curl_slist *slist_append(curl_slist *list, const char *text) noexcept {
    lighter::detail::check_assert(text != nullptr, "curl::slist_append text is null");
    return ::curl_slist_append(list, text);
}

[[nodiscard]] inline EasyError set_allowed_protocols(CURL *handle, bool https_only) noexcept {
    lighter::detail::check_assert(handle != nullptr, "curl::set_allowed_protocols handle is null");
#if LIBCURL_VERSION_NUM >= 0x075500
    const char *protocols = https_only ? "https" : "http,https";
    if (auto err = setopt(handle, CURLOPT_PROTOCOLS_STR, protocols); !ok(err)) {
        return err;
    }
    return setopt(handle, CURLOPT_REDIR_PROTOCOLS_STR, protocols);
#else
    const long protocols = https_only ? CURLPROTO_HTTPS : static_cast<long>(CURLPROTO_HTTP | CURLPROTO_HTTPS);
    if (auto err = setopt(handle, CURLOPT_PROTOCOLS, protocols); !ok(err)) {
        return err;
    }
    return setopt(handle, CURLOPT_REDIR_PROTOCOLS, protocols);
#endif
}

// ============================================================================
// RAII handle wrappers
// ============================================================================

struct EasyHandle {
    constexpr EasyHandle() noexcept = default;

    constexpr explicit EasyHandle(CURL *handle) noexcept : handle(handle) {}

    inline ~EasyHandle() noexcept { reset(); }

    EasyHandle(const EasyHandle &) = delete;
    EasyHandle &operator=(const EasyHandle &) = delete;

    constexpr EasyHandle(EasyHandle &&other) noexcept : handle(other.release()) {}

    inline EasyHandle &operator=(EasyHandle &&other) noexcept {
        if (this != loia::addressof(other)) {
            reset(other.release());
        }
        return *this;
    }

    [[nodiscard]] static inline EasyHandle create() noexcept { return EasyHandle(easy_init()); }

    [[nodiscard]] constexpr CURL *get() const noexcept { return handle; }

    [[nodiscard]] constexpr explicit operator bool() const noexcept { return handle != nullptr; }

    [[nodiscard]] constexpr CURL *release() noexcept { return loia::exchange(handle, nullptr); }

    inline void reset(CURL *next = nullptr) noexcept {
        easy_cleanup(handle);
        handle = next;
    }

private:
    CURL *handle = nullptr;
};

struct MultiHandle {
    constexpr MultiHandle() noexcept = default;

    constexpr explicit MultiHandle(CURLM *handle) noexcept : handle(handle) {}

    inline ~MultiHandle() noexcept { reset(); }

    MultiHandle(const MultiHandle &) = delete;
    MultiHandle &operator=(const MultiHandle &) = delete;

    constexpr MultiHandle(MultiHandle &&other) noexcept : handle(other.release()) {}

    inline MultiHandle &operator=(MultiHandle &&other) noexcept {
        if (this != loia::addressof(other)) {
            reset(other.release());
        }
        return *this;
    }

    [[nodiscard]] static inline MultiHandle create() noexcept { return MultiHandle(multi_init()); }

    [[nodiscard]] constexpr CURLM *get() const noexcept { return handle; }

    [[nodiscard]] constexpr explicit operator bool() const noexcept { return handle != nullptr; }

    [[nodiscard]] constexpr CURLM *release() noexcept { return loia::exchange(handle, nullptr); }

    inline void reset(CURLM *next = nullptr) noexcept {
        multi_cleanup(handle);
        handle = next;
    }

private:
    CURLM *handle = nullptr;
};

struct ShareHandle {
    constexpr ShareHandle() noexcept = default;

    constexpr explicit ShareHandle(CURLSH *handle) noexcept : handle(handle) {}

    inline ~ShareHandle() noexcept { reset(); }

    ShareHandle(const ShareHandle &) = delete;
    ShareHandle &operator=(const ShareHandle &) = delete;

    constexpr ShareHandle(ShareHandle &&other) noexcept : handle(other.release()) {}

    inline ShareHandle &operator=(ShareHandle &&other) noexcept {
        if (this != loia::addressof(other)) {
            reset(other.release());
        }
        return *this;
    }

    [[nodiscard]] static inline ShareHandle create() noexcept { return ShareHandle(share_init()); }

    [[nodiscard]] constexpr CURLSH *get() const noexcept { return handle; }

    [[nodiscard]] constexpr explicit operator bool() const noexcept { return handle != nullptr; }

    [[nodiscard]] constexpr CURLSH *release() noexcept { return loia::exchange(handle, nullptr); }

    inline void reset(CURLSH *next = nullptr) noexcept {
        share_cleanup(handle);
        handle = next;
    }

private:
    CURLSH *handle = nullptr;
};

struct SList {
    constexpr SList() noexcept = default;

    constexpr explicit SList(curl_slist *list) noexcept : head(list) {}

    inline ~SList() noexcept { reset(); }

    SList(const SList &) = delete;
    SList &operator=(const SList &) = delete;

    constexpr SList(SList &&other) noexcept : head(other.release()) {}

    inline SList &operator=(SList &&other) noexcept {
        if (this != loia::addressof(other)) {
            reset(other.release());
        }
        return *this;
    }

    [[nodiscard]] constexpr curl_slist *get() const noexcept { return head; }

    [[nodiscard]] constexpr explicit operator bool() const noexcept { return head != nullptr; }

    [[nodiscard]] constexpr curl_slist *release() noexcept { return loia::exchange(head, nullptr); }

    inline void reset(curl_slist *next = nullptr) noexcept {
        slist_free_all(head);
        head = next;
    }

    [[nodiscard]] inline bool append(const char *text) noexcept {
        auto *next = slist_append(head, text);
        if (next == nullptr) {
            return false;
        }
        head = next;
        return true;
    }

private:
    curl_slist *head = nullptr;
};

} // namespace lighter::curl
