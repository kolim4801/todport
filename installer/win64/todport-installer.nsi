; Throne of Darkness native Windows port installer (NSIS 3).
Unicode true

!include "MUI2.nsh"
!include "nsDialogs.nsh"
!include "FileFunc.nsh"
!include "LogicLib.nsh"

!define PRODUCT "Throne of Darkness"
!define PORT_KEY "Software\ThroneOfDarknessPort"
!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\ThroneOfDarknessPort"
!define GOG_KEY "GOG.com\Games\2060341617"
!define GOG_FALLBACK "C:\GOG Games\Throne of Darkness"
!define PROFILE_DIR "$LOCALAPPDATA\Throne of Darkness\Profiles"

Name "${PRODUCT} (${TOD_VERSION})"
OutFile "${TOD_OUT_EXE}"
InstallDir "$LOCALAPPDATA\Throne of Darkness"
InstallDirRegKey HKCU "${PORT_KEY}" "InstallDir"
RequestExecutionLevel user
SetCompressor /SOLID lzma

VIProductVersion "${TOD_VERSION}.0"
VIAddVersionKey "ProductName" "${PRODUCT} Native Port"
VIAddVersionKey "ProductVersion" "${TOD_VERSION}"
VIAddVersionKey "FileDescription" "${PRODUCT} Native Port Installer"
VIAddVersionKey "FileVersion" "${TOD_VERSION}"
VIAddVersionKey "LegalCopyright" "See LICENSE and CREDITS.md"

Var GameDir
Var Display
Var Difficulty
Var Fullscreen
Var Coop
Var ValidationError
Var GameDirField
Var DisplayField
Var DisplayIndex
Var DifficultyField
Var DifficultyIndex
Var FullscreenField
Var CoopField

!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_RUN "$INSTDIR\bin\todport.exe"
!define MUI_FINISHPAGE_RUN_PARAMETERS '--settings $\"$INSTDIR\settings.ini$\"'
!define MUI_FINISHPAGE_RUN_TEXT "Run Throne of Darkness"
!define MUI_FINISHPAGE_SHOWREADME "$INSTDIR\README-WINDOWS.txt"
!define MUI_FINISHPAGE_SHOWREADME_TEXT "View the Windows README"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${TOD_STAGE}\LICENSE"
!insertmacro MUI_PAGE_DIRECTORY
Page custom GameDisplayPage GameDisplayLeave
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

!macro RequireArchive ARCHIVE
  StrCpy $ValidationError "The selected GOG folder is missing LotFiles\${ARCHIVE}."
  IfFileExists "$GameDir\LotFiles\${ARCHIVE}" 0 invalid
  IfFileExists "$GameDir\LotFiles\${ARCHIVE}\*.*" invalid 0
!macroend

Function ValidateGameDir
  StrCpy $ValidationError "Select the GOG Throne of Darkness folder."
  StrCmp $GameDir "" invalid

  !insertmacro RequireArchive "Base.lot"
  !insertmacro RequireArchive "Patch2.lot"
  !insertmacro RequireArchive "World.lot"
  !insertmacro RequireArchive "Characters.lot"
  !insertmacro RequireArchive "Config.lot"
  !insertmacro RequireArchive "LoadSequence.lot"
  !insertmacro RequireArchive "Quests.lot"
  !insertmacro RequireArchive "Samurai.lot"
  !insertmacro RequireArchive "Stream.lot"
  StrCpy $ValidationError ""
invalid:
FunctionEnd

!macro TryGogRegistry KEY
  ReadRegStr $GameDir HKLM "${KEY}" "path"
  Call ValidateGameDir
  StrCmp $ValidationError "" found
!macroend

Function DetectGameDir
  SetRegView 64
  !insertmacro TryGogRegistry "SOFTWARE\WOW6432Node\${GOG_KEY}"
  SetRegView 32
  !insertmacro TryGogRegistry "SOFTWARE\WOW6432Node\${GOG_KEY}"
  !insertmacro TryGogRegistry "SOFTWARE\${GOG_KEY}"
  SetRegView 64
  !insertmacro TryGogRegistry "SOFTWARE\${GOG_KEY}"

  StrCpy $GameDir "${GOG_FALLBACK}"
  Call ValidateGameDir
  StrCmp $ValidationError "" found
  StrCpy $GameDir "C:\Program Files (x86)\GOG Galaxy\Games\Throne of Darkness"
  Call ValidateGameDir
  StrCmp $ValidationError "" found
  StrCpy $GameDir "${GOG_FALLBACK}"

found:
  SetRegView 32
FunctionEnd

Function ValidateSettings
  Call ValidateGameDir
  StrCmp $ValidationError "" 0 done

  Call ValidateInstallMarkers
  StrCmp $ValidationError "" 0 done

  ; Compare directory prefixes at a path boundary to protect the GOG files.
  StrCpy $ValidationError "Choose separate, non-overlapping folders for the port and the GOG game."
  ClearErrors
  GetFullPathName $0 "$GameDir\."
  IfErrors 0 +2
  StrCpy $0 $GameDir
  ClearErrors
  GetFullPathName $1 "$INSTDIR\."
  IfErrors 0 +2
  StrCpy $1 $INSTDIR
  StrCpy $2 $0 1 -1
  ${If} $2 != "\"
    StrCpy $0 "$0\"
  ${EndIf}
  StrCpy $2 $1 1 -1
  ${If} $2 != "\"
    StrCpy $1 "$1\"
  ${EndIf}
  StrLen $2 $0
  StrCpy $3 $1 $2
  ${If} $3 == $0
    Goto done
  ${EndIf}
  StrLen $2 $1
  StrCpy $3 $0 $2
  ${If} $3 == $1
    Goto done
  ${EndIf}
  StrCpy $ValidationError ""
done:
FunctionEnd

Function ValidateInstallMarkers
  StrCpy $ValidationError "Choose separate, non-overlapping folders for the port and the GOG game."
  ; Existence checks follow junctions and symlinks that lexical path comparisons miss.
  IfFileExists "$INSTDIR\LotFiles\*.*" done
  IfFileExists "$INSTDIR\LotFiles\Base.lot" done
  IfFileExists "$INSTDIR\goggame-2060341617.info" done
  IfFileExists "$INSTDIR\goggame-2060341617.hashdb" done
  StrCpy $ValidationError ""
done:
FunctionEnd

Function .onInit
  SetShellVarContext current
  StrCpy $Display "sharp2x"
  StrCpy $DisplayIndex 0
!ifdef TOD_WITH_MODS
  StrCpy $Difficulty "easy"
!else
  StrCpy $Difficulty "base"
!endif
  StrCpy $DifficultyIndex 0
  StrCpy $Fullscreen 1
  StrCpy $Coop 1
  Call DetectGameDir

  IfSilent 0 done
  ${GetParameters} $R0
  ${GetOptions} $R0 "/GOGDIR=" $R1
  ${IfNot} ${Errors}
    StrCpy $GameDir $R1
  ${EndIf}

  ${GetOptions} $R0 "/DISPLAY=" $R1
  ${If} $R1 S== "sharp2x"
  ${OrIf} $R1 S== "linear"
  ${OrIf} $R1 S== "crt"
  ${OrIf} $R1 S== "sharp"
    StrCpy $Display $R1
  ${EndIf}

!ifdef TOD_WITH_MODS
  ${GetOptions} $R0 "/DIFFICULTY=" $R1
  ${If} $R1 S== "easy"
  ${OrIf} $R1 S== "medium"
  ${OrIf} $R1 S== "hard"
  ${OrIf} $R1 S== "base"
    StrCpy $Difficulty $R1
  ${EndIf}
!endif

  ${GetOptions} $R0 "/FULLSCREEN=" $R1
  ${If} $R1 == "0"
  ${OrIf} $R1 == "1"
    StrCpy $Fullscreen $R1
  ${EndIf}

  ${GetOptions} $R0 "/COOP=" $R1
  ${If} $R1 == "1"
  ${OrIf} $R1 == "2"
  ${OrIf} $R1 == "3"
  ${OrIf} $R1 == "4"
    StrCpy $Coop $R1
  ${EndIf}

  Call ValidateSettings
  ${If} $ValidationError != ""
    SetErrorLevel 2
    Abort
  ${EndIf}
done:
FunctionEnd

Function GameDisplayPage
  !insertmacro MUI_HEADER_TEXT "Game & Display" "Select your GOG game folder and play settings."
  nsDialogs::Create 1018
  Pop $0
  StrCmp $0 error 0 +2
    Abort

  ${NSD_CreateLabel} 0 0 100% 12u "GOG Throne of Darkness folder"
  Pop $0
  ${NSD_CreateDirRequest} 0 14u 75% 13u "$GameDir"
  Pop $GameDirField
  ${NSD_CreateBrowseButton} 77% 13u 23% 15u "Browse..."
  Pop $0
  ${NSD_OnClick} $0 BrowseGameDir

  ${NSD_CreateLabel} 0 36u 35% 12u "Display"
  Pop $0
  ${NSD_CreateDropList} 37% 34u 63% 70u ""
  Pop $DisplayField
  ${NSD_CB_AddString} $DisplayField "Sharp 2x (recommended)"
  ${NSD_CB_AddString} $DisplayField "Linear (smooth)"
  ${NSD_CB_AddString} $DisplayField "CRT scanlines"
  ${NSD_CB_AddString} $DisplayField "Sharp pixels"
  SendMessage $DisplayField ${CB_SETCURSEL} $DisplayIndex 0

  ${NSD_CreateLabel} 0 56u 35% 12u "Difficulty"
  Pop $0
  ${NSD_CreateDropList} 37% 54u 63% 70u ""
  Pop $DifficultyField
!ifdef TOD_WITH_MODS
  ${NSD_CB_AddString} $DifficultyField "Easy (Aklimovich v1.8)"
  ${NSD_CB_AddString} $DifficultyField "Medium"
  ${NSD_CB_AddString} $DifficultyField "Hard"
  ${NSD_CB_AddString} $DifficultyField "Original"
!else
  ${NSD_CB_AddString} $DifficultyField "Original (base)"
!endif
  SendMessage $DifficultyField ${CB_SETCURSEL} $DifficultyIndex 0

  ${NSD_CreateCheckbox} 0 75u 100% 12u "Fullscreen"
  Pop $FullscreenField
  ${NSD_SetState} $FullscreenField $Fullscreen

  ${NSD_CreateLabel} 0 96u 35% 12u "Local co-op players"
  Pop $0
  ${NSD_CreateDropList} 37% 94u 63% 65u ""
  Pop $CoopField
  ${NSD_CB_AddString} $CoopField "1"
  ${NSD_CB_AddString} $CoopField "2"
  ${NSD_CB_AddString} $CoopField "3"
  ${NSD_CB_AddString} $CoopField "4"
  ${NSD_CB_SelectStringExact} $CoopField $Coop
  nsDialogs::Show
FunctionEnd

Function BrowseGameDir
  Pop $0
  ${NSD_GetText} $GameDirField $0
  nsDialogs::SelectFolderDialog "Select the GOG Throne of Darkness folder" "$0"
  Pop $0
  ${If} $0 != "error"
    ${NSD_SetText} $GameDirField $0
  ${EndIf}
FunctionEnd

Function GameDisplayLeave
  ${NSD_GetText} $GameDirField $GameDir
  Call ValidateSettings
  ${If} $ValidationError != ""
    MessageBox MB_OK|MB_ICONEXCLAMATION "$ValidationError"
    Abort
  ${EndIf}

  SendMessage $DisplayField ${CB_GETCURSEL} 0 0 $DisplayIndex
  ${Switch} $DisplayIndex
    ${Case} 0
      StrCpy $Display "sharp2x"
      ${Break}
    ${Case} 1
      StrCpy $Display "linear"
      ${Break}
    ${Case} 2
      StrCpy $Display "crt"
      ${Break}
    ${Case} 3
      StrCpy $Display "sharp"
      ${Break}
  ${EndSwitch}

!ifdef TOD_WITH_MODS
  SendMessage $DifficultyField ${CB_GETCURSEL} 0 0 $DifficultyIndex
  ${Switch} $DifficultyIndex
    ${Case} 0
      StrCpy $Difficulty "easy"
      ${Break}
    ${Case} 1
      StrCpy $Difficulty "medium"
      ${Break}
    ${Case} 2
      StrCpy $Difficulty "hard"
      ${Break}
    ${Case} 3
      StrCpy $Difficulty "base"
      ${Break}
  ${EndSwitch}
!endif

  ${NSD_GetState} $FullscreenField $Fullscreen
  ${NSD_GetText} $CoopField $Coop
FunctionEnd

; Write the UTF-16 text in $1 to the open settings file handle in $0.
Function WriteSettingsUtf8
  ; CP_UTF8 with WC_ERR_INVALID_CHARS rejects malformed UTF-16.
  System::Call 'kernel32::WideCharToMultiByte(i 65001, i 0x80, w r1, i -1, p 0, i 0, p 0, p 0) i.r3'
  StrCmp $3 0 failed
  System::Alloc $3
  Pop $2
  StrCmp $2 0 failed
  System::Call 'kernel32::WideCharToMultiByte(i 65001, i 0x80, w r1, i -1, p r2, i r3, p 0, p 0) i.r4'
  StrCmp $4 $3 0 free_failed
  IntOp $3 $3 - 1 ; Exclude the terminating NUL from the file.
  System::Call 'kernel32::WriteFile(p r0, p r2, i r3, *i .r5, p 0) i.r4'
  StrCmp $4 0 free_failed
  StrCmp $5 $3 0 free_failed
  System::Free $2
  Return

free_failed:
  System::Free $2
failed:
  SetErrors
FunctionEnd

!macro WriteSettingsText TEXT
  StrCpy $1 "${TEXT}"
  Call WriteSettingsUtf8
  IfErrors close_failed_settings
!macroend

Function WriteSettings
  ; Publish the file only after all writes and the close have succeeded.
  ClearErrors
  GetTempFileName $6 "$INSTDIR"
  IfErrors failed
  ; GENERIC_WRITE, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL.
  System::Call 'kernel32::CreateFileW(w r6, i 0x40000000, i 0, p 0, i 3, i 0x80, p 0) p.r0'
  StrCmp $0 -1 discard_settings

  !insertmacro WriteSettingsText "[video]$\r$\nwidth=800$\r$\nheight=600$\r$\nfullscreen=$Fullscreen$\r$\n"
  !insertmacro WriteSettingsText "scale=1$\r$\ndisplay=$Display$\r$\nvsync=1$\r$\n$\r$\n[game]$\r$\ndir=$GameDir$\r$\n"
!ifdef TOD_WITH_MODS
  ${If} $Difficulty != "base"
    !insertmacro WriteSettingsText "mod_dir=$INSTDIR\mods\aklimovich-1.8$\r$\n"
  ${EndIf}
!endif
  !insertmacro WriteSettingsText "difficulty=$Difficulty$\r$\ncoop=$Coop$\r$\nendgame=0$\r$\nprofile_dir=${PROFILE_DIR}$\r$\n"

  System::Call 'kernel32::CloseHandle(p r0) i.r4'
  StrCmp $4 0 discard_settings
  ; MOVEFILE_REPLACE_EXISTING replaces settings.ini on the same volume.
  System::Call 'kernel32::MoveFileExW(w r6, w "$INSTDIR\settings.ini", i 1) i.r4'
  StrCmp $4 0 discard_settings
  Return

close_failed_settings:
  System::Call 'kernel32::CloseHandle(p r0)'
discard_settings:
  Delete "$6"
failed:
  SetErrors
FunctionEnd

!macro CreateGameShortcuts DIRECTORY
  CreateShortCut "${DIRECTORY}\${PRODUCT}.lnk" "$INSTDIR\bin\todport.exe" '--settings "$INSTDIR\settings.ini"'
  CreateShortCut "${DIRECTORY}\${PRODUCT} (Procedural Endgame).lnk" "$INSTDIR\bin\todport.exe" '--settings "$INSTDIR\settings.ini" --endgame'
  CreateShortCut "${DIRECTORY}\${PRODUCT} (Continue Autosave).lnk" "$INSTDIR\bin\todport.exe" '--settings "$INSTDIR\settings.ini" --continue'
!macroend

!macro RemoveGameShortcuts DIRECTORY
  Delete "${DIRECTORY}\${PRODUCT}.lnk"
  Delete "${DIRECTORY}\${PRODUCT} (Procedural Endgame).lnk"
  Delete "${DIRECTORY}\${PRODUCT} (Continue Autosave).lnk"
!macroend

Section "Throne of Darkness Native Port"
  SectionIn RO
  Call ValidateInstallMarkers
  StrCmp $ValidationError "" +4
  MessageBox MB_OK|MB_ICONSTOP "$ValidationError" /SD IDOK
  SetErrorLevel 2
  Abort
  ClearErrors
  SetOutPath "$INSTDIR\bin"
  File "${TOD_STAGE}\bin\todport.exe"
  File "${TOD_STAGE}\bin\SDL2.dll"

  SetOutPath "$INSTDIR"
  File "${TOD_STAGE}\README.md"
  File "${TOD_STAGE}\LICENSE"
  File "${TOD_STAGE}\CREDITS.md"
  File "${TOD_STAGE}\README-WINDOWS.txt"

!ifdef TOD_WITH_MODS
  SetOutPath "$INSTDIR\mods\aklimovich-1.8"
  File /r "${TOD_STAGE}\mods\aklimovich-1.8\*"
  !if /FileExists "${TOD_STAGE}\mods\extras\thronepatch132beta.zip"
    SetOutPath "$INSTDIR\mods\extras"
    File "${TOD_STAGE}\mods\extras\thronepatch132beta.zip"
  !endif
!endif

  SetOutPath "$INSTDIR"
  CreateDirectory "${PROFILE_DIR}"
  IfErrors install_failed

  Call WriteSettings
  IfErrors install_failed

  FileOpen $0 "$INSTDIR\Play.bat" w
  IfErrors install_failed
  FileWrite $0 '@echo off$\r$\ncd /d "%~dp0"$\r$\nbin\todport.exe --settings settings.ini %*$\r$\n'
  FileClose $0
  IfErrors install_failed

  WriteUninstaller "$INSTDIR\Uninstall.exe"
  CreateDirectory "$SMPROGRAMS\${PRODUCT}"
  ; CreateShortCut takes its working directory from SetOutPath.
  !insertmacro CreateGameShortcuts "$SMPROGRAMS\${PRODUCT}"
  !insertmacro CreateGameShortcuts "$DESKTOP"
  CreateShortCut "$SMPROGRAMS\${PRODUCT}\Uninstall.lnk" "$INSTDIR\Uninstall.exe"
  IfErrors install_failed

  WriteRegStr HKCU "${PORT_KEY}" "InstallDir" "$INSTDIR"
!ifdef TOD_WITH_MODS
  WriteRegDWORD HKCU "${PORT_KEY}" "ModsInstalled" 1
!endif
  WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayName" "${PRODUCT} Native Port"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayVersion" "${TOD_VERSION}"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\bin\todport.exe"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoRepair" 1
  IfErrors install_failed
  Goto done

install_failed:
  MessageBox MB_OK|MB_ICONSTOP "Could not complete the Throne of Darkness port installation." /SD IDOK
  SetErrorLevel 1
  Abort
done:
SectionEnd

Section "Uninstall"
  SetShellVarContext current
  !insertmacro RemoveGameShortcuts "$SMPROGRAMS\${PRODUCT}"
  !insertmacro RemoveGameShortcuts "$DESKTOP"
  Delete "$SMPROGRAMS\${PRODUCT}\Uninstall.lnk"
  RMDir "$SMPROGRAMS\${PRODUCT}"

  Delete "$INSTDIR\bin\todport.exe"
  Delete "$INSTDIR\bin\SDL2.dll"
  RMDir "$INSTDIR\bin"
  ReadRegDWORD $0 HKCU "${PORT_KEY}" "ModsInstalled"
  ${If} $0 == 1
    RMDir /r "$INSTDIR\mods\aklimovich-1.8"
    Delete "$INSTDIR\mods\extras\thronepatch132beta.zip"
    RMDir "$INSTDIR\mods\extras"
    RMDir "$INSTDIR\mods"
  ${EndIf}

  Delete "$INSTDIR\README.md"
  Delete "$INSTDIR\LICENSE"
  Delete "$INSTDIR\CREDITS.md"
  Delete "$INSTDIR\README-WINDOWS.txt"
  Delete "$INSTDIR\settings.ini"
  Delete "$INSTDIR\Play.bat"
  Delete "$INSTDIR\Uninstall.exe"
  DeleteRegKey HKCU "${UNINSTALL_KEY}"
  DeleteRegKey HKCU "${PORT_KEY}"
  RMDir "$INSTDIR"
SectionEnd
