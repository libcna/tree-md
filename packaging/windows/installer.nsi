; The installer of Tree MD for Windows. tools/package_windows.sh runs it with
;   -DVERSION=<version> -DLISTS=<directory with the lists of files> -DICON=<file> -DOUTPUT=<file>
;
; It installs for one user, so it needs no rights of an administrator. Installing a newer version over an older one
; updates it. A folder that has other files in it and no Tree MD is refused, as files of the same names would be lost: the
; user is offered a folder inside it, and a silent installation (/S) ends with 3. It ends with 2 if Tree MD is running.
; The notes are elsewhere (%LOCALAPPDATA%\tree-md) and are never touched, also not when it is uninstalled.
Unicode true
!include MUI2.nsh
!include FileFunc.nsh
!include LogicLib.nsh

!define KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\Tree MD"

Name "Tree MD"
OutFile "${OUTPUT}"
RequestExecutionLevel user
InstallDir "$LOCALAPPDATA\Programs\Tree MD"
InstallDirRegKey HKCU "${KEY}" "InstallLocation"
SetCompressor /SOLID lzma
BrandingText "Tree MD ${VERSION}"

VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "Tree MD"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "FileDescription" "Installer of Tree MD"
VIAddVersionKey "LegalCopyright" ""

!define MUI_ICON "${ICON}"
!define MUI_UNICON "${ICON}"
!define MUI_FINISHPAGE_RUN "$INSTDIR\tree-md.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Start Tree MD"
!insertmacro MUI_PAGE_COMPONENTS
!define MUI_PAGE_CUSTOMFUNCTION_LEAVE FolderChosen
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

; Windows does not let a program be replaced while it runs, and half an update would be worse than none.
!macro WaitUntilClosed
    ${DoWhile} ${FileExists} "$INSTDIR\tree-md.exe"
        ClearErrors
        FileOpen $0 "$INSTDIR\tree-md.exe" a
        ${IfNot} ${Errors}
            FileClose $0
            ${ExitDo}
        ${EndIf}
        ${If} ${Silent}
            SetErrorLevel 2
            Quit
        ${EndIf}
        ${If} ${Cmd} `MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "Tree MD is running. Close it and press Retry." IDCANCEL`
            Abort
        ${EndIf}
    ${Loop}
!macroend

; $0 is 1 if there is something in the folder, but no Tree MD, and 0 otherwise.
Function LookIntoFolder
    ${DirState} "$INSTDIR" $0
    ${If} $0 != 1
        StrCpy $0 0
        Return
    ${EndIf}
    ${If} ${FileExists} "$INSTDIR\tree-md.exe"
        StrCpy $0 0
        Return
    ${EndIf}
    ; An installation that has lost its program can be repaired. The registry alone does not tell: the folder may have been
    ; moved, and another one be in its place. All versions with an installer have these files.
    ReadRegStr $1 HKCU "${KEY}" "InstallLocation"
    ${If} $1 == $INSTDIR
    ${AndIf} ${FileExists} "$INSTDIR\SDL3_mixer.dll"
    ${AndIf} ${FileExists} "$INSTDIR\fonts\NotoEmoji-Regular.ttf"
    ${AndIf} ${FileExists} "$INSTDIR\dictionaries\cs_CZ.aff"
        StrCpy $0 0
    ${EndIf}
FunctionEnd

Function FolderChosen
    Call LookIntoFolder
    ${DoWhile} $0 == 1
        ${If} ${Cmd} `MessageBox MB_YESNO|MB_ICONEXCLAMATION "There are other files in$\r$\n$INSTDIR$\r$\n$\r$\nTree MD needs a folder of its own. Install it into this one?$\r$\n$INSTDIR\Tree MD" IDNO`
            Abort ; back to the choice of the folder
        ${EndIf}
        ; The folder is read from the field of the page once more after this function, so it has to stand there, too.
        StrCpy $INSTDIR "$INSTDIR\Tree MD"
        FindWindow $1 "#32770" "" $HWNDPARENT
        GetDlgItem $1 $1 1019
        SendMessage $1 ${WM_SETTEXT} 0 "STR:$INSTDIR"
        Call LookIntoFolder
    ${Loop}
FunctionEnd

Section "Tree MD" MAIN
    SectionIn RO
    ; A silent installation has no page to choose the folder. With one it is asked again, before anything is written.
    Call LookIntoFolder
    ${If} $0 == 1
        SetErrorLevel 3
        ${If} ${Silent}
            Quit
        ${EndIf}
        Abort "There are other files in $INSTDIR. Nothing was installed."
    ${EndIf}
    !insertmacro WaitUntilClosed
    ; What the version that is updated has installed and this one does not have, so that it does not stay for ever. Only if that
    ; version is known to be in this very folder, which LookIntoFolder has found to be one of Tree MD: files of these names in
    ; any other place are those of the user.
    ReadRegStr $1 HKCU "${KEY}" "InstallLocation"
    ReadRegStr $2 HKCU "${KEY}" "DisplayVersion"
    ${If} $1 == $INSTDIR
        !include "${LISTS}\removed.nsh"
    ${EndIf}
    !include "${LISTS}\install.nsh"
    SetOutPath "$INSTDIR"
    WriteUninstaller "$INSTDIR\uninstall.exe"
    CreateShortcut "$SMPROGRAMS\Tree MD.lnk" "$INSTDIR\tree-md.exe" "" "$INSTDIR\tree-md.exe" 0 SW_SHOWNORMAL "" "Markdown notes in trees"
    WriteRegStr HKCU "${KEY}" "DisplayName" "Tree MD"
    WriteRegStr HKCU "${KEY}" "DisplayVersion" "${VERSION}"
    WriteRegStr HKCU "${KEY}" "DisplayIcon" "$INSTDIR\tree-md.exe"
    WriteRegStr HKCU "${KEY}" "Publisher" "libcna"
    WriteRegStr HKCU "${KEY}" "URLInfoAbout" "https://github.com/libcna/tree-md"
    WriteRegStr HKCU "${KEY}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "${KEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
    WriteRegStr HKCU "${KEY}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
    WriteRegDWORD HKCU "${KEY}" "NoModify" 1
    WriteRegDWORD HKCU "${KEY}" "NoRepair" 1
    ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
    IntFmt $0 "0x%08X" $0
    WriteRegDWORD HKCU "${KEY}" "EstimatedSize" "$0"
SectionEnd

Section /o "Quick note in the start menu" QUICK
    CreateShortcut "$SMPROGRAMS\Tree MD quick note.lnk" "$INSTDIR\tree-md.exe" "--capture" "$INSTDIR\tree-md.exe" 0 SW_SHOWNORMAL "" "Writes a note into the Inbox"
SectionEnd

Section /o "Shortcut on the desktop" DESKTOP
    CreateShortcut "$DESKTOP\Tree MD.lnk" "$INSTDIR\tree-md.exe"
SectionEnd

!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
    !insertmacro MUI_DESCRIPTION_TEXT ${MAIN} "The program and its entry in the start menu."
    !insertmacro MUI_DESCRIPTION_TEXT ${QUICK} "An entry that opens a small window for a note. A key can be given to it in its properties."
    !insertmacro MUI_DESCRIPTION_TEXT ${DESKTOP} "Starts Tree MD from the desktop."
!insertmacro MUI_FUNCTION_DESCRIPTION_END

Section "Uninstall"
    !insertmacro WaitUntilClosed
    ; Only what was installed: the user may have chosen a folder with other files in it.
    !include "${LISTS}\uninstall.nsh"
    Delete "$INSTDIR\uninstall.exe"
    RMDir "$INSTDIR"
    Delete "$SMPROGRAMS\Tree MD.lnk"
    Delete "$SMPROGRAMS\Tree MD quick note.lnk"
    Delete "$DESKTOP\Tree MD.lnk"
    DeleteRegKey HKCU "${KEY}"
SectionEnd
