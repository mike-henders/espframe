#pragma once

#include <cstdlib>

// Slideshow tap navigation: a single tap on the left third of the screen
// shows the previous photo, one on the right third the next photo, and one
// in the middle third shows the frame's IP address. Thirds are in LVGL's
// rotated (logical) coordinates, so "left" is the viewer's left in every
// screen rotation.
//
// Single taps replaced double taps: the main loop blocks for 0.4-0.8 s on each
// Immich search, and a double tap whose two taps straddle that block arrived
// too far apart to count. A single tap is only handled late, never lost.
//
// A touch that moved more than TAP_MAX_MOVE_PX between press and release is a
// swipe (for example the swipe down that opens the Photo Source menu), not a
// tap, and does nothing.
static constexpr int TAP_MAX_MOVE_PX = 40;

enum TapAction : int {
  TAP_ACTION_NONE = 0,
  TAP_ACTION_NEXT = 1,
  TAP_ACTION_PREVIOUS = 2,
  TAP_ACTION_SHOW_IP = 3,
};

inline TapAction tap_action_for_x(int x, int layout_width) {
  if (layout_width <= 0) return TAP_ACTION_NONE;
  if (x < layout_width / 3) return TAP_ACTION_PREVIOUS;
  if (x >= layout_width - layout_width / 3) return TAP_ACTION_NEXT;
  return TAP_ACTION_SHOW_IP;
}

inline bool tap_moved(int press_x, int press_y, int release_x, int release_y) {
  return std::abs(release_x - press_x) > TAP_MAX_MOVE_PX ||
         std::abs(release_y - press_y) > TAP_MAX_MOVE_PX;
}

inline TapAction tap_action(int press_x, int press_y, int release_x, int release_y,
                            int layout_width) {
  if (tap_moved(press_x, press_y, release_x, release_y)) return TAP_ACTION_NONE;
  return tap_action_for_x(release_x, layout_width);
}
