; Instalador NSIS de Mint Ink Toolbar para Windows 10/11 (x86_64).
;
; No se invoca directamente: usa packaging/windows/build-installer.sh, que
; define APP_VERSION, SRC_DIR y OUTFILE.

Unicode true

!include "MUI2.nsh"
!include "FileFunc.nsh"

!ifndef APP_VERSION
    !define APP_VERSION "0.0.0"
!endif
!ifndef SRC_DIR
    !error "Falta /DSRC_DIR=<directorio con el runtime empaquetado>"
!endif
!ifndef OUTFILE
    !define OUTFILE "MintInkToolbar-${APP_VERSION}-setup.exe"
!endif

!define APP_NAME "Mint Ink Toolbar"
!define APP_EXE "mint-ink-toolbar.exe"
!define APP_PUBLISHER "Gabriel Gonzalez"
!define APP_URL "https://github.com/gabriel-gonz/inking_tool_linux"
!define APP_REG_KEY "Software\MintInkToolbar"
!define UNINST_REG_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\MintInkToolbar"

!ifndef APP_ICON
    !define APP_ICON "${__FILEDIR__}/../../assets/mint-ink-toolbar.ico"
!endif

Name "${APP_NAME}"
OutFile "${OUTFILE}"
InstallDir "$PROGRAMFILES64\${APP_NAME}"
InstallDirRegKey HKLM "${APP_REG_KEY}" "InstallDir"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
SetCompressorDictSize 32

VIProductVersion "${APP_VERSION}.0"
VIAddVersionKey "ProductName" "${APP_NAME}"
VIAddVersionKey "FileDescription" "${APP_NAME} - instalador"
VIAddVersionKey "FileVersion" "${APP_VERSION}"
VIAddVersionKey "ProductVersion" "${APP_VERSION}"
VIAddVersionKey "CompanyName" "${APP_PUBLISHER}"
VIAddVersionKey "LegalCopyright" "MIT License"

!define MUI_ABORTWARNING
!define MUI_ICON "${APP_ICON}"
!define MUI_UNICON "${APP_ICON}"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN "$INSTDIR\${APP_EXE}"
!define MUI_FINISHPAGE_RUN_TEXT "Ejecutar ${APP_NAME}"
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "Spanish"
!insertmacro MUI_LANGUAGE "English"

Section "Mint Ink Toolbar" SecMain
    SetShellVarContext all
    SetOutPath "$INSTDIR"

    File /r "${SRC_DIR}\*.*"

    ; Instala el plugin en las ubicaciones oficiales de ONLYOFFICE Desktop Editors.
    ; El nombre de carpeta es el GUID sin el prefijo "asc.".
    IfFileExists "${SRC_DIR}\onlyoffice-plugin\config.json" 0 onlyoffice_plugin_done
    SetOutPath "$PROGRAMFILES64\ONLYOFFICE\DesktopEditors\editors\sdkjs-plugins\{8B6C3D72-9E41-4B8B-A1F4-6D2F0C7A915E}"
    File /r "${SRC_DIR}\onlyoffice-plugin\*.*"
    SetOutPath "$LOCALAPPDATA\ONLYOFFICE\DesktopEditors\data\sdkjs-plugins\{8B6C3D72-9E41-4B8B-A1F4-6D2F0C7A915E}"
    File /r "${SRC_DIR}\onlyoffice-plugin\*.*"
onlyoffice_plugin_done:

    WriteUninstaller "$INSTDIR\Uninstall.exe"

    CreateDirectory "$SMPROGRAMS\${APP_NAME}"
    CreateShortCut "$SMPROGRAMS\${APP_NAME}\${APP_NAME}.lnk" \
        "$INSTDIR\${APP_EXE}" "" "$INSTDIR\${APP_EXE}" 0 SW_SHOWNORMAL "" \
        "Anotacion en pantalla y cronometro de presentacion"
    CreateShortCut "$DESKTOP\${APP_NAME}.lnk" \
        "$INSTDIR\${APP_EXE}" "" "$INSTDIR\${APP_EXE}" 0 SW_SHOWNORMAL "" \
        "Anotacion en pantalla y cronometro de presentacion"

    WriteRegStr HKLM "${APP_REG_KEY}" "InstallDir" "$INSTDIR"
    WriteRegStr HKLM "${APP_REG_KEY}" "Version" "${APP_VERSION}"

    WriteRegStr HKLM "${UNINST_REG_KEY}" "DisplayName" "${APP_NAME}"
    WriteRegStr HKLM "${UNINST_REG_KEY}" "DisplayVersion" "${APP_VERSION}"
    WriteRegStr HKLM "${UNINST_REG_KEY}" "Publisher" "${APP_PUBLISHER}"
    WriteRegStr HKLM "${UNINST_REG_KEY}" "URLInfoAbout" "${APP_URL}"
    WriteRegStr HKLM "${UNINST_REG_KEY}" "DisplayIcon" "$INSTDIR\${APP_EXE}"
    WriteRegStr HKLM "${UNINST_REG_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
    WriteRegStr HKLM "${UNINST_REG_KEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
    WriteRegDWORD HKLM "${UNINST_REG_KEY}" "NoModify" 1
    WriteRegDWORD HKLM "${UNINST_REG_KEY}" "NoRepair" 1

    ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
    IntFmt $0 "0x%08X" $0
    WriteRegDWORD HKLM "${UNINST_REG_KEY}" "EstimatedSize" "$0"
SectionEnd

Section "Uninstall"
    SetShellVarContext all
    Delete "$DESKTOP\${APP_NAME}.lnk"
    RMDir /r "$SMPROGRAMS\${APP_NAME}"
    RMDir /r "$INSTDIR"
    RMDir /r "$PROGRAMFILES64\ONLYOFFICE\DesktopEditors\editors\sdkjs-plugins\{8B6C3D72-9E41-4B8B-A1F4-6D2F0C7A915E}"
    RMDir /r "$LOCALAPPDATA\ONLYOFFICE\DesktopEditors\data\sdkjs-plugins\{8B6C3D72-9E41-4B8B-A1F4-6D2F0C7A915E}"

    DeleteRegKey HKLM "${UNINST_REG_KEY}"
    DeleteRegKey HKLM "${APP_REG_KEY}"
    ; La configuracion del usuario (%USERPROFILE%\.config\mint-ink-toolbar)
    ; se conserva a proposito al desinstalar.
SectionEnd
