; The installer, for the user alone: scripts/windows runs it.
Unicode true
SetCompressor /SOLID lzma
!include MUI2.nsh
!include FileFunc.nsh
!define KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\Tsurugi"
; Pages are offered to it in Open With, and stay with the programs that open them.
!define APP "Software\Classes\Applications\tsurugi.exe"
!macro opens type
  WriteRegStr HKCU "${APP}\SupportedTypes" ".${type}" ""
!macroend
Name "Tsurugi"
OutFile "..\..\out\Tsurugi-setup.exe"
RequestExecutionLevel user
InstallDir "$LOCALAPPDATA\Programs\Tsurugi"
InstallDirRegKey HKCU "${KEY}" "InstallLocation"
VIProductVersion "${NUMBERS}"
VIAddVersionKey ProductName "Tsurugi"
VIAddVersionKey FileDescription "Tsurugi Setup"
VIAddVersionKey FileVersion "${VERSION}"
VIAddVersionKey LegalCopyright "MIT OR Apache-2.0"

!define MUI_ICON "..\..\assets\icon.ico"
!define MUI_UNICON "..\..\assets\icon.ico"
!define MUI_FINISHPAGE_RUN "$INSTDIR\tsurugi.exe"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "Russian"
!insertmacro MUI_LANGUAGE "Japanese"

; A program that runs can't be written over. One that updates itself ends in a moment.
!macro closed un
Function ${un}closed
  StrCpy $1 0
  again:
  IfFileExists "$INSTDIR\tsurugi.exe" 0 free
  ClearErrors
  FileOpen $0 "$INSTDIR\tsurugi.exe" a
  IfErrors 0 shut
  IfSilent 0 +5
  IntCmp $1 120 +4
  IntOp $1 $1 + 1
  Sleep 250
  Goto again
  MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "Tsurugi is running: close it first." /SD IDCANCEL IDRETRY again
  Abort
  shut:
  FileClose $0
  free:
FunctionEnd
!macroend
!insertmacro closed ""
!insertmacro closed "un."

Section
  Call closed
  SetOutPath "$INSTDIR"
  Delete "$INSTDIR\*.dll" ; What an older version had.
  File "..\..\out\windows\Tsurugi\*"
  WriteUninstaller "$INSTDIR\uninstall.exe"
  CreateShortcut "$SMPROGRAMS\Tsurugi.lnk" "$INSTDIR\tsurugi.exe"
  WriteRegStr HKCU "Software\Classes\.khr" "" "Tsurugi.Project"
  WriteRegStr HKCU "Software\Classes\Tsurugi.Project" "" "Tsurugi Project"
  WriteRegStr HKCU "Software\Classes\Tsurugi.Project\DefaultIcon" "" "$INSTDIR\tsurugi.exe,0"
  WriteRegStr HKCU "Software\Classes\Tsurugi.Project\shell\open\command" "" '"$INSTDIR\tsurugi.exe" "%1"'
  WriteRegStr HKCU "${APP}\shell\open\command" "" '"$INSTDIR\tsurugi.exe" "%1"'
  WriteRegStr HKCU "${APP}" "FriendlyAppName" "Tsurugi"
  !insertmacro opens khr
  !insertmacro opens png
  !insertmacro opens jpg
  !insertmacro opens jpeg
  !insertmacro opens webp
  !insertmacro opens avif
  !insertmacro opens jxl
  !insertmacro opens cbz
  !insertmacro opens cbr
  !insertmacro opens pdf
  WriteRegStr HKCU "${KEY}" "DisplayName" "Tsurugi"
  WriteRegStr HKCU "${KEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${KEY}" "DisplayIcon" "$INSTDIR\tsurugi.exe"
  WriteRegStr HKCU "${KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${KEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKCU "${KEY}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegDWORD HKCU "${KEY}" "NoModify" 1
  WriteRegDWORD HKCU "${KEY}" "NoRepair" 1
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  WriteRegDWORD HKCU "${KEY}" "EstimatedSize" $0
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
  ; The app that updated itself starts again, with the project it had.
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} $0 "/UPDATE" $1
  IfErrors end
  ${GetOptions} $0 "/OPEN=" $1
  IfErrors 0 +3
  Exec '"$INSTDIR\tsurugi.exe"'
  Goto end
  Exec '"$INSTDIR\tsurugi.exe" "$1"'
  end:
SectionEnd

; Projects, settings and models stay.
Section "Uninstall"
  Call un.closed
  Delete "$INSTDIR\*.dll"
  Delete "$INSTDIR\tsurugi.exe"
  Delete "$INSTDIR\LICENSE-MIT"
  Delete "$INSTDIR\LICENSE-APACHE"
  Delete "$INSTDIR\THIRD-PARTY.txt"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\Tsurugi.lnk"
  ReadRegStr $0 HKCU "Software\Classes\.khr" ""
  StrCmp $0 "Tsurugi.Project" 0 +2
  DeleteRegKey HKCU "Software\Classes\.khr"
  DeleteRegKey HKCU "Software\Classes\Tsurugi.Project"
  DeleteRegKey HKCU "${APP}"
  DeleteRegKey HKCU "${KEY}"
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
SectionEnd
