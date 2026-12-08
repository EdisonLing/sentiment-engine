// SPDX-License-Identifier: GPL-2.0-or-later

// Boost.JSON built into our own programs instead of used as its DLL, which carries the paths of
// the PC it was built on and is one more file to ship. this file is the one place its source is
// compiled; every program links it through sentiment-json

#include <boost/json/src.hpp>
