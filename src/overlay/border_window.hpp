// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "overlay/border_animation.hpp"

#include <array>

namespace sentiment::overlay {

// performance rule: nothing here may cost anything while animations are off or between plays: no
// window, no timer, no work until play() or slide(); and while playing as little as possible. see
// border_animation.hpp
//
// the start animation on the screen: a white line with a dark edge, as four thin windows that are
// moved and resized, so no screen-sized picture is ever drawn. like the indicator they let input
// through, never take the focus and are left out of captures (unless capturable). nothing exists until the first
// play() and no timer runs between plays. it belongs to the thread that made it, which must run a
// message loop
class BorderWindow {
public:
    // capturable lets screen captures see the lines, instead of leaving them out
    explicit BorderWindow(bool capturable = false)
        : capturable_{capturable}
    {
    }

    // destroys the windows
    ~BorderWindow();

    BorderWindow(const BorderWindow&) = delete;
    BorderWindow& operator=(const BorderWindow&) = delete;

    // plays once around this monitor, driving itself from the message loop. does nothing if
    // Windows refuses the windows: it is only decoration
    void play(const ScreenRect& monitor, double scale, const BorderPlan& plan);

    // glides the border from one monitor to another, as the recorded display changes. like play()
    void slide(const ScreenRect& from, const ScreenRect& to, double scale);

    // whether a play is under way
    bool playing() const { return playing_; }

    // the Windows handle (an HWND) of an edge, nullptr before the first play(), for tests
    void* native_handle(Edge edge) const { return windows_[static_cast<std::size_t>(edge)]; }

private:
    // receives the windows' messages
    struct Messages;

    // creates the four windows if there are none; false if Windows refuses
    bool create_windows();

    // moves the windows to where the animation is now, and ends the play when it is over
    void step();

    // puts one window on its place; a window that hasn't moved is left alone, and one with no size
    // is hidden
    void place(Edge edge, const ScreenRect& rect);

    // sets the line widths for a monitor scale
    void set_widths(double scale);

    // hides the windows and stops the timer
    void finish();

    // fills one window: the line along the monitor's edge, the dark edge inside it
    void paint(void* window) const;

    BorderAnimation animation_;
    BorderSlide slide_;
    bool sliding_ = false;
    ScreenRect monitor_;
    int line_ = 0;
    int shade_ = 0;
    bool mirrored_ = false;
    bool capturable_ = false;
    bool playing_ = false;
    std::array<void*, 4> windows_{};
    // where each window was last put, so one that hasn't moved is left alone
    std::array<ScreenRect, 4> placed_{};
};

} // namespace sentiment::overlay
