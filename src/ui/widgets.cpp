#include "widgets.h"
#include "macos_style.h"
#include <algorithm>
#include <cmath>
#include <wx/graphics.h>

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
    wxPostEvent(GetParent(), cmd);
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
        bg = !enabled ? (pal_.dark ? wxColour(40, 60, 88) : wxColour(191, 219, 254))
                     : (pressed_ ? pal_.accent_hover : (hover_ ? pal_.accent_hover : pal_.accent));
        fg = enabled ? pal_.accent_text : pal_.faint;
        border = bg;
    } else if (kind_ == Secondary) {
        bg = !enabled ? pal_.card : (hover_ ? pal_.card_alt : pal_.card);
        fg = enabled ? pal_.text : pal_.faint;
        border = hover_ && enabled ? pal_.accent : pal_.border;
    } else {
        bg = hover_ && enabled ? pal_.card_alt : pal_.card;
        fg = enabled ? pal_.accent : pal_.faint;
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
    Refresh();
    evt.Skip();
}

void ModernButton::OnEnter(wxMouseEvent &evt) {
    hover_ = true;
    Refresh();
    evt.Skip();
}

/* --------------------------------------------------------------- AdapterCard */

AdapterCard::AdapterCard(wxWindow *parent, wxWindowID id, const wxString &title,
                         const wxString &badge)
    : wxPanel(parent, id, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE),
      title_(title),
      badge_(badge) {
    pal_ = MakeUiPalette(false);
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetCursor(wxCursor(wxCURSOR_HAND));
    SetMinSize(FromDIP(wxSize(230, 100)));
    Bind(wxEVT_PAINT, &AdapterCard::OnPaint, this);
    Bind(wxEVT_LEFT_UP, &AdapterCard::OnClick, this);
    Bind(wxEVT_ENTER_WINDOW, &AdapterCard::OnEnter, this);
    Bind(wxEVT_LEAVE_WINDOW, &AdapterCard::OnLeave, this);
}

wxSize AdapterCard::DoGetBestSize() const {
    return FromDIP(wxSize(236, 104));
}

void AdapterCard::SetAdapterInfo(const wxString &status, const wxString &line1,
                                 const wxString &line2, bool connected, bool selected) {
    if (status_ == status && line1_ == line1 && line2_ == line2 && connected_ == connected &&
        selected_ == selected)
        return;
    status_ = status;
    line1_ = line1;
    line2_ = line2;
    connected_ = connected;
    selected_ = selected;
    Refresh();
}

void AdapterCard::SetPaletteColors(const UiPalette &pal) {
    pal_ = pal;
    SetBackgroundColour(pal.card);
    Refresh();
}

void AdapterCard::SetCardEnabled(bool enabled) {
    enabled_ = enabled;
    SetCursor(wxCursor(enabled ? wxCURSOR_HAND : wxCURSOR_ARROW));
    Refresh();
}

void AdapterCard::OnPaint(wxPaintEvent &) {
    wxPaintDC dc(this);
    wxSize sz = GetClientSize();
    wxColour bg = selected_ ? pal_.card_alt : pal_.card;
    if (hover_ && enabled_ && !selected_) bg = pal_.card_alt;
    dc.SetBackground(wxBrush(pal_.card));
    dc.Clear();
    wxColour bcol = selected_ ? pal_.accent : pal_.border;
    dc.SetPen(wxPen(bcol, selected_ ? FromDIP(2) : FromDIP(1)));
    dc.SetBrush(wxBrush(bg));
    dc.DrawRoundedRectangle(1, 1, sz.x - 2, sz.y - 2, FromDIP(10));

    int pad = FromDIP(12);
    /* Icon square (no text) */
    int bs = FromDIP(32);
    dc.SetPen(*wxTRANSPARENT_PEN);
    dc.SetBrush(wxBrush(selected_ && enabled_ ? pal_.accent : pal_.accent_soft));
    dc.DrawRoundedRectangle(pad, pad, bs, bs, FromDIP(8));

    const wxColour icon_col = !enabled_ ? pal_.faint : (selected_ ? pal_.accent_text : pal_.accent);
    wxGraphicsContext *gc = wxGraphicsContext::Create(dc);
    if (gc) {
        const double u = static_cast<double>(bs) / 32.0;
        const double cx = pad + bs * 0.5;
        const double cy = pad + bs * 0.5;
        const double pi = 3.14159265358979323846;
        wxPen ipen(icon_col, std::max(1, FromDIP(2)));
        ipen.SetCap(wxCAP_ROUND);
        ipen.SetJoin(wxJOIN_ROUND);
        gc->SetPen(ipen);
        gc->SetBrush(*wxTRANSPARENT_BRUSH);

        if (badge_ == "WiFi") {
            /* Wi-Fi signal arcs + dot */
            const double dot_y = cy + 8.0 * u;
            const double radii[2] = {7.5 * u, 12.8 * u};
            for (double r : radii) {
                wxGraphicsPath arc = gc->CreatePath();
                for (int i = 0; i <= 28; ++i) {
                    double deg = -140.0 + (100.0 * i / 28.0);
                    double rad = deg * pi / 180.0;
                    double px = cx + r * std::cos(rad);
                    double py = dot_y + r * std::sin(rad);
                    if (i == 0) arc.MoveToPoint(px, py);
                    else arc.AddLineToPoint(px, py);
                }
                gc->StrokePath(arc);
            }
            double dr = 2.2 * u;
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->SetBrush(wxBrush(icon_col));
            gc->DrawEllipse(cx - dr, dot_y - dr, 2 * dr, 2 * dr);
        } else {
            /* Wired Ethernet RJ45 connector outline + contact pins + cable */
            wxGraphicsPath body = gc->CreatePath();
            const double pts[9][2] = {
                {-6.5, -11.0}, {6.5, -11.0}, {6.5, 2.5}, {4.2, 4.5}, {4.2, 7.5},
                {-4.2, 7.5}, {-4.2, 4.5}, {-6.5, 2.5}, {-6.5, -11.0}
            };
            body.MoveToPoint(cx + pts[0][0] * u, cy + pts[0][1] * u);
            for (int i = 1; i < 9; ++i)
                body.AddLineToPoint(cx + pts[i][0] * u, cy + pts[i][1] * u);
            gc->StrokePath(body);

            wxPen pin_pen(icon_col, std::max(1, FromDIP(1.4)));
            pin_pen.SetCap(wxCAP_ROUND);
            gc->SetPen(pin_pen);
            const double pin_x[4] = {-4.2, -1.4, 1.4, 4.2};
            for (double px_off : pin_x)
                gc->StrokeLine(cx + px_off * u, cy - 11.0 * u, cx + px_off * u, cy - 5.5 * u);
            gc->SetPen(ipen);
            gc->StrokeLine(cx, cy + 7.5 * u, cx, cy + 12.0 * u);
        }
        delete gc;
    }

    /* Title */
    dc.SetFont(BoldFont(this, 1));
    dc.SetTextForeground(pal_.text);
    dc.DrawText(title_, wxPoint(pad + bs + FromDIP(10), pad + FromDIP(1)));

    /* Status text top right */
    wxFont sf = BoldFont(this, -1);
    dc.SetFont(sf);
    wxSize sts = dc.GetTextExtent(status_);
    int badge_right = sz.x - pad;
    int st_y = pad + FromDIP(2);
    dc.SetTextForeground(connected_ ? pal_.success : pal_.muted);
    dc.DrawText(status_, badge_right - sts.x, st_y);

    /* Detail lines */
    dc.SetFont(RegularFont(this, -1));
    dc.SetTextForeground(line1_.IsEmpty() ? pal_.muted : pal_.text);
    dc.DrawText(line1_, pad, pad + bs + FromDIP(9));
    dc.SetTextForeground(pal_.muted);
    dc.DrawText(line2_, pad, pad + bs + FromDIP(28));
}

void AdapterCard::OnClick(wxMouseEvent &evt) {
    (void)evt;
    if (!IsEnabled() || !enabled_) return;
    wxCommandEvent cmd(wxEVT_RADIOBUTTON, GetId());
    cmd.SetEventObject(this);
    wxPostEvent(GetParent(), cmd);
}

void AdapterCard::OnEnter(wxMouseEvent &evt) {
    hover_ = true;
    Refresh();
    evt.Skip();
}

void AdapterCard::OnLeave(wxMouseEvent &evt) {
    hover_ = false;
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

