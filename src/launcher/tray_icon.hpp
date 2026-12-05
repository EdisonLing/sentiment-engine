// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <functional>
#include <string>
#include <vector>

namespace sentiment::launcher {

// one line of the tray menu; one without a label is a separator
struct MenuItem {
    std::wstring label;
    std::function<void()> chosen;
    bool checked = false;
    // the lines of a submenu; a line with any opens it instead of being chosen
    std::vector<MenuItem> children{};
};

// what colour the dot in the notification area is
enum class IconColour {
    // clipping or recording
    red,
    // the dark half of the flash while recording
    dim_red,
    // the engine is running but paused
    grey,
    // the engine isn't there: stopped, starting or restarting
    dark_grey,
};

// the icon in the notification area and the hidden window behind it. it belongs to the thread
// that made it, which must run a message loop
class TrayIcon {
public:
    struct Callbacks {
        // the lines of the menu, asked for each time it opens
        std::function<std::vector<MenuItem>()> menu;
        // called on the timer, about ten times a second
        std::function<void()> tick;
        // asked to close: by quit_running_launcher, or Windows ending the session. for the end of
        // a session the process goes as soon as this returns
        std::function<void(bool session_ending)> close;
        // an exception from one of the others or from a menu line, which must not reach Windows;
        // may be left empty
        std::function<void(const std::string& what)> failed;
    };

    // shows the icon; window_name tells one build's launcher from another's. throws
    // std::runtime_error if the window can't be made
    TrayIcon(std::wstring window_name, Callbacks callbacks);

    // removes the icon
    ~TrayIcon();

    TrayIcon(const TrayIcon&) = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    // the text shown when the mouse rests on the icon
    void set_tooltip(const std::wstring& text);

    // changes the colour of the icon; it starts dark grey
    void set_colour(IconColour colour);

    // shows a Windows notification from the icon
    void notify(const std::wstring& text);

    // the Windows handle (an HWND), for tests
    void* native_handle() const { return window_; }

private:
    // handles the window's messages
    struct Messages;

    // puts the icon in the notification area, again after Explorer restarts
    void add_icon();

    // opens the menu at the mouse and runs the chosen line
    void show_menu();

    // runs call, passing anything it throws to failed
    template <typename Call>
    void guarded(Call&& call) noexcept;

    Callbacks callbacks_;
    std::wstring tooltip_ = L"Sentiment";
    void* window_ = nullptr;
    void* icon_ = nullptr;
    IconColour colour_ = IconColour::dark_grey;
};

// asks the launcher with this window name to close; false if none is running
bool quit_running_launcher(const std::wstring& window_name);

} // namespace sentiment::launcher
