#include "i18n.h"
#pragma once
#include <wx/wx.h>

/* Theme colors used by all custom-drawn controls and frame panels. */
struct UiPalette {
    bool dark = false;
    wxColour window;
    wxColour card;
    wxColour card_alt;
    wxColour border;
    wxColour text;
    wxColour muted;
    wxColour faint;
    wxColour accent;
    wxColour accent_hover;
    wxColour accent_soft;
    wxColour accent_text;
    wxColour success;
    wxColour success_soft;
    wxColour danger;
    wxColour warning;
    wxColour input_bg;
    wxColour switch_off;
    wxColour knob;
};

UiPalette MakeUiPalette(bool dark);

wxDECLARE_EVENT(EVT_NSU_SWITCH, wxCommandEvent);
wxDECLARE_EVENT(EVT_NSU_SEGMENT, wxCommandEvent);

/* Custom painted single-line label with zero native background block. */
class UiLabel : public wxPanel {
public:
    UiLabel(wxWindow *parent, wxWindowID id, const wxString &text = wxEmptyString, int align = wxALIGN_LEFT);

    void SetLabel(const wxString &label) override {
        if (label_ == label) return;
        label_ = label;
        InvalidateBestSize();
        Refresh();
    }
    void SetTranslatable(const char *zh, const char *en) {
        tr_zh_ = zh; tr_en_ = en; has_tr_ = true;
        SetLabel(Tr(zh, en));
    }
    void Retranslate() { if (has_tr_) SetLabel(Tr(tr_zh_, tr_en_)); }
    wxString GetLabel() const override { return label_; }
    bool SetForegroundColour(const wxColour &c) override {
        if (fg_ == c) return true;
        fg_ = c;
        Refresh();
        return true;
    }
    bool SetBackgroundColour(const wxColour &c) override {
        if (bg_ == c) return true;
        bg_ = c;
        Refresh();
        return true;
    }
    void SetTextColors(const wxColour &fg, const wxColour &bg) {
        if (fg_ == fg && bg_ == bg) return;
        fg_ = fg;
        bg_ = bg;
        Refresh();
    }
    void Wrap(int width) {
        if (wrap_width_ == width) return;
        wrap_width_ = width;
        InvalidateBestSize();
        Refresh();
    }

private:
    const char *tr_zh_ = nullptr;
    const char *tr_en_ = nullptr;
    bool has_tr_ = false;
    void OnPaint(wxPaintEvent &evt);
    wxSize DoGetBestSize() const override;

    wxString label_;
    wxColour fg_ = wxColour(16, 24, 40);
    wxColour bg_ = wxColour(255, 255, 255);
    int align_ = wxALIGN_LEFT;
    int wrap_width_ = 0;
    wxArrayString WrappedLines(int width_px) const;
};

/* Rounded card container. Children are placed inside with a wxBoxSizer. */
class CardPanel : public wxPanel {
public:
    explicit CardPanel(wxWindow *parent);

    void ApplyPalette(const UiPalette &pal);

private:
    void OnPaint(wxPaintEvent &evt);

    UiPalette pal_;
};

/* iOS-style toggle switch. Fires EVT_NSU_SWITCH with GetInt() = 0/1 on user click. */
class SwitchCtrl : public wxControl {
public:
    explicit SwitchCtrl(wxWindow *parent, wxWindowID id);

    bool GetValue() const { return value_; }
    void SetValue(bool on);
    void SetPaletteColors(const UiPalette &pal);
    wxSize DoGetBestSize() const override;

private:
    void OnPaint(wxPaintEvent &evt);
    void OnClick(wxMouseEvent &evt);
    void OnKey(wxKeyEvent &evt);
    void OnMouseEvent(wxMouseEvent &evt);

    UiPalette pal_;
    bool value_ = false;
    bool hover_ = false;
};

/* Segmented selector. Fires EVT_NSU_SEGMENT with GetInt() = selected index. */
class SegmentedCtrl : public wxPanel {
public:
    SegmentedCtrl(wxWindow *parent, wxWindowID id, const wxArrayString &items, int item_width_dip = 76);

    int GetSelection() const { return selection_; }
    void SetSelection(int sel);
    void SetItems(const wxArrayString &items);
    void SetPaletteColors(const UiPalette &pal);

private:
    void OnPaint(wxPaintEvent &evt);
    void OnClick(wxMouseEvent &evt);
    void OnMouseMove(wxMouseEvent &evt);
    void OnLeave(wxMouseEvent &evt);
    wxSize DoGetBestSize() const override;

    UiPalette pal_;
    wxArrayString items_;
    int item_width_dip_ = 76;
    int selection_ = 0;
    int hover_index_ = -1;
};

/* Flat modern button. Fires standard wxEVT_BUTTON to its parent. */
class ModernButton : public wxPanel {
public:
    enum Kind { Primary = 0, Secondary = 1, Ghost = 2 };

    ModernButton(wxWindow *parent, wxWindowID id, const wxString &label, Kind kind = Primary,
                 int height_dip = 40);

    bool Enable(bool enable = true) override;
    void SetStyleKind(Kind kind) { kind_ = kind; Refresh(); }
    void SetPaletteColors(const UiPalette &pal) { pal_ = pal; outer_bg_ = pal.card; Refresh(); }
    void SetLabel(const wxString &label) override { wxWindow::SetLabel(label); InvalidateBestSize(); Refresh(); }
    void SetTranslatable(const char *zh, const char *en) {
        tr_zh_ = zh; tr_en_ = en; has_tr_ = true;
        SetLabel(Tr(zh, en));
    }
    void Retranslate() { if (has_tr_) SetLabel(Tr(tr_zh_, tr_en_)); }
    void SetTextColorOverride(const wxColour &c, bool active = true) {
        text_color_override_ = c;
        has_text_override_ = active;
        Refresh();
    }
    void SetOuterBg(const wxColour &c) { outer_bg_ = c; Refresh(); }
    wxSize DoGetBestSize() const override;

private:
    const char *tr_zh_ = nullptr;
    const char *tr_en_ = nullptr;
    bool has_tr_ = false;
    void OnPaint(wxPaintEvent &evt);
    void OnLeftDown(wxMouseEvent &evt);
    void OnLeftUp(wxMouseEvent &evt);
    void OnLeave(wxMouseEvent &evt);
    void OnEnter(wxMouseEvent &evt);

    UiPalette pal_;
    Kind kind_ = Primary;
    int height_dip_ = 40;
    bool hover_ = false;
    bool pressed_ = false;
    wxColour outer_bg_ = wxColour(255, 255, 255);
    wxColour text_color_override_;
    bool has_text_override_ = false;
};



class wxPopupWindow;
class wxTimer;
class DropdownListWindow;

/* Custom-drawn dropdown (replaces native wxChoice look with rounded border,
 * chevron indicator and a fully custom-painted popup list). */
class DropdownCtrl : public wxPanel {
public:
    DropdownCtrl(wxWindow *parent, wxWindowID id,
                 const wxString &label = wxEmptyString,
                 const wxPoint &pos = wxDefaultPosition,
                 const wxSize &size = wxDefaultSize);
    ~DropdownCtrl() override;

    void SetPaletteColors(const UiPalette &pal);

    unsigned int GetCount() const { return items_.GetCount(); }
    wxString GetString(unsigned int n) const { return n < items_.GetCount() ? items_.Item(n) : wxString(); }
    void SetString(unsigned int n, const wxString &str);
    wxString GetStringSelection() const;
    void SetSelection(int n);
    int GetSelection() const { return selection_; }
    int FindString(const wxString &str, bool bCase = false) const;
    void Clear();
    int Append(const wxString &item);
    void Append(const wxArrayString &strings);
    bool Enable(bool enable) override;

    wxSize DoGetBestSize() const override;

    void OpenList();
    void CloseList();
    bool IsOpen() const;

private:
    friend class DropdownListWindow;
    void SelectFromPopup(int index);
    void HandleKeyCode(int k);

    void OnPaint(wxPaintEvent &evt);
    void OnLeftDown(wxMouseEvent &evt);
    void OnEnter(wxMouseEvent &evt);
    void OnLeave(wxMouseEvent &evt);
    void OnKeyDown(wxKeyEvent &evt);
    void OnCloseTimer(wxTimerEvent &evt);

    UiPalette pal_;
    wxArrayString items_;
    int selection_ = wxNOT_FOUND;
    bool hover_ = false;
    wxPopupWindow *popup_ = nullptr;
    wxTimer *timer_ = nullptr;
};

/* Custom painted input container with visible rounded border and theme-aware background. */
class InputBox : public wxPanel {
public:
    InputBox(wxWindow *parent, wxWindowID id, const wxString &hint, long text_style = 0);

    wxString GetValue() const { return edit_->GetValue(); }
    void ChangeValue(const wxString &v) { edit_->ChangeValue(v); }
    void SetHint(const wxString &hint) { edit_->SetHint(hint); }
    void SetMaxLength(unsigned long len) { edit_->SetMaxLength(len); }
    bool Enable(bool enable = true) override {
        if (IsEnabled() == enable && edit_->IsEnabled() == enable) return true;
        bool r = wxPanel::Enable(enable);
        if (edit_->IsEnabled() != enable) edit_->Enable(enable);
        Refresh();
        return r;
    }
    void SetFocus() override { edit_->SetFocus(); }
    wxTextCtrl *TextCtrl() const { return edit_; }

    void SetInputColors(const UiPalette &pal);

private:
    void OnPaint(wxPaintEvent &evt);
    wxSize DoGetBestSize() const override;

    wxTextCtrl *edit_ = nullptr;
    wxColour bg_col_ = wxColour(255, 255, 255);
    wxColour border_col_ = wxColour(222, 228, 237);
    wxColour focus_col_ = wxColour(37, 99, 235);
    bool dark_ = false;
};

