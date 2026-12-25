; The installer, for the user alone: scripts/windows runs it.
Unicode true
SetCompressor /SOLID lzma
!include MUI2.nsh
!include FileFunc.nsh
!define KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\Koharu"
; Pages are offered to it in Open With, and stay with the programs that open them.
!define APP "Software\Classes\Applications\koharu.exe"
!macro opens type
  WriteRegStr HKCU "${APP}\SupportedTypes" ".${type}" ""
!macroend
Name "Koharu"
OutFile "..\..\out\Koharu-setup.exe"
RequestExecutionLevel user
InstallDir "$LOCALAPPDATA\Programs\Koharu"
InstallDirRegKey HKCU "${KEY}" "InstallLocation"
VIProductVersion "${NUMBERS}"
VIAddVersionKey ProductName "Koharu"
VIAddVersionKey FileDescription "Koharu Setup"
VIAddVersionKey FileVersion "${VERSION}"
VIAddVersionKey LegalCopyright "MIT OR Apache-2.0"

!define MUI_ICON "..\..\crates\koharu\icons\icon.ico"
!define MUI_UNICON "..\..\crates\koharu\icons\icon.ico"
!define MUI_FINISHPAGE_RUN "$INSTDIR\koharu.exe"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "Russian"
!insertmacro MUI_LANGUAGE "Japanese"

; A program that runs can't be written over.
!macro closed un
Function ${un}closed
  again:
  IfFileExists "$INSTDIR\koharu.exe" 0 free
  ClearErrors
  FileOpen $0 "$INSTDIR\koharu.exe" a
  IfErrors 0 shut
  MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "Koharu is running: close it first." /SD IDCANCEL IDRETRY again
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
  File "..\..\out\windows\Koharu\*"
  WriteUninstaller "$INSTDIR\uninstall.exe"
  CreateShortcut "$SMPROGRAMS\Koharu.lnk" "$INSTDIR\koharu.exe"
  WriteRegStr HKCU "Software\Classes\.khr" "" "Koharu.Project"
  WriteRegStr HKCU "Software\Classes\Koharu.Project" "" "Koharu Project"
  WriteRegStr HKCU "Software\Classes\Koharu.Project\DefaultIcon" "" "$INSTDIR\koharu.exe,0"
  WriteRegStr HKCU "Software\Classes\Koharu.Project\shell\open\command" "" '"$INSTDIR\koharu.exe" "%1"'
  WriteRegStr HKCU "${APP}\shell\open\command" "" '"$INSTDIR\koharu.exe" "%1"'
  WriteRegStr HKCU "${APP}" "FriendlyAppName" "Koharu"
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
  WriteRegStr HKCU "${KEY}" "DisplayName" "Koharu"
  WriteRegStr HKCU "${KEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${KEY}" "DisplayIcon" "$INSTDIR\koharu.exe"
  WriteRegStr HKCU "${KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${KEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKCU "${KEY}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegDWORD HKCU "${KEY}" "NoModify" 1
  WriteRegDWORD HKCU "${KEY}" "NoRepair" 1
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  WriteRegDWORD HKCU "${KEY}" "EstimatedSize" $0
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
SectionEnd

; Projects, settings and models stay.
Section "Uninstall"
  Call un.closed
  Delete "$INSTDIR\*.dll"
  Delete "$INSTDIR\koharu.exe"
  Delete "$INSTDIR\LICENSE-MIT"
  Delete "$INSTDIR\LICENSE-APACHE"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\Koharu.lnk"
  ReadRegStr $0 HKCU "Software\Classes\.khr" ""
  StrCmp $0 "Koharu.Project" 0 +2
  DeleteRegKey HKCU "Software\Classes\.khr"
  DeleteRegKey HKCU "Software\Classes\Koharu.Project"
  DeleteRegKey HKCU "${APP}"
  DeleteRegKey HKCU "${KEY}"
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
SectionEnd
