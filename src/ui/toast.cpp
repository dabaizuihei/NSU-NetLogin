#include "dialogs.h"
#include "widgets.h"
#include "toast.h"
#include <wx/display.h>
#include <wx/utils.h>
#include "nsu.h"

ToastWindow::ToastWindow(wxWindow *owner)
    : wxFrame(nullptr, wxID_ANY, wxString::FromUTF8("校园网连接"), wxDefaultPosition, wxDefaultSize,
              wxFRAME_NO_TASKBAR | wxSTAY_ON_TOP | wxFRAME_TOOL_WINDOW | wxCAPTION | wxCLOSE_BOX),
      timer_(this),
      kind_(KindSuccess) {
    (void)owner; /* independent top-level window so it can appear while the main window is hidden */
    panel_ = new wxPanel(this);
    const bool dark = wxSystemSettings::GetAppearance().IsDark();
    const wxColour bg = dark ? wxColour(24, 32, 45) : wxColour(255, 255, 255);
    panel_->SetBackgroundColour(bg);
    auto *outer = new wxBoxSizer(wxVERTICAL);
    auto *inner = new wxBoxSizer(wxVERTICAL);
    label_ = new wxStaticText(panel_, wxID_ANY, wxEmptyString);
    label_->SetForegroundColour(dark ? wxColour(237, 242, 250) : wxColour(31, 45, 66));
    label_->SetBackgroundColour(bg);
    wxFont font = label_->GetFont();
    font.SetPointSize(font.GetPointSize() + 1);
    label_->SetFont(font);
    inner->Add(label_, 0, wxEXPAND);
    portal_btn_ = new wxButton(panel_, wxID_ANY, wxString::FromUTF8("打开验证网页（直连）"));
    inner->Add(portal_btn_, 0, wxTOP, FromDIP(12));
    portal_btn_->Hide();
    outer->Add(inner, 1, wxEXPAND | wxALL, FromDIP(18));
    panel_->SetSizer(outer);

    Bind(wxEVT_TIMER, &ToastWindow::OnTimer, this);
    Bind(wxEVT_CLOSE_WINDOW, &ToastWindow::OnClose, this);
    portal_btn_->Bind(wxEVT_BUTTON, &ToastWindow::OnPortal, this);
}

void ToastWindow::ShowMessage(Kind kind, const wxString &text) {
    kind_ = kind;
    timer_.Stop();
    wxString title;
    wxColour colour;
    switch (kind) {
        case KindSuccess:
            title = wxString::FromUTF8("校园网连接结果");
            colour = wxColour(24, 122, 72);
            break;
        case KindPhone:
            title = wxString::FromUTF8("需要电话验证");
            colour = wxColour(180, 48, 48);
            break;
        case KindProgress:
            title = wxString::FromUTF8("校园网连接进度");
            colour = wxColour(39, 92, 196);
            break;
        default:
            title = wxString::FromUTF8("校园网连接结果");
            colour = wxColour(180, 48, 48);
            break;
    }
    SetTitle(title);
    const bool dark = wxSystemSettings::GetAppearance().IsDark();
    if (dark && kind != KindSuccess && kind != KindPhone && kind != KindProgress)
        colour = wxColour(248, 113, 113);
    label_->SetForegroundColour(colour);
    label_->SetBackgroundColour(panel_->GetBackgroundColour());
    label_->SetLabel(text);
    label_->Wrap(FromDIP(420));
    portal_btn_->Show(kind == KindPhone);
    panel_->Layout();
    panel_->Fit();
    Fit();
    SetMinSize(GetSize());
    PlaceBottomRight();
    ShowWithoutActivating();
    if (kind == KindPhone) timer_.StartOnce(120000);
    else if (kind != KindProgress) timer_.StartOnce(8000);
}

void ToastWindow::PlaceBottomRight() {
    const wxSize size = GetSize();
    int display_idx = wxDisplay::GetFromWindow(this);
    if (display_idx == wxNOT_FOUND) display_idx = 0;
    wxDisplay display(static_cast<unsigned>(display_idx));
    wxRect area = display.GetClientArea();
    int margin = FromDIP(16);
    int x = area.GetRight() - size.x - margin + 1;
    int y = area.GetBottom() - size.y - margin - FromDIP(48) + 1;
    if (x < area.GetLeft() + margin) x = area.GetLeft() + margin;
    if (y < area.GetTop() + margin) y = area.GetTop() + margin;
    Move(x, y);
}

void ToastWindow::OnTimer(wxTimerEvent &evt) {
    (void)evt;
    Hide();
}

void ToastWindow::OnClose(wxCloseEvent &evt) {
    /* Closing the toast only hides it; the background operation keeps running. */
    evt.Veto();
    timer_.Stop();
    Hide();
}

void ToastWindow::OnPortal(wxCommandEvent &evt) {
    (void)evt;
    OpenPortalDirect(this);
}
