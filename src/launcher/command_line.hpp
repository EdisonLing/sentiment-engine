// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

namespace sentiment::launcher {

// whether a whole command line (program name first, as GetCommandLineW gives it) is exactly the
// request to close the running launcher, however it was quoted or spaced
bool is_quit_request(const wchar_t* command_line);

} // namespace sentiment::launcher
