#include "widgets.h"
#include "macos_style.h"
#include <algorithm>
#include <cmath>
#include <wx/graphics.h>
#include <wx/display.h>
#include <wx/popupwin.h>
#include <wx/timer.h>
#ifdef __linux__
#include <gtk/gtk.h>
#endif

wxDEFINE_EVENT(EVT_NSU_SWITCH, wxCommandEvent);
wxDEFINE_EVENT(EVT_NSU_SEGMENT, wxCommandEvent);

UiPalette MakeUiPalette(bool dark) {
    UiPalette p;
    p.dark = dark;
    if (dark) {
        p.window = wxColour(15, 20, 28);
        p.card = wxColour(24, 32, 45);
        p.card_alt = wxColour(31, 41, 57);
        p.border = wxColour(46, 59, 79);
        p.text = wxColour(237, 242, 250);
        p.muted = wxColour(154, 168, 188);
        p.faint = wxColour(116, 130, 150);
        p.accent = wxColour(59, 130, 246);
        p.accent_hover = wxColour(96, 165, 250);
        p.accent_soft = wxColour(28, 53, 92);
        p.accent_text = wxColour(255, 255, 255);
        p.success = wxColour(52, 211, 153);
        p.success_soft = wxColour(20, 56, 47);
        p.danger = wxColour(248, 113, 113);
        p.warning = wxColour(251, 191, 36);
        p.input_bg = wxColour(15, 22, 33);
        p.switch_off = wxColour(63, 76, 96);
        p.knob = wxColour(243, 246, 252);
    } else {
        p.window = wxColour(243, 246, 250);
        p.card = wxColour(255, 255, 255);
        p.card_alt = wxColour(247, 249, 252);
        p.border = wxColour(222, 228, 237);
        p.text = wxColour(16, 24, 40);
        p.muted = wxColour(100, 116, 139);
        p.faint = wxColour(148, 163, 184);
        p.accent = wxColour(37, 99, 235);
        p.accent_hover = wxColour(29, 78, 216);
        p.accent_soft = wxColour(219, 234, 254);
        p.accent_text = wxColour(255, 255, 255);
        p.success = wxColour(22, 163, 74);
        p.success_soft = wxColour(220, 252, 231);
        p.danger = wxColour(220, 38, 38);
        p.warning = wxColour(202, 138, 4);
        p.input_bg = wxColour(255, 255, 255);
        p.switch_off = wxColour(203, 213, 225);
        p.knob = wxColour(255, 255, 255);
    }
    return p;
}

static wxFont BoldFont(const wxWindow *w, int delta = 0) {
    wxFont f = w->GetFont();
    if (delta != 0) f.SetPointSize(f.GetPointSize() + delta);
    f.SetWeight(wxFONTWEIGHT_BOLD);
    return f;
}

static wxFont RegularFont(const wxWindow *w, int delta = 0) {
    wxFont f = w->GetFont();
    if (delta != 0) f.SetPointSize(f.GetPointSize() + delta);
    f.SetWeight(wxFONTWEIGHT_NORMAL);
    return f;
}

/* ------------------------------------------------------------------- UiLabel */

UiLabel::UiLabel(wxWindow *parent, wxWindowID id, const wxString &text, int align)
    : wxPanel(parent, id, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE),
      label_(text),
      align_(align) {
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    Bind(wxEVT_PAINT, &UiLabel::OnPaint, this);
}

wxArrayString UiLabel::WrappedLines(int width_px) const {
    wxArrayString lines;
    if (width_px <= 0) {
        lines.Add(label_);
        return lines;
    }
    wxClientDC dc(const_cast<UiLabel *>(this));
    dc.SetFont(GetFont());
    wxString cur;
    for (size_t i = 0; i < label_.size(); ++i) {
        wxChar ch = label_[i];
        if (ch == '\n') { lines.Add(cur); cur.clear(); continue; }
        wxString next = cur + ch;
        if (!cur.IsEmpty() && dc.GetTextExtent(next).x > width_px) {
            lines.Add(cur);
            cur = ch;
        } else {
            cur = next;
        }
    }
    if (!cur.IsEmpty() || lines.IsEmpty()) lines.Add(cur);
    return lines;
}

wxSize UiLabel::DoGetBestSize() const {
    wxArrayString lines = WrappedLines(wrap_width_ > 0 ? wrap_width_ - 4 : 0);
    wxClientDC dc(const_cast<UiLabel *>(this));
    dc.SetFont(GetFont());
    int w = 0;
    for (const auto &ln : lines) w = std::max(w, dc.GetTextExtent(ln).x);
    int lh = std::max(dc.GetTextExtent("Ag").y, FromDIP(17));
    int total_h = static_cast<int>(lines.size()) * (lh + FromDIP(2)) - FromDIP(2);
    return wxSize(wrap_width_ > 0 ? wrap_width_ : w, std::max(total_h, FromDIP(20)));
}

void UiLabel::OnPaint(wxPaintEvent &) {
    wxPaintDC dc(this);
    dc.SetBackground(wxBrush(bg_));
    dc.Clear();
    dc.SetFont(GetFont());
    dc.SetTextForeground(fg_);
    wxSize sz = GetClientSize();
    wxArrayString lines = WrappedLines(wrap_width_ > 0 ? sz.x : 0);
    int lh = std::max(dc.GetTextExtent("Ag").y, FromDIP(17));
    int line_h = lh + FromDIP(2);
    int total_h = static_cast<int>(lines.size()) * line_h - FromDIP(2);
    int y = std::max(0, (sz.y - total_h) / 2);
    for (const auto &ln : lines) {
        int tw = dc.GetTextExtent(ln).x;
        int x = 0;
        if (align_ & wxALIGN_RIGHT) x = sz.x - tw;
        else if (align_ & wxALIGN_CENTRE_HORIZONTAL || align_ & wxALIGN_CENTER_HORIZONTAL) x = (sz.x - tw) / 2;
        dc.DrawText(ln, x, y);
        y += line_h;
    }
}

/* ------------------------------------------------------------------ CardPanel */

CardPanel::CardPanel(wxWindow *parent)
    : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE) {
    pal_ = MakeUiPalette(false);
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetBackgroundColour(pal_.card);
    Bind(wxEVT_PAINT, &CardPanel::OnPaint, this);
}

void CardPanel::ApplyPalette(const UiPalette &pal) {
    pal_ = pal;
    SetBackgroundColour(pal.card);
    Refresh();
}

void CardPanel::OnPaint(wxPaintEvent &) {
    wxPaintDC dc(this);
    wxSize sz = GetClientSize();
    dc.SetBackground(wxBrush(pal_.window));
    dc.Clear();
    dc.SetPen(wxPen(pal_.border, FromDIP(1)));
    dc.SetBrush(wxBrush(pal_.card));
    dc.DrawRoundedRectangle(1, 1, sz.x - 2, sz.y - 2, FromDIP(12));
}

/* ----------------------------------------------------------------- SwitchCtrl */

SwitchCtrl::SwitchCtrl(wxWindow *parent, wxWindowID id)
    : wxControl(parent, id, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE) {
    pal_ = MakeUiPalette(false);
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetCursor(wxCursor(wxCURSOR_HAND));
    SetMinSize(FromDIP(wxSize(48, 28)));
    Bind(wxEVT_PAINT, &SwitchCtrl::OnPaint, this);
    Bind(wxEVT_LEFT_UP, &SwitchCtrl::OnClick, this);
    Bind(wxEVT_KEY_DOWN, &SwitchCtrl::OnKey, this);
    Bind(wxEVT_ENTER_WINDOW, &SwitchCtrl::OnMouseEvent, this);
    Bind(wxEVT_LEAVE_WINDOW, &SwitchCtrl::OnMouseEvent, this);
}

wxSize SwitchCtrl::DoGetBestSize() const {
    return FromDIP(wxSize(48, 28));
}

void SwitchCtrl::SetPaletteColors(const UiPalette &pal) {
    pal_ = pal;
    Refresh();
}

void SwitchCtrl::SetValue(bool on) {
    if (value_ == on) return;
    value_ = on;
    Refresh();
}

void SwitchCtrl::OnPaint(wxPaintEvent &) {
    wxPaintDC dc(this);
    dc.SetBackground(wxBrush(GetParent() ? GetParent()->GetBackgroundColour() : pal_.card));
    dc.Clear();
    const int cw = GetClientSize().x;
    const int ch = GetClientSize().y;
    const int tw_dip = FromDIP(44);
    const int th_dip = FromDIP(22);
    const int left_dip = (cw - tw_dip) / 2;
    const int top_dip = (ch - th_dip) / 2;
    const double tx = static_cast<double>(left_dip);
    const double ty = static_cast<double>(top_dip);
    const double tw = static_cast<double>(tw_dip);
    const double th = static_cast<double>(th_dip);
    const double inset = static_cast<double>(FromDIP(3));
    const double kd = th - 2.0 * inset;
    const double kr = kd * 0.5;
    const wxColour track = IsEnabled() ? (value_ ? pal_.accent : pal_.switch_off)
                                       : pal_.border;

    wxGraphicsContext *gc = wxGraphicsContext::Create(dc);
    if (!gc) return;

    /* 悬停外框：四边等宽 2 DIP、与轨道严格同心，实心填充垫底避免描边相位偏移 */
    if (hover_ && IsEnabled()) {
        const double d = static_cast<double>(FromDIP(2));
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->SetBrush(wxBrush(wxColour(value_ ? pal_.accent_hover : pal_.muted)));
        gc->DrawRoundedRectangle(tx - d, ty - d, tw + 2.0 * d, th + 2.0 * d, (th + 2.0 * d) * 0.5);
    }

    gc->SetPen(*wxTRANSPARENT_PEN);
    gc->SetBrush(wxBrush(track));
    gc->DrawRoundedRectangle(tx, ty, tw, th, th * 0.5);

    const double kx = value_ ? (tx + tw - inset - kr) : (tx + inset + kr);
    gc->SetPen(*wxTRANSPARENT_PEN);
    gc->SetBrush(wxBrush(pal_.knob));
    gc->DrawEllipse(kx - kr, ty + th * 0.5 - kr, kd, kd);

    delete gc;
}

void SwitchCtrl::OnClick(wxMouseEvent &evt) {
    (void)evt;
    if (!IsEnabled()) return;
    value_ = !value_;
    Refresh();
    wxCommandEvent cmd(EVT_NSU_SWITCH, GetId());
    cmd.SetInt(value_ ? 1 : 0);
    cmd.SetEventObject(this);
    /* Deliver synchronously so handlers update backing state before any timer/status refresh runs. */
    GetParent()->ProcessWindowEvent(cmd);
}

void SwitchCtrl::OnKey(wxKeyEvent &evt) {
    if (IsEnabled() && (evt.GetKeyCode() == WXK_SPACE || evt.GetKeyCode() == WXK_RETURN)) {
        wxMouseEvent fake;
        OnClick(fake);
        return;
    }
    evt.Skip();
}

void SwitchCtrl::OnMouseEvent(wxMouseEvent &evt) {
    hover_ = evt.GetEventType() == wxEVT_ENTER_WINDOW;
    Refresh();
    evt.Skip();
}

/* -------------------------------------------------------------- SegmentedCtrl */

SegmentedCtrl::SegmentedCtrl(wxWindow *parent, wxWindowID id, const wxArrayString &items,
                             int item_width_dip)
    : wxPanel(parent, id, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE),
      items_(items),
      item_width_dip_(item_width_dip) {
    pal_ = MakeUiPalette(false);
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetCursor(wxCursor(wxCURSOR_HAND));
    Bind(wxEVT_PAINT, &SegmentedCtrl::OnPaint, this);
    Bind(wxEVT_LEFT_UP, &SegmentedCtrl::OnClick, this);
    Bind(wxEVT_MOTION, &SegmentedCtrl::OnMouseMove, this);
    Bind(wxEVT_LEAVE_WINDOW, &SegmentedCtrl::OnLeave, this);
}

wxSize SegmentedCtrl::DoGetBestSize() const {
    return FromDIP(wxSize(item_width_dip_ * static_cast<int>(items_.GetCount()), 34));
}

void SegmentedCtrl::SetPaletteColors(const UiPalette &pal) {
    pal_ = pal;
    SetBackgroundColour(pal.input_bg);
    Refresh();
}

void SegmentedCtrl::SetSelection(int sel) {
    if (sel < 0 || sel >= static_cast<int>(items_.GetCount())) return;
    if (selection_ == sel) return;
    selection_ = sel;
    Refresh();
}

void SegmentedCtrl::SetItems(const wxArrayString &items) {
    items_ = items;
    if (items_.IsEmpty()) selection_ = 0;
    else if (selection_ >= static_cast<int>(items_.size())) selection_ = static_cast<int>(items_.size()) - 1;
    InvalidateBestSize();
    Refresh();
}


void SegmentedCtrl::OnPaint(wxPaintEvent &) {
    wxPaintDC dc(this);
    wxSize sz = GetClientSize();
    int n = static_cast<int>(items_.GetCount());
    if (n <= 0) return;
    dc.SetBackground(wxBrush(pal_.card));
    dc.Clear();
    dc.SetPen(wxPen(pal_.border, FromDIP(1)));
    dc.SetBrush(wxBrush(pal_.input_bg));
    dc.DrawRoundedRectangle(0, 0, sz.x, sz.y, FromDIP(9));

    int seg_w = sz.x / n;
    for (int i = 0; i < n; ++i) {
        int x = i * seg_w;
        if (i == selection_) {
            dc.SetPen(wxPen(pal_.accent, 0));
            dc.SetBrush(wxBrush(pal_.accent));
            dc.DrawRoundedRectangle(x + FromDIP(2), FromDIP(2), seg_w - FromDIP(4), sz.y - FromDIP(4),
                                    FromDIP(7));
        } else if (i == hover_index_ && IsEnabled()) {
            dc.SetPen(*wxTRANSPARENT_PEN);
            dc.SetBrush(wxBrush(pal_.card_alt));
            dc.DrawRoundedRectangle(x + FromDIP(2), FromDIP(2), seg_w - FromDIP(4), sz.y - FromDIP(4),
                                    FromDIP(7));
        }
        dc.SetFont(i == selection_ ? BoldFont(this) : RegularFont(this));
        dc.SetTextForeground(i == selection_ ? pal_.accent_text : pal_.text);
        dc.DrawLabel(items_[i], wxRect(x, 0, seg_w, sz.y), wxALIGN_CENTER);
    }
}

void SegmentedCtrl::OnClick(wxMouseEvent &evt) {
    if (!IsEnabled() || items_.IsEmpty()) return;
    wxSize sz = GetClientSize();
    int n = static_cast<int>(items_.GetCount());
    int idx = static_cast<int>(evt.GetX()) * n / std::max(1, sz.x);
    if (idx < 0 || idx >= n) return;
    selection_ = idx;
    Refresh();
    wxCommandEvent cmd(EVT_NSU_SEGMENT, GetId());
    cmd.SetInt(idx);
    cmd.SetEventObject(this);
    wxPostEvent(GetParent(), cmd);
}

void SegmentedCtrl::OnMouseMove(wxMouseEvent &evt) {
    int n = static_cast<int>(items_.GetCount());
    wxSize sz = GetClientSize();
    int idx = n > 0 ? static_cast<int>(evt.GetX()) * n / std::max(1, sz.x) : -1;
    if (idx < 0 || idx >= n) idx = -1;
    if (hover_index_ != idx) {
        hover_index_ = idx;
        Refresh();
    }
}

void SegmentedCtrl::OnLeave(wxMouseEvent &evt) {
    (void)evt;
    hover_index_ = -1;
    Refresh();
}

/* -------------------------------------------------------------- ModernButton */

ModernButton::ModernButton(wxWindow *parent, wxWindowID id, const wxString &label, Kind kind,
                           int height_dip)
    : wxPanel(parent, id, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE),
      kind_(kind),
      height_dip_(height_dip) {
    SetLabel(label);
    pal_ = MakeUiPalette(false);
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetCursor(wxCursor(wxCURSOR_HAND));
    Bind(wxEVT_PAINT, &ModernButton::OnPaint, this);
    Bind(wxEVT_LEFT_DOWN, &ModernButton::OnLeftDown, this);
    Bind(wxEVT_LEFT_UP, &ModernButton::OnLeftUp, this);
    Bind(wxEVT_LEAVE_WINDOW, &ModernButton::OnLeave, this);
    Bind(wxEVT_ENTER_WINDOW, &ModernButton::OnEnter, this);
}

bool ModernButton::Enable(bool enable) {
    bool changed = (IsEnabled() != enable);
    bool ok = wxPanel::Enable(enable);
    if (changed || !enable) {
        if (!enable) { hover_ = false; pressed_ = false; }
        SetCursor(wxCursor(enable ? wxCURSOR_HAND : wxCURSOR_ARROW));
        Refresh();
        Update();
    }
    return ok;
}

wxSize ModernButton::DoGetBestSize() const {
    wxClientDC dc(const_cast<ModernButton *>(this));
    dc.SetFont(BoldFont(this));
    wxSize text = dc.GetTextExtent(GetLabel());
    int pad = kind_ == Ghost ? FromDIP(14) : FromDIP(20);
    return wxSize(text.x + 2 * pad, FromDIP(height_dip_));
}

void ModernButton::OnPaint(wxPaintEvent &) {
    wxPaintDC dc(this);
    wxSize sz = GetClientSize();
    wxColour bg, fg, border = pal_.border;
    bool enabled = IsEnabled();
    if (kind_ == Primary) {
        bg = !enabled ? (pal_.dark ? wxColour(44, 53, 67) : wxColour(226, 232, 240))
                     : (pressed_ ? pal_.accent_hover : (hover_ ? pal_.accent_hover : pal_.accent));
        fg = enabled ? pal_.accent_text : (pal_.dark ? wxColour(132, 145, 163) : wxColour(120, 133, 150));
        border = bg;
    } else if (kind_ == Secondary) {
        bg = !enabled ? (pal_.dark ? wxColour(29, 37, 49) : wxColour(240, 243, 248))
                      : (hover_ ? pal_.card_alt : pal_.card);
        fg = enabled ? pal_.text : pal_.muted;
        border = hover_ && enabled ? pal_.accent : pal_.border;
    } else {
        bg = hover_ && enabled ? pal_.card_alt : pal_.card;
        fg = enabled ? pal_.accent : pal_.muted;
        border = bg;
    }
    dc.SetBackground(wxBrush(outer_bg_));
    dc.Clear();
    dc.SetPen(wxPen(border, FromDIP(1)));
    dc.SetBrush(wxBrush(bg));
    dc.DrawRoundedRectangle(0, 0, sz.x, sz.y, FromDIP(9));
    dc.SetFont(BoldFont(this));
    if (has_text_override_ && enabled) fg = text_color_override_;
    dc.SetTextForeground(fg);
    dc.DrawLabel(GetLabel(), wxRect(0, 0, sz.x, sz.y), wxALIGN_CENTER);
}

void ModernButton::OnLeftDown(wxMouseEvent &evt) {
    (void)evt;
    if (!IsEnabled()) return;
    hover_ = true;
    pressed_ = true;
    CaptureMouse();
    Refresh();
}

void ModernButton::OnLeftUp(wxMouseEvent &evt) {
    if (HasCapture()) ReleaseMouse();
    bool inside = GetClientRect().Contains(evt.GetPosition());
    bool fire = pressed_ && inside && IsEnabled();
    pressed_ = false;
    Refresh();
    if (fire) {
        wxCommandEvent cmd(wxEVT_BUTTON, GetId());
        cmd.SetEventObject(this);
        wxPostEvent(GetParent(), cmd);
    }
    (void)evt;
}

void ModernButton::OnLeave(wxMouseEvent &evt) {
    hover_ = false;
    pressed_ = false;
    SetCursor(wxCursor(IsEnabled() ? wxCURSOR_HAND : wxCURSOR_ARROW));
    Refresh();
    evt.Skip();
}

void ModernButton::OnEnter(wxMouseEvent &evt) {
    if (!IsEnabled()) {
        hover_ = false;
        SetCursor(wxCursor(wxCURSOR_ARROW));
        evt.Skip();
        return;
    }
    hover_ = true;
    SetCursor(wxCursor(wxCURSOR_HAND));
    Refresh();
    evt.Skip();
}

/* ------------------------------------------------------------------ InputBox */

InputBox::InputBox(wxWindow *parent, wxWindowID id, const wxString &hint, long text_style)
    : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE) {
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetCanFocus(false);
    edit_ = new wxTextCtrl(this, id, wxEmptyString, wxDefaultPosition, wxDefaultSize,
                           wxBORDER_NONE | wxTE_PROCESS_ENTER | text_style);
    edit_->SetCanFocus(true);
    edit_->SetHint(hint);
    edit_->SetMaxLength(255);
    edit_->SetFont(GetFont());
    auto *s = new wxBoxSizer(wxHORIZONTAL);
    s->Add(edit_, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(12));
    SetSizer(s);
    SetMinSize(FromDIP(wxSize(-1, 38)));
    Bind(wxEVT_PAINT, &InputBox::OnPaint, this);
    Bind(wxEVT_SET_FOCUS, [this](wxFocusEvent &e) { edit_->SetFocus(); e.Skip(); });
    Bind(wxEVT_LEFT_UP, [this](wxMouseEvent &e) { edit_->SetFocus(); e.Skip(); });
    edit_->Bind(wxEVT_SET_FOCUS, [this](wxFocusEvent &e) { Refresh(); e.Skip(); });
    edit_->Bind(wxEVT_KILL_FOCUS, [this](wxFocusEvent &e) { Refresh(); e.Skip(); });
    edit_->Bind(wxEVT_MOUSEWHEEL, [](wxMouseEvent &e) { e.Skip(); });
}

wxSize InputBox::DoGetBestSize() const {
    return FromDIP(wxSize(160, 38));
}

void InputBox::SetInputColors(const UiPalette &pal) {
    bg_col_ = pal.input_bg;
    border_col_ = pal.border;
    focus_col_ = pal.accent;
    dark_ = pal.dark;
    edit_->SetBackgroundColour(pal.input_bg);
    edit_->SetForegroundColour(pal.text);
    NsuApplyNativeTextColors(edit_, pal.input_bg, pal.text, pal.faint, pal.dark);
    Refresh();
}

void InputBox::OnPaint(wxPaintEvent &) {
    wxPaintDC dc(this);
    wxSize sz = GetClientSize();
    wxColour outer = dark_ ? wxColour(24, 32, 45) : wxColour(255, 255, 255);
    if (GetParent()) {
        wxColour pbg = GetParent()->GetBackgroundColour();
        if (pbg.IsOk()) outer = pbg;
    }
    dc.SetBackground(wxBrush(outer));
    dc.Clear();
    wxColour pen = (edit_ && edit_->HasFocus()) ? focus_col_ : border_col_;
    dc.SetPen(wxPen(pen, FromDIP(edit_->HasFocus() ? 2 : 1)));
    dc.SetBrush(wxBrush(bg_col_));
    dc.DrawRoundedRectangle(2, 2, sz.x - 4, sz.y - 4, FromDIP(7));
}

/* -------------------------------------------------------------- DropdownCtrl */

namespace {
static wxString DropdownEllipsize(wxDC &dc, const wxString &text, int max_w) {
    if (max_w <= 0) return wxString();
    if (dc.GetTextExtent(text).x <= max_w) return text;
    const wxString ell = wxString::FromUTF8("…");
    wxString s = text;
    while (!s.IsEmpty() && dc.GetTextExtent(s + ell).x > max_w) s.RemoveLast();
    return s + ell;
}
}  // namespace

class DropdownListWindow : public wxPopupWindow {
public:
    explicit DropdownListWindow(DropdownCtrl *owner)
        : wxPopupWindow(owner, wxBORDER_NONE), owner_(owner) {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetCursor(wxCursor(wxCURSOR_HAND));
        Bind(wxEVT_PAINT, &DropdownListWindow::OnPaint, this);
        Bind(wxEVT_MOTION, &DropdownListWindow::OnMotion, this);
        Bind(wxEVT_LEAVE_WINDOW, &DropdownListWindow::OnLeave, this);
        Bind(wxEVT_LEFT_UP, &DropdownListWindow::OnLeftUp, this);
        Bind(wxEVT_MOUSEWHEEL, &DropdownListWindow::OnWheel, this);
        Bind(wxEVT_KEY_DOWN, &DropdownListWindow::OnKeyDown, this);
    }

    void ResetKeyIndex(int sel) {
        key_index_ = sel >= 0 ? sel : 0;
        hover_index_ = -1;
        wheel_accum_ = 0;
    }

    void MoveKeyHighlight(int delta) {
        int count = (int)owner_->GetCount();
        if (count <= 0) return;
        int base = key_index_;
        if (base < 0 || base >= count) base = owner_->selection_ >= 0 ? owner_->selection_ : 0;
        int next = base + delta;
        if (next < 0) next = 0;
        if (next >= count) next = count - 1;
        key_index_ = next;
        hover_index_ = next;
        int vis = std::max(1, VisibleRows());
        if (key_index_ < scroll_offset_) scroll_offset_ = key_index_;
        if (key_index_ >= scroll_offset_ + vis) scroll_offset_ = key_index_ - vis + 1;
        Refresh();
    }

    void SelectKeyHighlight() {
        if (key_index_ >= 0 && key_index_ < (int)owner_->GetCount())
            owner_->SelectFromPopup(key_index_);
        else
            owner_->CloseList();
    }

    void ApplyGeometry() {
        owner_->Refresh();
        const int pad = FromDIP(5);
        const int row_h = FromDIP(32);
        unsigned int count = owner_->GetCount();
        int visible = count > 8 ? 8 : (int)count;
        if (visible < 1) visible = 1;
        int w = owner_->GetSize().x;
        int h = 2 * pad + visible * row_h + 2;
        wxSize sz(w, h);
        SetMinSize(sz);
        SetSize(sz);
#ifdef __linux__
        /* wxGTK wxPopupWindow::DoSetSize only sets size-request on the outer GTK_WINDOW_POPUP, which
         * is non-resizable and keeps its old height when reused (e.g. 2 items -> 3 items after adding
         * a second account). Sync the inner client widget (wxPizza) size-request too so both outer
         * window and client area grow and shrink to the exact row height. */
        GtkWidget *outer = GTK_WIDGET(GetHandle());
        if (outer && GTK_IS_BIN(outer)) {
            gtk_widget_set_size_request(outer, sz.x, sz.y);
            GtkWidget *inner = gtk_bin_get_child(GTK_BIN(outer));
            if (inner) gtk_widget_set_size_request(inner, sz.x, sz.y);
        }
#endif

        wxPoint face_tl = owner_->ClientToScreen(wxPoint(0, 0));
        int x = face_tl.x;
        int y = face_tl.y + owner_->GetSize().y + FromDIP(4);
        wxDisplay disp(owner_);
        if (disp.IsOk()) {
            wxRect area = disp.GetClientArea();
            if (y + h > area.y + area.height && face_tl.y - h - FromDIP(4) >= area.y)
                y = face_tl.y - h - FromDIP(4);
            if (x + w > area.x + area.width) x = area.x + area.width - w;
            if (x < area.x) x = area.x;
        }
        SetPosition(wxPoint(x, y));
        if (scroll_offset_ > (int)count - visible) scroll_offset_ = (int)count - visible;
        if (scroll_offset_ < 0) scroll_offset_ = 0;
    }

private:
    DropdownCtrl *owner_;
    int hover_index_ = -1;
    int scroll_offset_ = 0;
    int key_index_ = 0;
    int wheel_accum_ = 0;

    int VisibleRows() const {
        unsigned int c = owner_->GetCount();
        return c > 8 ? 8 : (int)c;
    }

    int IndexAt(const wxPoint &pt) const {
        const int pad = FromDIP(5);
        const int row_h = FromDIP(32);
        int vis = VisibleRows();
        if (vis <= 0 || pt.y < pad || pt.y >= pad + vis * row_h) return wxNOT_FOUND;
        if (pt.x < 0 || pt.x > GetClientSize().x) return wxNOT_FOUND;
        int idx = scroll_offset_ + (pt.y - pad) / row_h;
        return (idx >= 0 && idx < (int)owner_->GetCount()) ? idx : wxNOT_FOUND;
    }

    void OnPaint(wxPaintEvent &) {
        wxPaintDC dc(this);
        const UiPalette &pal = owner_->pal_;
        const wxColour &bg = pal.card;
        wxSize sz = GetClientSize();
        dc.SetBackground(wxBrush(bg));
        dc.Clear();
        dc.SetPen(wxPen(pal.border, 1));
        dc.SetBrush(wxBrush(bg));
        dc.DrawRectangle(0, 0, sz.x, sz.y);

        const int pad = FromDIP(5);
        const int row_h = FromDIP(32);
        int vis = VisibleRows();
        unsigned int count = owner_->GetCount();
        dc.SetFont(owner_->GetFont());
        for (int r = 0; r < vis; ++r) {
            int idx = scroll_offset_ + r;
            if (idx >= (int)count) break;
            wxRect row(pad, pad + r * row_h, sz.x - 2 * pad, row_h);
            bool sel = (idx == owner_->selection_);
            if (idx == hover_index_) {
                dc.SetPen(wxPen(pal.accent_soft, 1));
                dc.SetBrush(wxBrush(pal.accent_soft));
                dc.DrawRoundedRectangle(row.x, row.y + 1, row.width, row.height - 2, FromDIP(6));
            } else if (sel) {
                dc.SetPen(wxPen(pal.card_alt, 1));
                dc.SetBrush(wxBrush(pal.card_alt));
                dc.DrawRoundedRectangle(row.x, row.y + 1, row.width, row.height - 2, FromDIP(6));
            }
            wxColour fg = sel ? pal.accent : pal.text;
            dc.SetTextForeground(fg);
            wxString txt = DropdownEllipsize(dc, owner_->items_.Item(idx), row.width - FromDIP(32));
            dc.DrawLabel(txt, row.Deflate(FromDIP(10), 0), wxALIGN_LEFT | wxALIGN_CENTER_VERTICAL);
            if (sel) {
                int cx = row.GetRight() - FromDIP(14);
                int cy = row.y + row.height / 2;
                dc.SetPen(wxPen(pal.accent, 1));
                dc.SetBrush(wxBrush(pal.accent));
                dc.DrawCircle(wxPoint(cx, cy), FromDIP(3));
            }
        }

        if ((int)count > vis) {
            int track_top = pad;
            int track_h = vis * row_h;
            int thumb_h = std::max(FromDIP(16), track_h * vis / (int)count);
            int max_off = (int)count - vis;
            int thumb_y = track_top + (max_off > 0 ? (track_h - thumb_h) * scroll_offset_ / max_off : 0);
            dc.SetPen(*wxTRANSPARENT_PEN);
            dc.SetBrush(wxBrush(pal.border));
            dc.DrawRoundedRectangle(sz.x - FromDIP(5), thumb_y, FromDIP(3), thumb_h, FromDIP(2));
        }
    }

    void OnMotion(wxMouseEvent &evt) {
        int idx = IndexAt(evt.GetPosition());
        if (idx != hover_index_) {
            hover_index_ = idx;
            Refresh();
        }
    }

    void OnLeave(wxMouseEvent &evt) {
        if (hover_index_ != -1) { hover_index_ = -1; Refresh(); }
        evt.Skip();
    }

    void OnLeftUp(wxMouseEvent &evt) {
        int idx = IndexAt(evt.GetPosition());
        if (idx != wxNOT_FOUND) owner_->SelectFromPopup(idx);
    }

    void OnWheel(wxMouseEvent &evt) {
        int vis = VisibleRows();
        int count = (int)owner_->GetCount();
        int max_off = std::max(0, count - vis);
        /* Accumulate wheel/touchpad deltas and move 1 row per full notch so small touchpad
         * scrolls feel precise instead of jumping 2 rows every event. */
        wheel_accum_ += evt.GetWheelRotation();
        int unit = std::max(1, evt.GetWheelDelta());
        int steps = wheel_accum_ / unit;
        if (steps == 0) return;
        wheel_accum_ -= steps * unit;
        if (steps > vis) steps = vis;
        if (steps < -vis) steps = -vis;
        int next = std::max(0, std::min(max_off, scroll_offset_ - steps));
        if (next != scroll_offset_) { scroll_offset_ = next; Refresh(); }
        else wheel_accum_ = 0;
    }

    void OnKeyDown(wxKeyEvent &evt) {
        int k = evt.GetKeyCode();
        if (k == WXK_DOWN || k == WXK_UP || k == WXK_RETURN || k == WXK_SPACE || k == WXK_ESCAPE) {
            owner_->HandleKeyCode(k);
            return;
        }
        evt.Skip();
    }
};

DropdownCtrl::DropdownCtrl(wxWindow *parent, wxWindowID id, const wxString &label,
                           const wxPoint &pos, const wxSize &size)
    : wxPanel(parent, id, pos, size, wxBORDER_NONE), pal_(MakeUiPalette(false)) {
    (void)label;
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetCanFocus(true);
    SetCursor(wxCursor(wxCURSOR_HAND));
    SetMinSize(FromDIP(wxSize(120, 34)));
    timer_ = new wxTimer(this, wxID_ANY);
    Bind(wxEVT_PAINT, &DropdownCtrl::OnPaint, this);
    Bind(wxEVT_LEFT_DOWN, &DropdownCtrl::OnLeftDown, this);
    Bind(wxEVT_ENTER_WINDOW, &DropdownCtrl::OnEnter, this);
    Bind(wxEVT_LEAVE_WINDOW, &DropdownCtrl::OnLeave, this);
    Bind(wxEVT_KEY_DOWN, &DropdownCtrl::OnKeyDown, this);
    Bind(wxEVT_TIMER, &DropdownCtrl::OnCloseTimer, this, timer_->GetId());
}

DropdownCtrl::~DropdownCtrl() {
    if (timer_) { timer_->Stop(); delete timer_; timer_ = nullptr; }
    if (popup_) { popup_->Destroy(); popup_ = nullptr; }
}

bool DropdownCtrl::IsOpen() const { return popup_ && popup_->IsShown(); }

void DropdownCtrl::SetPaletteColors(const UiPalette &pal) {
    pal_ = pal;
    Refresh();
    if (popup_) popup_->Refresh();
}

wxSize DropdownCtrl::DoGetBestSize() const {
    return FromDIP(wxSize(160, 34));
}

void DropdownCtrl::SetString(unsigned int n, const wxString &str) {
    if (n >= items_.GetCount()) return;
    items_[n] = str;
    Refresh();
    if (popup_ && popup_->IsShown()) popup_->Refresh();
}

wxString DropdownCtrl::GetStringSelection() const {
    return (selection_ >= 0 && selection_ < (int)items_.GetCount()) ? items_.Item(selection_) : wxString();
}

void DropdownCtrl::SetSelection(int n) {
    if (n == wxNOT_FOUND || n < 0) selection_ = wxNOT_FOUND;
    else if (n < (int)items_.GetCount()) selection_ = n;
    else return;
    Refresh();
    if (popup_ && popup_->IsShown()) popup_->Refresh();
}

int DropdownCtrl::FindString(const wxString &str, bool bCase) const {
    for (size_t i = 0; i < items_.GetCount(); ++i) {
        if (bCase ? (items_.Item(i) == str) : (items_.Item(i).Lower() == str.Lower())) return (int)i;
    }
    return wxNOT_FOUND;
}

void DropdownCtrl::Clear() {
    CloseList();
    items_.Clear();
    selection_ = wxNOT_FOUND;
    Refresh();
}

int DropdownCtrl::Append(const wxString &item) {
    items_.Add(item);
    Refresh();
    return (int)items_.GetCount() - 1;
}

void DropdownCtrl::Append(const wxArrayString &strings) {
    for (const wxString &s : strings) items_.Add(s);
    Refresh();
}

bool DropdownCtrl::Enable(bool enable) {
    bool r = wxWindow::Enable(enable);
    if (!enable) CloseList();
    Refresh();
    return r;
}

void DropdownCtrl::SelectFromPopup(int index) {
    if (index < 0 || index >= (int)items_.GetCount()) return;
    selection_ = index;
    CloseList();
    Refresh();
    SetFocus();
    /* Match native wxChoice: re-selecting the same item still notifies the owner so it can
     * restore form fields from the saved profile. */
    wxCommandEvent cmd(wxEVT_CHOICE, GetId());
    cmd.SetEventObject(this);
    cmd.SetInt(selection_);
    cmd.SetString(GetStringSelection());
    wxPostEvent(GetParent(), cmd);
}

void DropdownCtrl::OpenList() {
    if (!IsEnabled()) return;
    if (IsOpen()) { CloseList(); return; }
    if (!popup_) popup_ = new DropdownListWindow(this);
    static_cast<DropdownListWindow *>(popup_)->ResetKeyIndex(selection_);
    static_cast<DropdownListWindow *>(popup_)->ApplyGeometry();
    popup_->Show();
    popup_->Refresh();
    if (timer_) timer_->Start(60);
    Refresh();
}

void DropdownCtrl::CloseList() {
    if (timer_) timer_->Stop();
    if (popup_ && popup_->IsShown()) popup_->Hide();
    Refresh();
}

void DropdownCtrl::OnPaint(wxPaintEvent &) {
    wxPaintDC dc(this);
    wxSize sz = GetClientSize();
    wxColour outer = GetParent() && GetParent()->GetBackgroundColour().IsOk()
                         ? GetParent()->GetBackgroundColour()
                         : pal_.card;
    dc.SetBackground(wxBrush(outer));
    dc.Clear();

    bool enabled = IsEnabled();
    bool open = IsOpen();
    wxColour border = (open || (hover_ && enabled)) ? pal_.accent : pal_.border;
    wxColour bg = enabled ? pal_.input_bg : pal_.card_alt;
    wxColour fg = enabled ? pal_.text : pal_.faint;

    dc.SetPen(wxPen(border, 1));
    dc.SetBrush(wxBrush(bg));
    dc.DrawRoundedRectangle(1, 1, sz.x - 2, sz.y - 2, FromDIP(7));

    dc.SetFont(GetFont());
    dc.SetTextForeground(fg);
    int chevron_cx = sz.x - FromDIP(16);
    int max_tw = chevron_cx - FromDIP(12) - FromDIP(12);
    wxString txt = DropdownEllipsize(dc, GetStringSelection(), max_tw);
    if (!txt.IsEmpty())
        dc.DrawLabel(txt, wxRect(FromDIP(12), 1, max_tw, sz.y - 2), wxALIGN_LEFT | wxALIGN_CENTER_VERTICAL);

    wxPen cp(wxColour(open && enabled ? pal_.accent : (enabled ? pal_.muted : pal_.faint)),
             std::max(2, FromDIP(2)));
    dc.SetPen(cp);
    dc.SetBrush(*wxTRANSPARENT_BRUSH);
    int cy = sz.y / 2;
    int half = FromDIP(4);
    int tip = open ? -FromDIP(2) : FromDIP(2);
    int side = -tip;
    dc.DrawLine(wxPoint(chevron_cx - half, cy + side), wxPoint(chevron_cx, cy + tip));
    dc.DrawLine(wxPoint(chevron_cx, cy + tip), wxPoint(chevron_cx + half, cy + side));
}

void DropdownCtrl::OnLeftDown(wxMouseEvent &evt) {
    (void)evt;
    if (!IsEnabled()) return;
    SetFocus();
    if (IsOpen()) CloseList(); else OpenList();
}

void DropdownCtrl::OnEnter(wxMouseEvent &evt) {
    if (!hover_) { hover_ = true; Refresh(); }
    evt.Skip();
}

void DropdownCtrl::OnLeave(wxMouseEvent &evt) {
    if (hover_) { hover_ = false; Refresh(); }
    evt.Skip();
}

void DropdownCtrl::HandleKeyCode(int k) {
    if (!IsEnabled()) return;
    if (k == WXK_DOWN || k == WXK_UP) {
        if (!IsOpen()) OpenList();
        else static_cast<DropdownListWindow *>(popup_)->MoveKeyHighlight(k == WXK_DOWN ? 1 : -1);
        return;
    }
    if (k == WXK_RETURN || k == WXK_SPACE) {
        if (!IsOpen()) OpenList();
        else static_cast<DropdownListWindow *>(popup_)->SelectKeyHighlight();
        return;
    }
    if (k == WXK_ESCAPE) {
        if (IsOpen()) { CloseList(); SetFocus(); }
        return;
    }
}

void DropdownCtrl::OnKeyDown(wxKeyEvent &evt) {
    int k = evt.GetKeyCode();
    if (k == WXK_DOWN || k == WXK_UP || k == WXK_RETURN || k == WXK_SPACE || k == WXK_ESCAPE) {
        HandleKeyCode(k);
        return;
    }
    evt.Skip();
}

void DropdownCtrl::OnCloseTimer(wxTimerEvent &evt) {
    (void)evt;
    if (!IsOpen()) { if (timer_) timer_->Stop(); return; }
    if (!IsEnabled() || !IsShownOnScreen()) { CloseList(); return; }
    /* Close when switching to another app or moving focus away (Tab, click another control). */
    if (wxTheApp && !wxTheApp->IsActive()) { CloseList(); return; }
    wxWindow *focus = wxWindow::FindFocus();
    if (focus && focus != this && focus != popup_) { CloseList(); return; }
    wxMouseState ms = wxGetMouseState();
    if (!ms.LeftIsDown() && !ms.RightIsDown()) return;
    wxPoint sp = ms.GetPosition();
    wxRect face(ClientToScreen(wxPoint(0, 0)), GetClientSize());
    wxRect pop(popup_->GetScreenPosition(), popup_->GetSize());
    if (!face.Contains(sp) && !pop.Contains(sp)) CloseList();
}
