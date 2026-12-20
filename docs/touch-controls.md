---
title: Espframe Touch Controls
description: Use Espframe touchscreen gestures to wake the display, put the screen to sleep, and move forward or back through the Immich slideshow.
---

# Espframe Touch Controls

On the slideshow screen you can wake the display, turn it off with a timed hold, and move to the next or previous photo.

## Gestures

| Action | Gesture |
|--------|---------|
| **Wake** | Tap the screen when it's off. |
| **Sleep** | Press and hold for 3 seconds, then release. |
| **Next photo** | Tap the right third of the screen. |
| **Previous photo** | Tap the left third of the screen. |
| **Show IP address** | Tap the middle third of the screen. The frame's IP address appears at the top of the screen for 5 seconds. |

"Left" and "right" follow the **Screen: Rotation** setting, so they are always the viewer's left and right. A touch that slides more than a fingertip is not a tap and does nothing. A **›** or **‹** appears briefly at the edge you tapped, so you can see the tap was received. If the next photo is still downloading, the tap does nothing more: wait for the photo to appear, then tap again.

Going back is one photo deep: tapping the left third again returns to the photo you were on. A portrait pair comes back as a single photo. Right after boot there is no previous photo yet, and the gesture does nothing.

A tap that wakes the screen only wakes it; it never changes the photo. A hold shorter than 3 seconds does nothing.

The **Photos: Next** and **Photos: Previous** buttons in Home Assistant do the same as the taps.
