Unicode true
RequestExecutionLevel user
SilentInstall silent
AutoCloseWindow true
AllowSkipFiles off
CRCCheck force
SetCompressor /SOLID lzma
ManifestSupportedOS Win10
ManifestDPIAware true
Name "Hands-Free Album"
Icon "..\app\Assets\Album.ico"
OutFile "${BUNDLE}"
VIProductVersion "${VERSION}"
VIAddVersionKey "ProductName" "Hands-Free Album"
VIAddVersionKey "FileDescription" "Hands-Free Album (Windows x64)"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "Hands-Free Album contributors"

!include "LogicLib.nsh"
!include "WinVer.nsh"
!include "x64.nsh"
Var cacheRoot
Var runtime
Var staging

Section
  ${IfNot} ${RunningX64}
  ${OrIfNot} ${AtLeastBuild} 22000
    MessageBox MB_ICONSTOP|MB_OK "此版本需要 Windows 11 x64。"
    SetErrorLevel 1
    Quit
  ${EndIf}

  StrCpy $cacheRoot "$LOCALAPPDATA\HandsFreeAlbum\Runtime"
  StrCpy $runtime "$cacheRoot\${VERSION}-x64-${PAYLOAD_ID}"
  IfFileExists "$runtime\HandsFreeAlbum.exe" launch

  ; Publish the complete directory in one rename, including on concurrent first launches.
  ClearErrors
  CreateDirectory "$cacheRoot"
  GetTempFileName $staging "$cacheRoot"
  IfErrors cacheError
  Delete "$staging"
  IfErrors cacheError
  System::Call 'kernel32::CreateDirectoryW(w "$staging", p 0) i.r0'
  StrCmp $0 0 cacheError
  ClearErrors
  SetOutPath "$staging"
  File /r "${PAYLOAD}\*"
  IfErrors discard
  SetOutPath "$cacheRoot"
  Rename "$staging" "$runtime"
  IfErrors 0 launch
  ; Another launcher may have published the identical payload first.
  IfFileExists "$runtime\HandsFreeAlbum.exe" 0 discard
  RMDir /r "$staging"

launch:
  SetOutPath "$runtime"
  ClearErrors
  Exec '"$runtime\HandsFreeAlbum.exe"'
  IfErrors 0 done
  MessageBox MB_ICONSTOP|MB_OK "無法啟動 Hands-Free Album。$\r$\n$runtime"
  SetErrorLevel 1
  Quit
discard:
  SetOutPath "$cacheRoot"
  RMDir /r "$staging"
cacheError:
  MessageBox MB_ICONSTOP|MB_OK "無法解壓 Hands-Free Album。請檢查可用空間與目錄寫入權限。$\r$\n$cacheRoot"
  SetErrorLevel 1
done:
SectionEnd
