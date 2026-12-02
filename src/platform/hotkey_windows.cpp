// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/hotkey.hpp"

#include <windows.h>

#include <cctype>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace sentiment::platform {

namespace {

// the key a name stands for in a hotkey text
struct NamedKey {
    const char* name;
    std::uint32_t key;
};

constexpr NamedKey kNamedKeys[] = {
    {"space", VK_SPACE},   {"enter", VK_RETURN}, {"tab", VK_TAB},        {"escape", VK_ESCAPE},
    {"esc", VK_ESCAPE},    {"insert", VK_INSERT}, {"delete", VK_DELETE}, {"home", VK_HOME},
    {"end", VK_END},       {"pageup", VK_PRIOR}, {"pagedown", VK_NEXT},  {"up", VK_UP},
    {"down", VK_DOWN},     {"left", VK_LEFT},    {"right", VK_RIGHT},    {"printscreen", VK_SNAPSHOT},
};

// the text without the spaces around it, in lower case
std::string clean(std::string_view text)
{
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(text[begin]))) {
        ++begin;
    }
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1]))) {
        --end;
    }
    std::string result{text.substr(begin, end - begin)};
    for (char& c : result) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return result;
}

// the modifier flag a word stands for, or 0 if it is not a modifier
std::uint32_t modifier_flag(const std::string& word)
{
    if (word == "ctrl" || word == "control") {
        return Hotkey::kControl;
    }
    if (word == "alt") {
        return Hotkey::kAlt;
    }
    if (word == "shift") {
        return Hotkey::kShift;
    }
    if (word == "win") {
        return Hotkey::kWindows;
    }
    return 0;
}

// the virtual-key code of a key word, or 0 if it names no key
std::uint32_t key_code(const std::string& word)
{
    if (word.size() == 1 && word[0] >= 'a' && word[0] <= 'z') {
        return static_cast<std::uint32_t>('A' + (word[0] - 'a'));
    }
    if (word.size() == 1 && word[0] >= '0' && word[0] <= '9') {
        return static_cast<std::uint32_t>(word[0]);
    }
    if (word.size() >= 2 && word.size() <= 3 && word[0] == 'f') {
        const std::string digits = word.substr(1);
        if (digits.find_first_not_of("0123456789") == std::string::npos && digits[0] != '0') {
            const int number = std::stoi(digits);
            if (number >= 1 && number <= 24) {
                return static_cast<std::uint32_t>(VK_F1 + number - 1);
            }
        }
    }
    for (const NamedKey& named : kNamedKeys) {
        if (word == named.name) {
            return named.key;
        }
    }
    return 0;
}

// the modifier flags in the form RegisterHotKey takes, without repeats while the key is held
UINT windows_modifiers(std::uint32_t modifiers)
{
    UINT result = MOD_NOREPEAT;
    result |= (modifiers & Hotkey::kAlt) ? MOD_ALT : 0;
    result |= (modifiers & Hotkey::kControl) ? MOD_CONTROL : 0;
    result |= (modifiers & Hotkey::kShift) ? MOD_SHIFT : 0;
    result |= (modifiers & Hotkey::kWindows) ? MOD_WIN : 0;
    return result;
}

// the words of the text between the + signs, each cleaned; throws if a word is missing
std::vector<std::string> split_words(std::string_view text)
{
    std::vector<std::string> words;
    std::size_t start = 0;
    for (;;) {
        const std::size_t plus = text.find('+', start);
        const std::string word = clean(text.substr(start, plus == std::string_view::npos ? plus : plus - start));
        if (word.empty()) {
            throw std::invalid_argument{"the hotkey \"" + std::string{text} + "\" has an empty part around a +"};
        }
        words.push_back(word);
        if (plus == std::string_view::npos) {
            return words;
        }
        start = plus + 1;
    }
}

// what the message of a failed RegisterHotKey says to the user
std::string registration_failure(DWORD error)
{
    if (error == ERROR_HOTKEY_ALREADY_REGISTERED) {
        return "another program already uses that key combination";
    }
    return "Windows refused it (error " + std::to_string(error) + ")";
}

} // namespace

// each word is a modifier or a key; the first problem found is reported
Hotkey parse_hotkey(std::string_view text)
{
    Hotkey hotkey;
    for (const std::string& word : split_words(text)) {
        if (const std::uint32_t flag = modifier_flag(word)) {
            if (hotkey.modifiers & flag) {
                throw std::invalid_argument{"the hotkey names the modifier \"" + word + "\" twice"};
            }
            hotkey.modifiers |= flag;
        } else if (const std::uint32_t key = key_code(word)) {
            if (hotkey.key != 0) {
                throw std::invalid_argument{"the hotkey names more than one key (\"" + word + "\")"};
            }
            hotkey.key = key;
        } else {
            throw std::invalid_argument{"\"" + word + "\" is not a modifier (ctrl, alt, shift, win) or a key"};
        }
    }
    if (hotkey.key == 0) {
        throw std::invalid_argument{"the hotkey has no key, only modifiers"};
    }
    if (hotkey.modifiers == 0) {
        throw std::invalid_argument{"the hotkey needs a modifier (ctrl, alt, shift or win), or it would take the key from every program"};
    }
    return hotkey;
}

// the thread registers, since a hotkey belongs to the thread that registered it; this waits for
// how that went
GlobalHotkey::GlobalHotkey(const Hotkey& hotkey, std::function<void()> on_pressed)
    : on_pressed_{std::move(on_pressed)}
    , thread_{[this, hotkey] { run(hotkey); }}
{
    std::unique_lock lock{mutex_};
    registered_.wait(lock, [this] { return done_; });
    if (!error_.empty()) {
        lock.unlock();
        thread_.join();
        throw std::runtime_error{error_};
    }
}

// the quit message ends the thread's loop, which unregisters the hotkey
GlobalHotkey::~GlobalHotkey()
{
    if (thread_.joinable()) {
        ::PostThreadMessageW(thread_id_, WM_QUIT, 0, 0);
        thread_.join();
    }
}

// registers, reports, then handles WM_HOTKEY messages until WM_QUIT
void GlobalHotkey::run(const Hotkey& hotkey)
{
    // makes sure the thread has a message queue before the constructor may send it a message
    MSG message;
    ::PeekMessageW(&message, nullptr, WM_USER, WM_USER, PM_NOREMOVE);

    constexpr int kHotkeyId = 1;
    const bool registered = ::RegisterHotKey(nullptr, kHotkeyId, windows_modifiers(hotkey.modifiers), hotkey.key) != 0;
    const DWORD error = registered ? 0 : ::GetLastError();
    {
        const std::lock_guard lock{mutex_};
        thread_id_ = ::GetCurrentThreadId();
        if (!registered) {
            error_ = registration_failure(error);
        }
        done_ = true;
    }
    registered_.notify_all();
    if (!registered) {
        return;
    }

    while (::GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (message.message == WM_HOTKEY && message.wParam == kHotkeyId) {
            try {
                on_pressed_();
            } catch (...) {
                // a failing function must not end the thread that every later press depends on
            }
        }
    }
    ::UnregisterHotKey(nullptr, kHotkeyId);
}

} // namespace sentiment::platform
