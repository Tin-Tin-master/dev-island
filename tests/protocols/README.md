# Test protocol

`xdg-shell.xml` is the stable XDG shell protocol from wayland-protocols 1.48.
The upstream MIT-style license and copyright notice are retained in the XML.
Only the native Wayland keyboard regression uses this client-side definition;
CMake generates its client header and protocol C source with wayland-scanner.

The test executable replaces only libwayland's listener registration with a
connected AF_UNIX socketpair transport. It runs Qt's real compositor globals,
SHM surfaces, wl_subsurfaces, XDG shell, wl_seat, wl_pointer and wl_keyboard.
The interposed listener symbols are confined to that test binary and never
linked into the application or Plasma plugin.
