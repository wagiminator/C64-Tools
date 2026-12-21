; C64 Cartridge Builder – Windows installer (NSIS 3).
; makensis -DSRC=<folder with cartbuilder.exe and data\> -DOUT=<setup.exe> installer.nsi
; Installs for the current user (no admin rights) into %LOCALAPPDATA%\Programs\C64 Cartridge Builder and puts the
; start-menu shortcut into the folder "C64-Tools", which all tools share.
Unicode true
SetCompressor /SOLID lzma

!ifndef SRC
  !define SRC "..\..\dist\windows"
!endif
!ifndef OUT
  !define OUT "CartBuilder-1.0.0-x64-setup.exe"
!endif
!define PRODUCT "C64 Cartridge Builder"
!define VERSION "1.0.0"
!define PUBLISHER "wagiminator"
!define FOLDER "C64-Tools"
!define UNINSTKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\io.github.wagiminator.CartBuilder"

Name "${PRODUCT}"
OutFile "${OUT}"
InstallDir "$LOCALAPPDATA\Programs\${PRODUCT}"
InstallDirRegKey HKCU "${UNINSTKEY}" "InstallLocation"
RequestExecutionLevel user
BrandingText "${PRODUCT} ${VERSION}"

VIProductVersion "1.0.0.0"
VIAddVersionKey /LANG=0 "ProductName" "${PRODUCT}"
VIAddVersionKey /LANG=0 "CompanyName" "${PUBLISHER}"
VIAddVersionKey /LANG=0 "FileDescription" "${PRODUCT} Setup"
VIAddVersionKey /LANG=0 "FileVersion" "${VERSION}"
VIAddVersionKey /LANG=0 "ProductVersion" "${VERSION}"
VIAddVersionKey /LANG=0 "LegalCopyright" "CC-BY-SA 3.0 wagiminator"

!include "MUI2.nsh"
!define MUI_ICON "cartbuilder.ico"
!define MUI_UNICON "cartbuilder.ico"
!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_RUN "$INSTDIR\cartbuilder.exe"

!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "German"

Function .onInit
  ; installer language follows the Windows display language
  System::Call 'kernel32::GetUserDefaultUILanguage() i .r0'
  IntOp $0 $0 & 0x3FF
  IntCmp $0 7 0 +3 +3
    StrCpy $LANGUAGE 1031
    Goto +2
  StrCpy $LANGUAGE 1033
FunctionEnd

Section "${PRODUCT}"
  SetOutPath "$INSTDIR"
  ; an older version's data is replaced completely
  RMDir /r "$INSTDIR\data"
  File "${SRC}\cartbuilder.exe"
  File /r "${SRC}\data"
  WriteUninstaller "$INSTDIR\uninstall.exe"

  CreateDirectory "$SMPROGRAMS\${FOLDER}"
  CreateShortCut "$SMPROGRAMS\${FOLDER}\${PRODUCT}.lnk" "$INSTDIR\cartbuilder.exe" "" "$INSTDIR\cartbuilder.exe" 0

  WriteRegStr HKCU "${UNINSTKEY}" "DisplayName" "${PRODUCT}"
  WriteRegStr HKCU "${UNINSTKEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${UNINSTKEY}" "Publisher" "${PUBLISHER}"
  WriteRegStr HKCU "${UNINSTKEY}" "DisplayIcon" "$INSTDIR\cartbuilder.exe"
  WriteRegStr HKCU "${UNINSTKEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNINSTKEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKCU "${UNINSTKEY}" "URLInfoAbout" "https://github.com/wagiminator/C64-Tools"
  WriteRegDWORD HKCU "${UNINSTKEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINSTKEY}" "NoRepair" 1
  WriteRegDWORD HKCU "${UNINSTKEY}" "EstimatedSize" 12000
SectionEnd

Section "Uninstall"
  Delete "$INSTDIR\cartbuilder.exe"
  Delete "$INSTDIR\uninstall.exe"
  RMDir /r "$INSTDIR\data"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\${FOLDER}\${PRODUCT}.lnk"
  RMDir "$SMPROGRAMS\${FOLDER}"   ; only removed when empty (the other tools share it)
  DeleteRegKey HKCU "${UNINSTKEY}"
  ; settings in %APPDATA%\wagiminator are kept
SectionEnd
