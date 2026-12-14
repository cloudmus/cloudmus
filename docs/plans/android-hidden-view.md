# Android: the screen's return to a playing app

While the UI is hidden Android stops its event loop, but the playback service
goes on sending changes. On return the UI applied them one after another:
track after track flashed by until the current one. A return has to show the
current state at once, and keep what the screen had (pages, scroll, typed
text).

## The scheme

- **State** (only the latest value matters). `NowPlaying` changes the most
  (position four times a second) and shows the most. While the view is hidden
  `Remote::Host` takes it off the air (`disableRemoting`), and offers it again
  on return. The replica stays the same object, its bindings hold, and it gets
  one change per property that differs. Checked on Qt 6: this works for
  objects, not for models (a republished model resets and loses the place in
  the list), so models and the other objects stay published.
- **Notices** (each one matters, for a while). `ViewModel::ViewSession` in the
  core holds the toasts of a hidden view: each lives 10 s by `CLOCK_BOOTTIME`
  (which goes on in deep sleep), equal ones become one, at most four are kept.
  What's still alive is sent when the view is back.
- **Catching up.** On return the view calls `show(serial)`; the core answers by
  setting `shownSerial`, which arrives after everything sent before. Until then,
  and until `NowPlaying` is current again, the view shows changes without
  animation and the main list doesn't follow the playing row.
- **Hidden** is `Qt::ApplicationHidden` or `Qt::ApplicationSuspended`. An
  inactive window can still be seen (split screen, the notification shade).
- A core that goes away still makes the view not ready, as before.

Rejected: merging packets in the socket (Qt Remote Objects' wire format is
private), and dropping the connection while hidden (the whole screen was
rebuilt on every return).

## Open work

- On a device (Pixel 7, 2026-11-30) the hide message got out and the catch-up
  took under 0.2 s after a minute behind the home screen. Not checked: the
  screen turned off, and a long time in the background.
- The cover of the current track comes a moment (about 0.15 s) after its title:
  it's loaded once the app is back.
- If it doesn't always: let the service tell that no screen is up (the
  `ACTION_VIEWS` binding, [`android-battery.md`](android-battery.md)), or watch
  the unsent bytes of the view's socket.
- Download progress and the other state that stays published is still buffered
  while hidden.
