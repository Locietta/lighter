module lighter.async;

import :native;
import lighter.internal.uv;
import loia.core;
import loia.text;
import loia.containers.seq;

namespace lighter::detail {

namespace {

constexpr loia::StrView k_paste_start = "\x1b[200~";
constexpr loia::StrView k_paste_end = "\x1b[201~";

struct DecodedEscape {
    TerminalKey key = TerminalKey::UNKNOWN;
    TerminalModifiers modifiers = TerminalModifiers::NONE;
    usize size = 0;
};

struct DecodedMouse {
    TerminalEvent event{.kind = TerminalEventKind::KEY, .key = TerminalKey::UNKNOWN};
    usize size = 0;
};

struct CsiParameters {
    loia::Array<i32, 2> values{};
    usize size = 0;
};

struct MouseParameters {
    loia::Array<i32, 3> values{};
};

TerminalEvent key_event(TerminalKey key, TerminalModifiers modifiers = TerminalModifiers::NONE, loia::String text = {}) {
    return TerminalEvent{.kind = TerminalEventKind::KEY, .key = key, .modifiers = modifiers, .text = loia::move(text)};
}

TerminalEvent text_event(loia::String text) { return TerminalEvent{.kind = TerminalEventKind::TEXT, .text = loia::move(text)}; }

bool csi_final(u8 byte) noexcept { return byte >= 0x40 && byte <= 0x7e; }

loia::Optional<CsiParameters> parse_csi_parameters(loia::StrView encoded) {
    CsiParameters result;
    if (encoded.empty()) return result;

    i32 value = 0;
    bool has_digit = false;
    for (const auto character : encoded) {
        if (character >= '0' && character <= '9') {
            if (value > 9999) return loia::nullopt;
            value = value * 10 + (character - '0');
            has_digit = true;
            continue;
        }
        if (character != ';' || result.size == result.values.size()) return loia::nullopt;
        result.values[result.size++] = has_digit ? value : 0;
        value = 0;
        has_digit = false;
    }
    if (result.size == result.values.size()) return loia::nullopt;
    result.values[result.size++] = has_digit ? value : 0;
    return result;
}

loia::Optional<MouseParameters> parse_mouse_parameters(loia::StrView encoded) {
    MouseParameters result;
    usize index = 0;
    i32 value = 0;
    bool has_digit = false;
    for (const auto character : encoded) {
        if (character >= '0' && character <= '9') {
            if (value > 9999) return loia::nullopt;
            value = value * 10 + (character - '0');
            has_digit = true;
            continue;
        }
        if (character != ';' || !has_digit || index >= result.values.size() - 1) return loia::nullopt;
        result.values[index++] = value;
        value = 0;
        has_digit = false;
    }
    if (!has_digit || index != result.values.size() - 1) return loia::nullopt;
    result.values[index] = value;
    return result;
}

TerminalModifiers decode_modifiers(i32 parameter) noexcept {
    if (parameter <= 1) return TerminalModifiers::NONE;
    // Xterm and Kitty encode modifiers as one plus a bit set containing
    // Shift, Alt, Control, and Super in that order.
    const auto bits = static_cast<u32>(parameter - 1);
    auto modifiers = TerminalModifiers::NONE;
    if ((bits & 1) != 0) modifiers = modifiers | TerminalModifiers::SHIFT;
    if ((bits & 2) != 0) modifiers = modifiers | TerminalModifiers::ALT;
    if ((bits & 4) != 0) modifiers = modifiers | TerminalModifiers::CONTROL;
    if ((bits & 8) != 0) modifiers = modifiers | TerminalModifiers::SUPER;
    return modifiers;
}

TerminalKey tilde_key(i32 parameter) noexcept {
    switch (parameter) {
        case 1:
        case 7: return TerminalKey::HOME;
        case 2: return TerminalKey::INSERT;
        case 3: return TerminalKey::DELETE_KEY;
        case 4:
        case 8: return TerminalKey::END;
        case 5: return TerminalKey::PAGE_UP;
        case 6: return TerminalKey::PAGE_DOWN;
        case 11: return TerminalKey::F1;
        case 12: return TerminalKey::F2;
        case 13: return TerminalKey::F3;
        case 14: return TerminalKey::F4;
        case 15: return TerminalKey::F5;
        case 17: return TerminalKey::F6;
        case 18: return TerminalKey::F7;
        case 19: return TerminalKey::F8;
        case 20: return TerminalKey::F9;
        case 21: return TerminalKey::F10;
        case 23: return TerminalKey::F11;
        case 24: return TerminalKey::F12;
        default: return TerminalKey::UNKNOWN;
    }
}

TerminalKey final_key(char final) noexcept {
    switch (final) {
        case 'A': return TerminalKey::ARROW_UP;
        case 'B': return TerminalKey::ARROW_DOWN;
        case 'C': return TerminalKey::ARROW_RIGHT;
        case 'D': return TerminalKey::ARROW_LEFT;
        case 'H': return TerminalKey::HOME;
        case 'F': return TerminalKey::END;
        case 'P': return TerminalKey::F1;
        case 'Q': return TerminalKey::F2;
        case 'R': return TerminalKey::F3;
        case 'S': return TerminalKey::F4;
        default: return TerminalKey::UNKNOWN;
    }
}

TerminalKey linux_console_function_key(char final) noexcept {
    if (final < 'A' || final > 'E') return TerminalKey::UNKNOWN;
    return static_cast<TerminalKey>(static_cast<u8>(TerminalKey::F1) + static_cast<u8>(final - 'A'));
}

TerminalModifiers decode_mouse_modifiers(i32 button) noexcept {
    auto modifiers = TerminalModifiers::NONE;
    if ((button & 4) != 0) modifiers = modifiers | TerminalModifiers::SHIFT;
    if ((button & 8) != 0) modifiers = modifiers | TerminalModifiers::ALT;
    if ((button & 16) != 0) modifiers = modifiers | TerminalModifiers::CONTROL;
    return modifiers;
}

loia::Optional<DecodedMouse> decode_sgr_mouse(loia::StrView sequence) {
    if (!sequence.starts_with("\x1b[<")) return loia::nullopt;
    usize final_offset = 3;
    while (final_offset < sequence.size() && !csi_final(static_cast<u8>(sequence[final_offset]))) ++final_offset;
    if (final_offset == sequence.size()) return loia::nullopt;

    DecodedMouse result{.size = final_offset + 1};
    const auto final = sequence[final_offset];
    if (final != 'M' && final != 'm') return result;
    const auto parameters = parse_mouse_parameters(sequence.substr(3, final_offset - 3));
    if (!parameters) return result;

    const auto button = parameters->values[0];
    const auto column = parameters->values[1];
    const auto row = parameters->values[2];
    if (column <= 0 || row <= 0) return result;

    const auto button_index = button & 3;
    const bool wheel = (button & 64) != 0;
    i32 buttons = 0;
    if (!wheel && final == 'M') {
        if (button_index == 0) buttons = 1;
        if (button_index == 1) buttons = 4;
        if (button_index == 2) buttons = 2;
    }
    i32 wheel_delta = 0;
    if (wheel && button_index < 2) wheel_delta = button_index == 0 ? 120 : -120;
    result.event = TerminalEvent{
        .kind = TerminalEventKind::MOUSE,
        .modifiers = decode_mouse_modifiers(button),
        .x = column - 1,
        .y = row - 1,
        .mouse_buttons = buttons,
        .wheel_delta = wheel_delta,
        .pressed = final == 'M' && (wheel || button_index != 3),
    };
    return result;
}

loia::Optional<DecodedEscape> decode_escape(loia::StrView sequence) {
    // The Linux virtual console uses CSI [ A through CSI [ E for F1-F5.
    if (sequence.starts_with("\x1b[[")) {
        if (sequence.size() < 4) return loia::nullopt;
        return DecodedEscape{.key = linux_console_function_key(sequence[3]), .size = 4};
    }

    const bool csi = sequence.starts_with("\x1b[");
    const bool ss3 = sequence.starts_with("\x1bO");
    if (!csi && !ss3) return loia::nullopt;
    usize final_offset = 2;
    while (final_offset < sequence.size() && !csi_final(static_cast<u8>(sequence[final_offset]))) ++final_offset;
    if (final_offset == sequence.size()) return loia::nullopt;

    DecodedEscape result{.size = final_offset + 1};
    auto parameters = parse_csi_parameters(sequence.substr(2, final_offset - 2));
    if (!parameters) return result;

    const auto final = sequence[final_offset];
    if (csi && final == '~') {
        if (parameters->size == 0 || parameters->size > 2) return result;
        result.key = tilde_key(parameters->values[0]);
    } else {
        if (parameters->size > 2 || (parameters->size != 0 && parameters->values[0] != 1)) return result;
        result.key = final_key(final);
    }
    if (parameters->size == 2) result.modifiers = decode_modifiers(parameters->values[1]);
    return result;
}

bool incomplete_escape(loia::StrView sequence) {
    if (sequence == "\x1b") return true;
    if (sequence.starts_with("\x1b[[") && sequence.size() < 4) return true;
    if (sequence.starts_with("\x1b[") || sequence.starts_with("\x1bO")) {
        for (char character : sequence.substr(2)) {
            if (csi_final(static_cast<u8>(character))) return false;
        }
        return true;
    }
    return false;
}

loia::String control_key_text(u8 byte) {
    if (byte == 0) {
        // POSIX cannot distinguish Ctrl+Space from Ctrl+@. Prefer the former,
        // which is the common interactive binding.
        return " ";
    }
    if (byte <= 0x1a) {
        return loia::String::repeated(static_cast<char>('a' + byte - 1), 1);
    }
    return loia::String::repeated(static_cast<char>(byte + 0x40), 1);
}

} // namespace

void TerminalInputDecoder::feed(loia::StrView bytes, FnRef<void(TerminalEvent)> emit) {
    input.append(bytes);
    parse(false, emit);
}

void TerminalInputDecoder::flush_escape(FnRef<void(TerminalEvent)> emit) { parse(true, emit); }

bool TerminalInputDecoder::escape_pending() const noexcept {
    return !pasting && !input.empty() && input.front() == '\x1b' && incomplete_escape(input);
}

void TerminalInputDecoder::parse(bool flush_escape, FnRef<void(TerminalEvent)> emit) {
    // Advance a view through the current batch and keep only the unfinished suffix.
    auto remaining = input.view();
    while (!remaining.empty()) {
        if (pasting) {
            const auto end = remaining.find(k_paste_end);
            if (!end) {
                const usize keep = loia::min(remaining.size(), k_paste_end.size() - 1);
                if (remaining.size() > keep) {
                    paste.append(remaining.data(), remaining.size() - keep);
                    remaining.remove_prefix(remaining.size() - keep);
                }
                break;
            }
            paste.append(remaining.data(), *end);
            remaining.remove_prefix(*end + k_paste_end.size());
            emit(TerminalEvent{.kind = TerminalEventKind::PASTE, .text = loia::exchange(paste, {})});
            pasting = false;
            continue;
        }

        if (remaining.starts_with(k_paste_start)) {
            remaining.remove_prefix(k_paste_start.size());
            paste.clear();
            pasting = true;
            continue;
        }
        if (remaining.starts_with("\x1b[I")) {
            remaining.remove_prefix(3);
            emit(TerminalEvent{.kind = TerminalEventKind::FOCUS, .focused = true});
            continue;
        }
        if (remaining.starts_with("\x1b[O")) {
            remaining.remove_prefix(3);
            emit(TerminalEvent{.kind = TerminalEventKind::FOCUS, .focused = false});
            continue;
        }
        if (remaining.starts_with("\x1b[<")) {
            if (auto decoded = decode_sgr_mouse(remaining)) {
                remaining.remove_prefix(decoded->size);
                emit(loia::move(decoded->event));
                continue;
            }
            if (!flush_escape) break;
        }
        if (remaining.front() == '\x1b') {
            if (auto decoded = decode_escape(remaining)) {
                remaining.remove_prefix(decoded->size);
                emit(key_event(decoded->key, decoded->modifiers));
                continue;
            }
            if (!flush_escape && incomplete_escape(remaining)) {
                break;
            }
            remaining.remove_prefix(1);
            emit(key_event(TerminalKey::ESCAPE));
            continue;
        }

        const auto byte = static_cast<u8>(remaining.front());
        if (byte == '\r') {
            remaining.remove_prefix(1);
            emit(key_event(TerminalKey::ENTER));
            continue;
        }
        if (byte == '\n') {
            remaining.remove_prefix(1);
            emit(key_event(TerminalKey::CHARACTER, TerminalModifiers::CONTROL, "j"));
            continue;
        }
        if (byte == 0x7f || byte == 0x08) {
            remaining.remove_prefix(1);
            emit(key_event(TerminalKey::BACKSPACE));
            continue;
        }
        if (byte == '\t') {
            remaining.remove_prefix(1);
            emit(key_event(TerminalKey::TAB));
            continue;
        }
        if (byte < 0x20) {
            remaining.remove_prefix(1);
            emit(key_event(TerminalKey::CHARACTER, TerminalModifiers::CONTROL, control_key_text(byte)));
            continue;
        }

        usize end = 0;
        while (end < remaining.size()) {
            const auto current = static_cast<u8>(remaining[end]);
            if (current == 0x1b || current < 0x20 || current == 0x7f) {
                break;
            }
            ++end;
        }
        // Only a run that reaches the end of the buffered input can still be
        // completed by a later feed(). A run cut short by a control byte or
        // ESC is final: emit all of it, so a truncated sequence such as
        // "\xC3\r" becomes U+FFFD instead of blocking the input forever.
        const auto run = remaining.substr(0, end);
        const auto complete = end < remaining.size() ? end : encoding::utf8::complete_prefix_len(run);
        if (complete == 0) {
            break;
        }
        auto text = encoding::utf8::sanitize(remaining.substr(0, complete));
        remaining.remove_prefix(complete);
        emit(text_event(loia::move(text)));
    }
    input.assign(remaining);
}

} // namespace lighter::detail
