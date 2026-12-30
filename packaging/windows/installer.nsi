Unicode True
!include "MUI2.nsh"

!ifndef APP_VERSION
  !define APP_VERSION "2.1.2"
!endif
!ifndef APP_EXE
  !error "APP_EXE is required"
!endif
!ifndef CLI_EXE
  !error "CLI_EXE is required"
!endif
!ifndef OUT_FILE
  !error "OUT_FILE is required"
!endif
!ifndef ICON
  !error "ICON is required"
!endif

Name "NSU-NetLogin ${APP_VERSION}"
OutFile "${OUT_FILE}"
InstallDir "$LOCALAPPDATA\NSU-NetLogin"
InstallDirRegKey HKCU "Software\NSU-NetLogin" "InstallDir"
RequestExecutionLevel user
Icon "${ICON}"
UninstallIcon "${ICON}"
VIProductVersion "${APP_VERSION}.0"
VIAddVersionKey "ProductName" "NSU-NetLogin"
VIAddVersionKey "ProductVersion" "${APP_VERSION}"
VIAddVersionKey "CompanyName" "dabaizuihei"
VIAddVersionKey "FileDescription" "NSU-NetLogin Installer"
VIAddVersionKey "LegalCopyright" "dabaizuihei"

!define MUI_ABORTWARNING
!define MUI_ICON "${ICON}"
!define MUI_UNICON "${ICON}"
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Section "NSU-NetLogin" SEC_MAIN
  SetShellVarContext current
  SetOutPath "$INSTDIR"
  nsExec::ExecToLog "taskkill /F /IM NSU-NetLogin.exe"
  Sleep 800
  File "/oname=NSU-NetLogin.exe" "${APP_EXE}"
  File "/oname=nsu.exe" "${CLI_EXE}"
  WriteUninstaller "$INSTDIR\uninstall.exe"
  WriteRegStr HKCU "Software\NSU-NetLogin" "InstallDir" "$INSTDIR"

  CreateDirectory "$SMPROGRAMS\NSU-NetLogin"
  CreateShortCut "$SMPROGRAMS\NSU-NetLogin\NSU-NetLogin.lnk" "$INSTDIR\NSU-NetLogin.exe" "" "$INSTDIR\NSU-NetLogin.exe" 0
  CreateShortCut "$SMPROGRAMS\NSU-NetLogin\NSU CLI.lnk" "$SYSDIR\cmd.exe" '/K ""$INSTDIR\nsu.exe" --help"' "$INSTDIR\nsu.exe" 0
  CreateShortCut "$DESKTOP\NSU-NetLogin.lnk" "$INSTDIR\NSU-NetLogin.exe" "" "$INSTDIR\NSU-NetLogin.exe" 0

  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\NSU-NetLogin" "DisplayName" "NSU-NetLogin"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\NSU-NetLogin" "DisplayVersion" "${APP_VERSION}"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\NSU-NetLogin" "Publisher" "dabaizuihei"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\NSU-NetLogin" "DisplayIcon" "$INSTDIR\NSU-NetLogin.exe"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\NSU-NetLogin" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\NSU-NetLogin" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\NSU-NetLogin" "NoModify" 1
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\NSU-NetLogin" "NoRepair" 1
SectionEnd

Section "Uninstall"
  SetShellVarContext current
  nsExec::ExecToLog "taskkill /F /IM NSU-NetLogin.exe"
  Sleep 1000
  nsExec::Exec 'powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command "Get-ScheduledTask -TaskName NSU-net-autologin-* -ErrorAction SilentlyContinue | Unregister-ScheduledTask -Confirm:$false -ErrorAction SilentlyContinue"'
  Delete "$INSTDIR\NSU-NetLogin.exe"
  Delete "$INSTDIR\nsu.exe"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\NSU-NetLogin\NSU-NetLogin.lnk"
  Delete "$SMPROGRAMS\NSU-NetLogin\NSU CLI.lnk"
  RMDir "$SMPROGRAMS\NSU-NetLogin"
  Delete "$DESKTOP\NSU-NetLogin.lnk"
  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\NSU-NetLogin"
  DeleteRegKey HKCU "Software\NSU-NetLogin"
SectionEnd