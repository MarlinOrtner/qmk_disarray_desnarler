#pragma once

// Give host OS time to see modifier + key taps (default is 0, which can
// cause short combos such as LGUI+VolumeMute / LCTL+W to be missed).
#define TAP_CODE_DELAY 10
