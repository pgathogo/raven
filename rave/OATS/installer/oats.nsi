; OATS installer (NSIS 3, MUI2). Build from this folder:
;   makensis oats.nsi
; Optional: /DBRANCH=<branch> /DCOMMIT=<short hash> name the setup file.
;
; Expects the files to install in .\stage (gitignored): OATS.exe (Release), the Qt DLLs and
; plugin folders from windeployqt, bass.dll, sqlite3.dll, libpq.dll and its DLLs,
; stylesheet.qss and vc_redist.x64.exe.
;
; Silent install: OATS-Setup-....exe /S [/D=<folder>]. The settings page is skipped in silent
; mode, so the registry is left as it is.

Unicode true
ManifestDPIAware true
RequestExecutionLevel admin
SetCompressor lzma

!ifndef BRANCH
  !define BRANCH "oats-claude-refactor"
!endif
!ifndef COMMIT
  !define COMMIT "70379d2"
!endif

!define APP_NAME      "OATS"
!define APP_FULLNAME  "Raven OATS"
!define APP_VERSION   "0.1.0.0"
!define PUBLISHER     "Baryonic"
!define STAGE         "stage"
!define SETTINGS_KEY  "SOFTWARE\Baryonic\Raven\OATS"
!define DB_KEY        "SOFTWARE\Baryonic\Raven\Database"
!define UNINST_KEY    "Software\Microsoft\Windows\CurrentVersion\Uninstall\RavenOATS"
!define VCRT_KEY      "SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\X64"
!define VCRT_MIN_BLD  36247   ; build of the bundled vc_redist.x64.exe (14.51.36247)

Name "${APP_FULLNAME} (${BRANCH} ${COMMIT})"
OutFile "OATS-Setup-${BRANCH}-${COMMIT}.exe"
InstallDir "$PROGRAMFILES64\Raven\OATS"
InstallDirRegKey HKLM "${UNINST_KEY}" "InstallLocation"
BrandingText "${APP_FULLNAME} ${BRANCH} ${COMMIT}"

VIProductVersion "${APP_VERSION}"
VIAddVersionKey "ProductName" "${APP_FULLNAME}"
VIAddVersionKey "FileDescription" "${APP_FULLNAME} installer"
VIAddVersionKey "FileVersion" "${APP_VERSION}"
VIAddVersionKey "ProductVersion" "${BRANCH} ${COMMIT}"
VIAddVersionKey "CompanyName" "${PUBLISHER}"
VIAddVersionKey "LegalCopyright" "${PUBLISHER}"

!include "MUI2.nsh"
!include "nsDialogs.nsh"
!include "LogicLib.nsh"
!include "x64.nsh"

!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_NOREBOOTSUPPORT

; ---------------------------------------------------------------- pages
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
Page custom SettingsPageCreate SettingsPageLeave
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"

; ---------------------------------------------------------------- settings page
Var Dlg
Var hUser
Var hPass
Var hStation
Var hServer
Var hPort
Var hDb
Var InUser
Var InPass
Var InStation
Var InServer
Var InPort
Var InDb

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "OATS needs 64-bit Windows."
    Abort
  ${EndIf}
  SetRegView 64
FunctionEnd

; Values already on this machine are shown (except the password). An empty field keeps
; the value that is already in the registry.
Function SettingsPageCreate
  !insertmacro MUI_HEADER_TEXT "OATS settings" "Login, station and cluster server (HKLM\${SETTINGS_KEY})"

  SetRegView 64
  ReadRegStr $InUser    HKLM "${SETTINGS_KEY}" "username"
  ReadRegStr $InStation HKLM "${SETTINGS_KEY}" "station_code"
  ReadRegStr $InServer  HKLM "${DB_KEY}" "clusterserver"
  ReadRegDWORD $InPort  HKLM "${DB_KEY}" "clusterport"
  ReadRegStr $InDb      HKLM "${DB_KEY}" "clusterdb"
  ${If} $InPort == "0"
    StrCpy $InPort ""
  ${EndIf}

  nsDialogs::Create 1018
  Pop $Dlg
  ${If} $Dlg == error
    Abort
  ${EndIf}

  ${NSD_CreateLabel} 0 0 100% 20u "Leave a field empty to keep the value already set on this computer. These settings can be changed later in the registry (see oats_registry_template.reg in the install folder)."
  Pop $0

  ${NSD_CreateLabel} 0 26u 30% 12u "Username:"
  Pop $0
  ${NSD_CreateText} 32% 24u 68% 12u "$InUser"
  Pop $hUser

  ${NSD_CreateLabel} 0 42u 30% 12u "Password:"
  Pop $0
  ${NSD_CreatePassword} 32% 40u 68% 12u ""
  Pop $hPass

  ${NSD_CreateLabel} 0 58u 30% 12u "Station code:"
  Pop $0
  ${NSD_CreateText} 32% 56u 68% 12u "$InStation"
  Pop $hStation

  ${NSD_CreateGroupBox} 0 76u 100% 62u "Cluster server (PostgreSQL)"
  Pop $0

  ${NSD_CreateLabel} 4% 90u 28% 12u "Server (host or IP):"
  Pop $0
  ${NSD_CreateText} 32% 88u 64% 12u "$InServer"
  Pop $hServer

  ${NSD_CreateLabel} 4% 106u 28% 12u "Port:"
  Pop $0
  ${NSD_CreateNumber} 32% 104u 20% 12u "$InPort"
  Pop $hPort

  ${NSD_CreateLabel} 4% 122u 28% 12u "Database:"
  Pop $0
  ${NSD_CreateText} 32% 120u 64% 12u "$InDb"
  Pop $hDb

  nsDialogs::Show
FunctionEnd

Function SettingsPageLeave
  ${NSD_GetText} $hUser $InUser
  ${NSD_GetText} $hPass $InPass
  ${NSD_GetText} $hStation $InStation
  ${NSD_GetText} $hServer $InServer
  ${NSD_GetText} $hPort $InPort
  ${NSD_GetText} $hDb $InDb

  ${If} $InPort != ""
    IntOp $0 $InPort + 0
    ${If} $0 < 1
    ${OrIf} $0 > 65535
      MessageBox MB_ICONEXCLAMATION "Port must be a number from 1 to 65535."
      Abort
    ${EndIf}
  ${EndIf}
FunctionEnd

!macro WriteIfSet KEY NAME VALUE
  ${If} ${VALUE} != ""
    WriteRegStr HKLM "${KEY}" "${NAME}" "${VALUE}"
  ${EndIf}
!macroend

; ---------------------------------------------------------------- install
Section "OATS" SecMain
  SectionIn RO
  SetRegView 64
  SetShellVarContext all

  ; Microsoft Visual C++ runtime (needed by the Qt DLLs), unless this build or newer is installed
  ReadRegDWORD $0 HKLM "${VCRT_KEY}" "Installed"
  ReadRegDWORD $1 HKLM "${VCRT_KEY}" "Bld"
  ${If} $0 == 1
  ${AndIf} $1 >= ${VCRT_MIN_BLD}
    DetailPrint "Microsoft Visual C++ runtime already installed (build $1)."
  ${Else}
    DetailPrint "Installing the Microsoft Visual C++ runtime..."
    InitPluginsDir
    SetOutPath "$PLUGINSDIR"
    File "${STAGE}\vc_redist.x64.exe"
    ExecWait '"$PLUGINSDIR\vc_redist.x64.exe" /install /quiet /norestart' $2
    DetailPrint "vc_redist.x64.exe exit code: $2"
    ${If} $2 == 3010
      SetRebootFlag true
    ${ElseIf} $2 != 0
    ${AndIf} $2 != 1638
      MessageBox MB_ICONEXCLAMATION "The Microsoft Visual C++ runtime setup returned $2. OATS may not start until it is installed."
    ${EndIf}
  ${EndIf}

  SetOutPath "$INSTDIR"
  File /r /x vc_redist.x64.exe "${STAGE}\*.*"
  File "oats_registry_template.reg"
  SetOverwrite off   ; keep an oats.ini edited on this computer
  File "oats.ini"
  SetOverwrite on

  ; OATS writes to its own folder (log\, audiocache.db, cart and jingle files): let users modify it
  nsExec::ExecToLog 'icacls "$INSTDIR" /grant *S-1-5-32-545:(OI)(CI)M /T /C /Q'
  Pop $0

  ; Registry settings from the settings page (empty = keep what is there)
  !insertmacro WriteIfSet "${SETTINGS_KEY}" "username" $InUser
  !insertmacro WriteIfSet "${SETTINGS_KEY}" "password" $InPass
  !insertmacro WriteIfSet "${SETTINGS_KEY}" "station_code" $InStation
  !insertmacro WriteIfSet "${DB_KEY}" "clusterserver" $InServer
  !insertmacro WriteIfSet "${DB_KEY}" "clusterdb" $InDb
  ${If} $InPort != ""
    WriteRegDWORD HKLM "${DB_KEY}" "clusterport" $InPort
  ${EndIf}

  ; Shortcuts: the working folder must be the install folder (stylesheet.qss, audiocache.db)
  SetOutPath "$INSTDIR"
  CreateDirectory "$SMPROGRAMS\Raven"
  CreateShortcut "$SMPROGRAMS\Raven\OATS.lnk" "$INSTDIR\OATS.exe" "" "$INSTDIR\OATS.exe" 0
  CreateShortcut "$SMPROGRAMS\Raven\Uninstall OATS.lnk" "$INSTDIR\uninstall.exe"
  CreateShortcut "$DESKTOP\OATS.lnk" "$INSTDIR\OATS.exe" "" "$INSTDIR\OATS.exe" 0

  WriteUninstaller "$INSTDIR\uninstall.exe"
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayName" "${APP_FULLNAME}"
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayVersion" "${BRANCH} ${COMMIT}"
  WriteRegStr HKLM "${UNINST_KEY}" "Publisher" "${PUBLISHER}"
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayIcon" "$INSTDIR\OATS.exe"
  WriteRegStr HKLM "${UNINST_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${UNINST_KEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKLM "${UNINST_KEY}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegDWORD HKLM "${UNINST_KEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINST_KEY}" "NoRepair" 1
SectionEnd

; ---------------------------------------------------------------- uninstall
; Removes the program files, shortcuts and the Add/Remove Programs entry. Keeps the log
; folder, files OATS created (audiocache.db, carts, jingles) and the registry settings.
Function un.onInit
  SetRegView 64
FunctionEnd

Section "Uninstall"
  SetRegView 64
  SetShellVarContext all

  Delete "$DESKTOP\OATS.lnk"
  Delete "$SMPROGRAMS\Raven\OATS.lnk"
  Delete "$SMPROGRAMS\Raven\Uninstall OATS.lnk"
  RMDir "$SMPROGRAMS\Raven"

  Delete "$INSTDIR\OATS.exe"
  Delete "$INSTDIR\*.dll"
  Delete "$INSTDIR\stylesheet.qss"
  Delete "$INSTDIR\oats.ini"
  Delete "$INSTDIR\oats_registry_template.reg"
  RMDir /r "$INSTDIR\generic"
  RMDir /r "$INSTDIR\iconengines"
  RMDir /r "$INSTDIR\imageformats"
  RMDir /r "$INSTDIR\networkinformation"
  RMDir /r "$INSTDIR\platforms"
  RMDir /r "$INSTDIR\styles"
  RMDir /r "$INSTDIR\tls"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"            ; only if nothing is left (the log folder is kept)
  RMDir "$INSTDIR\.."         ; Raven folder, only if empty

  DeleteRegKey HKLM "${UNINST_KEY}"
SectionEnd
