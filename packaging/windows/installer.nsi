; NSIS installer script for Materializr (Windows x64).
; Invoked by .github/workflows/windows.yml with /D defines:
;   STAGING    - folder holding materializr.exe + runtime DLLs
;   OUTFILE    - output installer path
;   APPVERSION - version/tag string (optional)

!include LogicLib.nsh

!ifndef STAGING
  !define STAGING "..\..\staging\Materializr"
!endif
!ifndef OUTFILE
  !define OUTFILE "Materializr-Setup.exe"
!endif
!ifndef APPVERSION
  !define APPVERSION "dev"
!endif

!define APPNAME "Materializr"
; Name under which Windows knows project files (.mzr, .materializr).
!define PROGID "Materializr.Project"

Name "${APPNAME} ${APPVERSION}"
OutFile "${OUTFILE}"
InstallDir "$PROGRAMFILES64\${APPNAME}"
InstallDirRegKey HKLM "Software\${APPNAME}" "InstallDir"
RequestExecutionLevel admin
SetCompressor /SOLID lzma

Page directory
Page instfiles
UninstPage uninstConfirm
UninstPage instfiles

; Tell Explorer that file types changed, or it shows the old icon and program
; until the next logon. (SHCNE_ASSOCCHANGED, SHCNF_IDLIST)
!macro RefreshFileTypes
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
!macroend

; Offer Materializr for a file type. A program the user already chose for it
; stays the default: the type is only claimed when nobody has it.
!macro RegisterType EXT
  WriteRegStr HKLM "Software\Classes\${EXT}\OpenWithProgids" "${PROGID}" ""
  ReadRegStr $0 HKLM "Software\Classes\${EXT}" ""
  ${If} $0 == ""
    WriteRegStr HKLM "Software\Classes\${EXT}" "" "${PROGID}"
  ${EndIf}
!macroend

!macro UnregisterType EXT
  DeleteRegValue HKLM "Software\Classes\${EXT}\OpenWithProgids" "${PROGID}"
  DeleteRegKey /ifempty HKLM "Software\Classes\${EXT}\OpenWithProgids"
  ReadRegStr $0 HKLM "Software\Classes\${EXT}" ""
  ${If} $0 == "${PROGID}"
    DeleteRegValue HKLM "Software\Classes\${EXT}" ""
  ${EndIf}
  DeleteRegKey /ifempty HKLM "Software\Classes\${EXT}"
!macroend

Section "Install"
  SetOutPath "$INSTDIR"
  File /r "${STAGING}\*.*"

  ; Start Menu shortcuts
  CreateDirectory "$SMPROGRAMS\${APPNAME}"
  CreateShortcut "$SMPROGRAMS\${APPNAME}\${APPNAME}.lnk" "$INSTDIR\materializr.exe"
  CreateShortcut "$SMPROGRAMS\${APPNAME}\Uninstall ${APPNAME}.lnk" "$INSTDIR\Uninstall.exe"

  ; Registry entries for Add/Remove Programs
  WriteRegStr HKLM "Software\${APPNAME}" "InstallDir" "$INSTDIR"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APPNAME}" \
    "DisplayName" "${APPNAME}"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APPNAME}" \
    "DisplayVersion" "${APPVERSION}"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APPNAME}" \
    "UninstallString" "$INSTDIR\Uninstall.exe"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APPNAME}" \
    "DisplayIcon" "$INSTDIR\materializr.exe,0"

  ; Project files open with a double-click. Without this Windows asked for a
  ; program, and Materializr was not even in the list.
  WriteRegStr HKLM "Software\Classes\${PROGID}" "" "Materializr Project"
  WriteRegStr HKLM "Software\Classes\${PROGID}\DefaultIcon" "" "$INSTDIR\materializr.exe,0"
  WriteRegStr HKLM "Software\Classes\${PROGID}\shell\open\command" "" \
    '"$INSTDIR\materializr.exe" "%1"'
  !insertmacro RegisterType ".mzr"
  !insertmacro RegisterType ".materializr"
  !insertmacro RefreshFileTypes

  WriteUninstaller "$INSTDIR\Uninstall.exe"
SectionEnd

Section "Uninstall"
  Delete "$SMPROGRAMS\${APPNAME}\${APPNAME}.lnk"
  Delete "$SMPROGRAMS\${APPNAME}\Uninstall ${APPNAME}.lnk"
  RMDir "$SMPROGRAMS\${APPNAME}"
  RMDir /r "$INSTDIR"
  !insertmacro UnregisterType ".mzr"
  !insertmacro UnregisterType ".materializr"
  DeleteRegKey HKLM "Software\Classes\${PROGID}"
  !insertmacro RefreshFileTypes
  DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APPNAME}"
  DeleteRegKey HKLM "Software\${APPNAME}"
SectionEnd
