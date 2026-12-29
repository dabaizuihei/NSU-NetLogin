#pragma once
#include <wx/colour.h>
class wxWindow;

#ifdef __APPLE__
/* Make native text field transparent so the parent InputBox custom background shows
 * through, and set matching text/placeholder colors (macOS only). */
void NsuApplyNativeTextColors(wxWindow *tc, const wxColour &bg, const wxColour &fg, const wxColour &hint, bool dark);
/* Apply NSAppearance to the native top-level window so titlebar follows dark mode. */
void NsuApplyNativeWindowAppearance(wxWindow *frame, bool dark);
#else
inline void NsuApplyNativeTextColors(wxWindow *, const wxColour &, const wxColour &, const wxColour &, bool) {}
inline void NsuApplyNativeWindowAppearance(wxWindow *, bool) {}
#endif
