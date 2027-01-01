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
!include Win\COM.nsh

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

; ${RESULT} is 1 if files are in the folder that all versions with an installer have, and hardly anything else has together.
; Up to 0.7.0 there was SDL in place of Qt.
!macro LookForFiles FOLDER RESULT
    StrCpy ${RESULT} 0
    ${If} ${FileExists} "${FOLDER}\fonts\NotoEmoji-Regular.ttf"
    ${AndIf} ${FileExists} "${FOLDER}\dictionaries\cs_CZ.aff"
        ${If} ${FileExists} "${FOLDER}\Qt6Widgets.dll"
        ${OrIf} ${FileExists} "${FOLDER}\SDL3_mixer.dll"
            StrCpy ${RESULT} 1
        ${EndIf}
    ${EndIf}
!macroend

; $0 is 1 if there is something in the folder, but no Tree MD, and 0 otherwise.
Function LookIntoFolder
    ${DirState} "$INSTDIR" $0
    ${If} $0 != 1
        StrCpy $0 0
        Return
    ${EndIf}
    ; Neither a file called tree-md.exe nor the registry tells alone: the one may be anybody's, and the folder of the other may
    ; have been moved, and another one be in its place. An installation that has lost its program can be repaired.
    !insertmacro LookForFiles "$INSTDIR" $1
    ${If} $1 == 1
        ReadRegStr $1 HKCU "${KEY}" "InstallLocation"
        ${If} ${FileExists} "$INSTDIR\tree-md.exe"
        ${OrIf} $1 == $INSTDIR
            StrCpy $0 0
        ${EndIf}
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
    WriteRegStr HKCU "${KEY}" "URLInfoAbout" "https://github.com/robertvokac/tree-md"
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

; Removes the shortcut $0 if it does not start a Tree MD any more. That of another installation stays.
Function un.RemoveShortcut
    ${IfNot} ${FileExists} "$0"
        Return
    ${EndIf}
    StrCpy $R2 ""
    !insertmacro ComHlpr_CreateInProcInstance ${CLSID_ShellLink} ${IID_IShellLink} R0 ""
    ${If} $R0 P<> 0
        ${IUnknown::QueryInterface} $R0 '("${IID_IPersistFile}",.R1)'
        ${If} $R1 P<> 0
            ${IPersistFile::Load} $R1 '("$0",${STGM_READ})'
            ${IShellLink::GetPath} $R0 '(.R2,${NSIS_MAX_STRLEN},0,0)'
            ${IUnknown::Release} $R1 ""
        ${EndIf}
        ${IUnknown::Release} $R0 ""
    ${EndIf}
    ${If} $R2 == ""
        ; It does not tell what it starts. Then it goes only if there is no other installation.
        ${If} $1 == 0
            Delete "$0"
        ${EndIf}
    ${Else}
        ${GetParent} "$R2" $R3
        !insertmacro LookForFiles "$R3" $R4
        ${If} $R4 == 0
        ${OrIfNot} ${FileExists} "$R2"
            Delete "$0"
        ${EndIf}
    ${EndIf}
FunctionEnd

Section "Uninstall"
    !insertmacro WaitUntilClosed
    ; Only what was installed: the user may have chosen a folder with other files in it.
    !include "${LISTS}\uninstall.nsh"
    Delete "$INSTDIR\uninstall.exe"
    RMDir "$INSTDIR"
    ; There may be another installation in another folder, which was made later. The registry and the shortcuts are its own then.
    ; So they go if they lead nowhere now. This also holds for an installation that was moved after it was made.
    StrCpy $1 0
    ReadRegStr $0 HKCU "${KEY}" "InstallLocation"
    ${If} $0 != ""
    ${AndIf} ${FileExists} "$0\uninstall.exe"
        !insertmacro LookForFiles "$0" $1
    ${EndIf}
    ${If} $1 == 0
        DeleteRegKey HKCU "${KEY}"
    ${EndIf}
    StrCpy $0 "$SMPROGRAMS\Tree MD.lnk"
    Call un.RemoveShortcut
    StrCpy $0 "$SMPROGRAMS\Tree MD quick note.lnk"
    Call un.RemoveShortcut
    StrCpy $0 "$DESKTOP\Tree MD.lnk"
    Call un.RemoveShortcut
SectionEnd
