#include "macos_style.h"
#include <wx/window.h>
#import <Cocoa/Cocoa.h>

static NSColor *NsColorFromWx(const wxColour &c) {
    return [NSColor colorWithCalibratedRed:(c.Red() / 255.0)
                                     green:(c.Green() / 255.0)
                                      blue:(c.Blue() / 255.0)
                                     alpha:1.0];
}

static void ApplyAppearanceTree(NSView *view, NSAppearance *ap) {
    if (!view) return;
    [view setAppearance:ap];
    for (NSView *sub in [view subviews]) ApplyAppearanceTree(sub, ap);
}

static void MakeTextViewsTransparent(NSView *view, const wxColour &fg, const wxColour &hint) {
    if (!view) return;
    if ([view isKindOfClass:[NSTextField class]]) {
        NSTextField *tf = (NSTextField *)view;
        [tf setDrawsBackground:NO];
        [tf setBackgroundColor:[NSColor clearColor]];
        [tf setTextColor:NsColorFromWx(fg)];
        NSString *ph = [tf placeholderString];
        if (ph && ph.length > 0) {
            NSFont *f = [tf font] ? [tf font] : [NSFont systemFontOfSize:13.0];
            NSDictionary *attrs = @{ NSForegroundColorAttributeName: NsColorFromWx(hint), NSFontAttributeName: f };
            [tf setPlaceholderAttributedString:[[[NSAttributedString alloc] initWithString:ph attributes:attrs] autorelease]];
        }
    } else if ([view isKindOfClass:[NSTextView class]]) {
        NSTextView *tv = (NSTextView *)view;
        [tv setDrawsBackground:NO];
        [tv setBackgroundColor:[NSColor clearColor]];
        [tv setTextColor:NsColorFromWx(fg)];
    } else if ([view isKindOfClass:[NSScrollView class]]) {
        NSScrollView *sv = (NSScrollView *)view;
        [sv setDrawsBackground:NO];
        [sv setBackgroundColor:[NSColor clearColor]];
    }
    for (NSView *sub in [view subviews]) MakeTextViewsTransparent(sub, fg, hint);
}

void NsuApplyNativeTextColors(wxWindow *tc, const wxColour &, const wxColour &fg, const wxColour &hint, bool dark) {
    if (!tc || !tc->GetHandle()) return;
    NSView *v = reinterpret_cast<NSView *>(tc->GetHandle());
    NSAppearance *ap = dark ? [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua]
                            : [NSAppearance appearanceNamed:NSAppearanceNameAqua];
    ApplyAppearanceTree(v, ap);
    MakeTextViewsTransparent(v, fg, hint);
    [v setNeedsDisplay:YES];
}

void NsuApplyNativeWindowAppearance(wxWindow *frame, bool dark) {
    if (!frame || !frame->GetHandle()) return;
    NSView *v = reinterpret_cast<NSView *>(frame->GetHandle());
    NSWindow *w = [v window];
    if (w) {
        w.appearance = dark ? [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua]
                            : [NSAppearance appearanceNamed:NSAppearanceNameAqua];
    }
}
