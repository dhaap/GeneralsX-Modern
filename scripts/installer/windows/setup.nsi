; GeneralsX Modern for Windows. Finds the player's Zero Hour, copies its data to a folder of its own and puts the mod there.
; The original folder is only read. No administrator rights. Defines: VERSION, PKG (package folder), OUT, optional TERRAINMATS
; The player chooses the install folder (default: $LOCALAPPDATA\Programs, or the folder of the previous installation).
; Silent: /S [/GAME=<Zero Hour folder>] [/BASE=<Generals folder>] [/D=<install folder>]
;         /D= must be the last parameter and takes no quotes, also when the path has spaces (an NSIS rule).
Unicode true
!include MUI2.nsh
!include nsDialogs.nsh
!include LogicLib.nsh
!include FileFunc.nsh
!include WordFunc.nsh
!include x64.nsh
!define NAME "GeneralsX Modern"
!define UKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\GeneralsX Modern"
!define EA "Software\Electronic Arts\EA Games"
Name "${NAME}"
OutFile "${OUT}"
InstallDir "$LOCALAPPDATA\Programs\GeneralsX Modern"
; a later setup proposes the folder of the installation that is already there (/D= still wins)
InstallDirRegKey HKCU "${UKEY}" "InstallLocation"
RequestExecutionLevel user
SetCompressor /SOLID lzma
ManifestDPIAware true
BrandingText "Unofficial fan project, not made or endorsed by EA"
VIProductVersion "${VERSION}.0"
VIAddVersionKey ProductName "${NAME}"
VIAddVersionKey FileDescription "${NAME} setup"
VIAddVersionKey FileVersion "${VERSION}"
VIAddVersionKey LegalCopyright "GPL v3"

Var Game		; Zero Hour folder
Var Base		; original Generals, empty when it is inside the Zero Hour folder
Var GameBox
Var BaseBox
Var Hint
Var Need		; MB the copy of the game needs
Var Old			; folder of a previous installation elsewhere that the player wants removed

!define MUI_ICON "icon.ico"
!define MUI_UNICON "icon.ico"
!define MUI_HEADERIMAGE
!define MUI_HEADERIMAGE_BITMAP "header.bmp"
!define MUI_WELCOMEFINISHPAGE_BITMAP "side.bmp"
!define MUI_ABORTWARNING
Page custom PageGame PageGameLeave
!define MUI_PAGE_HEADER_TEXT "Choose where to install"
!define MUI_PAGE_HEADER_SUBTEXT "The copy of your game and the mod go into this folder."
!define MUI_DIRECTORYPAGE_TEXT_TOP "Setup copies your game into the folder below and adds ${NAME} to the copy. It can be on any drive: click Browse to choose another folder.$\r$\n$\r$\nSettings, saved games and replays stay in your Documents folder."
!define MUI_DIRECTORYPAGE_TEXT_DESTINATION "Install folder"
!define MUI_PAGE_CUSTOMFUNCTION_PRE PageDirPre
!define MUI_PAGE_CUSTOMFUNCTION_LEAVE PageDirLeave
!insertmacro MUI_PAGE_DIRECTORY
!define MUI_INSTFILESPAGE_FINISHHEADER_TEXT "Installed"
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_TITLE "Ready to play"
!define MUI_FINISHPAGE_TEXT "Start GeneralsX Modern from the desktop or the Start menu.$\r$\n$\r$\nF9 switches between classic and modern graphics during a match.$\r$\n$\r$\nYour original game has not been changed."
!define MUI_FINISHPAGE_RUN "$INSTDIR\GeneralsXZH.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Play now"
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE English

; sets $Game when the folder holds Zero Hour
!macro TryGame dir
	${If} $Game == ""
	${AndIf} "${dir}" != ""
		GetFullPathName $R9 "${dir}"
		${If} ${FileExists} "$R9\INIZH.big"
		${AndIf} ${FileExists} "$R9\W3DZH.big"
			StrCpy $Game $R9
		${EndIf}
	${EndIf}
!macroend
!macro TryBase dir
	${If} $Base == ""
	${AndIf} "${dir}" != ""
		GetFullPathName $R9 "${dir}"
		${If} ${FileExists} "$R9\INI.big"
		${AndIf} ${FileExists} "$R9\W3D.big"
			StrCpy $Base $R9
		${EndIf}
	${EndIf}
!macroend

!macro TrySteam root
	!insertmacro TryGame "${root}\steamapps\common\Command & Conquer Generals - Zero Hour"
	!insertmacro TryGame "${root}\steamapps\common\Command and Conquer Generals Zero Hour"
!macroend

Function FindGame
	; what the original installers wrote (retail, The First Decade, EA App, Steam)
	SetRegView 32
	ReadRegStr $R0 HKLM "${EA}\Command and Conquer Generals Zero Hour" "InstallPath"
	!insertmacro TryGame "$R0"
	ReadRegStr $R0 HKCU "${EA}\Command and Conquer Generals Zero Hour" "InstallPath"
	!insertmacro TryGame "$R0"
	ReadRegStr $R0 HKLM "Software\EA Games\Command and Conquer Generals Zero Hour" "Install Dir"
	!insertmacro TryGame "$R0"
	; every Steam library
	ReadRegStr $R1 HKCU "Software\Valve\Steam" "SteamPath"
	!insertmacro TrySteam "$R1"
	${If} $Game == ""
	${AndIf} ${FileExists} "$R1\steamapps\libraryfolders.vdf"
		FileOpen $R2 "$R1\steamapps\libraryfolders.vdf" r
		${Do}
			ClearErrors
			FileRead $R2 $R3
			${If} ${Errors}
				${ExitDo}
			${EndIf}
			; 		"path"		"D:\\SteamLibrary"
			${WordFind} "$R3" '"' "+2" $R4
			${If} $R4 == "path"
				${WordFind} "$R3" '"' "+4" $R4
				${WordReplace} "$R4" "\\" "\" "+" $R4
				!insertmacro TrySteam "$R4"
			${EndIf}
		${Loop}
		FileClose $R2
	${EndIf}
	!insertmacro TryGame "$PROGRAMFILES32\EA Games\Command & Conquer Generals Zero Hour"
	!insertmacro TryGame "$PROGRAMFILES64\EA Games\Command and Conquer Generals Zero Hour"
	!insertmacro TryGame "$PROGRAMFILES32\EA Games\Command & Conquer The First Decade\Command & Conquer(tm) Generals Zero Hour"
	!insertmacro TryGame "$EXEDIR"
FunctionEnd

Function FindBase
	StrCpy $Base ""
	${If} $Game == ""
	${OrIf} ${FileExists} "$Game\ZH_Generals\INI.big"
		Return
	${EndIf}
	SetRegView 32
	ReadRegStr $R0 HKLM "${EA}\Generals" "InstallPath"
	!insertmacro TryBase "$R0"
	ReadRegStr $R0 HKCU "${EA}\Generals" "InstallPath"
	!insertmacro TryBase "$R0"
	ReadRegStr $R0 HKLM "Software\EA Games\Command and Conquer Generals" "Install Dir"
	!insertmacro TryBase "$R0"
	; a folder beside Zero Hour
	FindFirst $R1 $R2 "$Game\..\*.*"
	${DoWhile} $R2 != ""
		${If} $R2 != "."
		${AndIf} $R2 != ".."
			!insertmacro TryBase "$Game\..\$R2"
		${EndIf}
		FindNext $R1 $R2
	${Loop}
	FindClose $R1
FunctionEnd

Function .onInit
	${GetParameters} $R0
	ClearErrors
	${GetOptions} $R0 "/GAME=" $Game
	${If} ${Errors}
		StrCpy $Game ""
		Call FindGame
	${EndIf}
	ClearErrors
	${GetOptions} $R0 "/BASE=" $Base
	${If} ${Errors}
		Call FindBase
	${EndIf}
	${If} ${Silent}
		Call Check
		${If} $Hint == ""
			Call CheckDir
		${EndIf}
		${If} $Hint != ""
			SetErrorLevel 2
			Quit
		${EndIf}
	${EndIf}
FunctionEnd

; $Hint: empty when everything needed is there, else what to do
Function Check
	StrCpy $Hint ""
	${IfNot} ${FileExists} "$Game\INIZH.big"
		StrCpy $Hint "Zero Hour is not in this folder. Look for the folder that has INIZH.big in it."
	${ElseIfNot} ${FileExists} "$Game\ZH_Generals\INI.big"
	${AndIfNot} ${FileExists} "$Base\INI.big"
		StrCpy $Hint "Zero Hour also needs the files of the original Generals. Choose the folder that has INI.big in it."
	${EndIf}
FunctionEnd

; $Hint: empty when setup may install to $INSTDIR. The uninstaller deletes every .big and the Data folder of its folder,
; so the folder must be setup's own: new, empty, or an earlier installation of this mod.
Function CheckDir
	StrCpy $Hint ""
	${If} $INSTDIR == ""
		StrCpy $Hint "Choose a folder for the installation, for example D:\Games\${NAME}."
		Return
	${EndIf}
	GetFullPathName $R0 "$INSTDIR"		; empty when the folder does not exist yet
	${If} $R0 == ""
		StrCpy $R0 $INSTDIR
	${EndIf}
	GetFullPathName $R1 "$Game"
	GetFullPathName $R2 "$Base"
	${If} $R0 == $R1
	${OrIf} $R0 == $R2
		StrCpy $Hint "This is the folder of your original game. Setup leaves it as it is and needs a different folder for the copy, for example $R0 Modern."
		Return
	${EndIf}
	${IfNot} ${FileExists} "$INSTDIR\Uninstall.exe"
	${OrIfNot} ${FileExists} "$INSTDIR\GeneralsXZH.exe"
		${If} ${FileExists} "$INSTDIR\*.*"
			${DirState} "$INSTDIR" $R3
			${If} $R3 == 1
				StrCpy $Hint "This folder already has files in it. Setup needs a folder of its own: choose an empty folder, or add a new name to the path, for example $INSTDIR\${NAME}."
				Return
			${EndIf}
		${EndIf}
	${EndIf}
	; no administrator rights: say so here and not after minutes of copying
	StrCpy $R3 0
	${IfNot} ${FileExists} "$INSTDIR\*.*"
		StrCpy $R3 1
		CreateDirectory "$INSTDIR"
	${EndIf}
	ClearErrors
	FileOpen $R4 "$INSTDIR\setup-write-test.tmp" w
	${If} ${Errors}
		StrCpy $Hint "Setup cannot write to this folder. It runs without administrator rights, so folders such as Program Files are closed to it. Choose a folder you can write to, for example on another drive."
	${Else}
		FileClose $R4
		Delete "$INSTDIR\setup-write-test.tmp"
	${EndIf}
	${If} $R3 == 1
		RMDir "$INSTDIR"
	${EndIf}
FunctionEnd

Function PageGame
	!insertmacro MUI_HEADER_TEXT "Install ${NAME}" "Setup copies your game and adds the mod to the copy."
	nsDialogs::Create 1018
	Pop $0
	${If} $Game == ""
		${NSD_CreateLabel} 0 0 100% 24u "Zero Hour was not found automatically. Choose your game folder:"
	${Else}
		${NSD_CreateLabel} 0 0 100% 24u "Zero Hour was found. Click Next to continue, or choose another folder:"
	${EndIf}
	Pop $0
	${NSD_CreateDirRequest} 0 26u 78% 13u "$Game"
	Pop $GameBox
	${NSD_CreateBrowseButton} 80% 26u 20% 13u "Browse..."
	Pop $0
	${NSD_OnClick} $0 BrowseGame
	${NSD_CreateLabel} 0 50u 100% 10u "Original Generals (only if it is in a different folder):"
	Pop $0
	${NSD_CreateDirRequest} 0 62u 78% 13u "$Base"
	Pop $BaseBox
	${NSD_CreateBrowseButton} 80% 62u 20% 13u "Browse..."
	Pop $0
	${NSD_OnClick} $0 BrowseBase
	${NSD_CreateLabel} 0 92u 100% 44u "Needs about 3 GB of disk space, 64-bit Windows 10 or 11 and an up-to-date graphics driver with Vulkan 1.3. Your original game, saves and settings stay as they are."
	Pop $0
	nsDialogs::Show
FunctionEnd
Function BrowseGame
	nsDialogs::SelectFolderDialog "Choose your Zero Hour folder" "$Game"
	Pop $0
	${If} $0 != error
		StrCpy $Game $0
		${NSD_SetText} $GameBox $Game
		Call FindBase
		${NSD_SetText} $BaseBox $Base
	${EndIf}
FunctionEnd
Function BrowseBase
	nsDialogs::SelectFolderDialog "Choose the folder of the original Generals" "$Base"
	Pop $0
	${If} $0 != error
		${NSD_SetText} $BaseBox $0
	${EndIf}
FunctionEnd
Function PageGameLeave
	${NSD_GetText} $GameBox $Game
	${NSD_GetText} $BaseBox $Base
	Call Check
	${If} $Hint != ""
		MessageBox MB_ICONINFORMATION "$Hint"
		Abort
	${EndIf}
	; The modern graphics run on Vulkan through the 32-bit loader that comes with the graphics driver. Say so before
	; 3 GB are copied; the game itself offers the classic graphics on such a PC.
	${If} ${RunningX64}
		StrCpy $R0 "$WINDIR\SysWOW64\vulkan-1.dll"
	${Else}
		StrCpy $R0 "$SYSDIR\vulkan-1.dll"
	${EndIf}
	${IfNot} ${FileExists} "$R0"
		MessageBox MB_OKCANCEL|MB_ICONEXCLAMATION "No Vulkan graphics driver was found on this PC.$\r$\n$\r$\nThe modern graphics need a graphics card with Vulkan 1.3 and a current driver from NVIDIA, AMD or Intel. Without it the game can only start with the classic graphics.$\r$\n$\r$\nInstall anyway?" IDOK +2
		Abort
	${EndIf}
	${GetSize} "$Game" "/S=0M" $R1 $R2 $R3
	StrCpy $R4 0
	${If} $Base != ""
		${GetSize} "$Base" "/S=0M" $R4 $R2 $R3
	${EndIf}
	IntOp $R1 $R1 + $R4
	IntOp $Need $R1 + 300
FunctionEnd

!macro CopyBigs from to
	FindFirst $R1 $R2 "${from}\*.big"
	${DoWhile} $R2 != ""
		${If} $R2 != "generalsx.big"
			DetailPrint "Copying $R2"
			ClearErrors
			CopyFiles /SILENT "${from}\$R2" "${to}\$R2"
			${If} ${Errors}
				Goto copyfail
			${EndIf}
		${EndIf}
		FindNext $R1 $R2
	${Loop}
	FindClose $R1
	${If} ${FileExists} "${from}\Data\*.*"
		DetailPrint "Copying Data"
		CreateDirectory "${to}\Data"
		CopyFiles /SILENT "${from}\Data\*.*" "${to}\Data"
	${EndIf}
!macroend

Section "-Game" SecGame
	SetDetailsPrint both
	; A previous installation in another folder (the player moved it, e.g. to another drive): offer to remove that copy.
	StrCpy $Old ""
	ReadRegStr $R0 HKCU "${UKEY}" "InstallLocation"
	${If} $R0 != ""
	${AndIf} $R0 != $INSTDIR
	${AndIf} ${FileExists} "$R0\Uninstall.exe"
	${AndIf} ${FileExists} "$R0\GeneralsXZH.exe"
		MessageBox MB_YESNO|MB_ICONQUESTION "${NAME} is already installed in$\r$\n$R0$\r$\n$\r$\nRemove that copy when the new one is ready? Your settings, saved games and your original game are kept." /SD IDNO IDNO +2
		StrCpy $Old $R0
	${EndIf}
	SetOutPath "$INSTDIR"
	CreateDirectory "$INSTDIR\ZH_Generals"
	!insertmacro CopyBigs "$Game" "$INSTDIR"
	${If} $Base == ""
		StrCpy $Base "$Game\ZH_Generals"
	${EndIf}
	!insertmacro CopyBigs "$Base" "$INSTDIR\ZH_Generals"
	; sound and video of the original game
	ClearErrors
	CopyFiles /SILENT "$Game\mss32.dll" "$INSTDIR\mss32.dll"
	CopyFiles /SILENT "$Game\binkw32.dll" "$INSTDIR\binkw32.dll"
	${If} ${FileExists} "$Game\MSS\*.*"
		CreateDirectory "$INSTDIR\MSS"
		CopyFiles /SILENT "$Game\MSS\*.*" "$INSTDIR\MSS"
	${EndIf}
	Goto mod
copyfail:
	MessageBox MB_ICONSTOP "Could not copy $R2. Check that the disk is readable and has free space, then run setup again." /SD IDOK
	SetErrorLevel 3
	Abort
mod:
	DetailPrint "Adding ${NAME}"
	SetOutPath "$INSTDIR"
	File "${PKG}\ZeroHour\GeneralsXZH.exe"
	File "${PKG}\ZeroHour\d3d8.dll"
	File "${PKG}\ZeroHour\d3d9.dll"
	File "${PKG}\ZeroHour\dxvk.conf"
	File "${PKG}\ZeroHour\generalsx.big"
	!ifdef TERRAINMATS
		File "/oname=generalsx_hd_terrainmats.big" "${TERRAINMATS}"
	!endif
	File "icon.ico"
	SetOutPath "$INSTDIR\licenses"
	File "${PKG}\licenses\*.*"
	SetOutPath "$INSTDIR"
	Call Options
	Call Language
	${If} $Old != ""
		; before the shortcuts and the registry entries are written: the old uninstaller removes those too
		DetailPrint "Removing the previous installation in $Old"
		ExecWait '"$Old\Uninstall.exe" /S _?=$Old'
		Delete "$Old\Uninstall.exe"
		RMDir "$Old"
	${EndIf}
	WriteUninstaller "$INSTDIR\Uninstall.exe"
	CreateShortcut "$DESKTOP\${NAME}.lnk" "$INSTDIR\GeneralsXZH.exe" "" "$INSTDIR\icon.ico"
	CreateShortcut "$SMPROGRAMS\${NAME}.lnk" "$INSTDIR\GeneralsXZH.exe" "" "$INSTDIR\icon.ico"
	WriteRegStr HKCU "${UKEY}" "DisplayName" "${NAME}"
	WriteRegStr HKCU "${UKEY}" "DisplayVersion" "${VERSION}"
	WriteRegStr HKCU "${UKEY}" "DisplayIcon" "$INSTDIR\icon.ico"
	WriteRegStr HKCU "${UKEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
	WriteRegStr HKCU "${UKEY}" "InstallLocation" "$INSTDIR"
	WriteRegDWORD HKCU "${UKEY}" "NoModify" 1
	WriteRegDWORD HKCU "${UKEY}" "NoRepair" 1
	${GetSize} "$INSTDIR" "/S=0K" $R1 $R2 $R3
	WriteRegDWORD HKCU "${UKEY}" "EstimatedSize" $R1
SectionEnd

; The directory page shows the space the copy of the game needs (NSIS then also greys out Install on a full drive).
Function PageDirPre
	IntOp $R0 $Need * 1024
	SectionSetSize ${SecGame} $R0
FunctionEnd
Function PageDirLeave
	Call CheckDir
	${If} $Hint != ""
		MessageBox MB_ICONINFORMATION "$Hint"
		Abort
	${EndIf}
	${GetRoot} "$INSTDIR" $R2
	${DriveSpace} "$R2\" "/D=F /S=M" $R3
	${If} $R3 < $Need
		MessageBox MB_ICONINFORMATION "Not enough free space on $R2 Setup needs $Need MB and $R3 MB is free. Choose a folder on another drive."
		Abort
	${EndIf}
FunctionEnd

; adds the lines of file $R5 whose name is not yet in the ini text file $R6 ($R7 = open output)
!macro AddMissing src
	FileOpen $R5 "${src}" r
	${Do}
		ClearErrors
		FileRead $R5 $R1
		${If} ${Errors}
			${ExitDo}
		${EndIf}
		${WordFind} "$R1" " =" "+1{" $R2
		; is there such a line already
		StrCpy $R4 0
		${If} ${FileExists} "$R6.old"
			FileOpen $R3 "$R6.old" r
			${Do}
				ClearErrors
				FileRead $R3 $R8
				${If} ${Errors}
					${ExitDo}
				${EndIf}
				${WordFind} "$R8" " =" "+1{" $R9
				${If} $R9 == $R2
					StrCpy $R4 1
					${ExitDo}
				${EndIf}
			${Loop}
			FileClose $R3
		${EndIf}
		${If} $R4 == 0
			${WordReplace} "$R1" "$\n" "" "+" $R1
			${WordReplace} "$R1" "$\r" "" "+" $R1
			FileWrite $R7 "$R1$\r$\n"
		${EndIf}
	${Loop}
	FileClose $R5
!macroend

; turns the modern graphics on once; lines the player already has are kept
Function Options
	; The game takes the folder name from the registry when the original installer wrote one (localised editions use
	; their own name); without the same lookup here the options went to a folder the game never reads.
	SetRegView 32
	ReadRegStr $R1 HKCU "${EA}\Command and Conquer Generals Zero Hour" "UserDataLeafName"
	${If} $R1 == ""
		ReadRegStr $R1 HKLM "${EA}\Command and Conquer Generals Zero Hour" "UserDataLeafName"
	${EndIf}
	${If} $R1 == ""
		StrCpy $R1 "Command and Conquer Generals Zero Hour Data"
	${EndIf}
	StrCpy $R0 "$DOCUMENTS\$R1"
	CreateDirectory "$R0"
	StrCpy $R6 "$R0\Options.ini"
	InitPluginsDir
	File "/oname=$PLUGINSDIR\modern.ini" "..\modern-options.ini"
	File "/oname=$PLUGINSDIR\new.ini" "..\new-player-options.ini"
	Delete "$R6.old"
	${If} ${FileExists} "$R6"
		CopyFiles /SILENT "$R6" "$R6.old"
		${IfNot} ${FileExists} "$R0\Options.before-modern.ini"
			CopyFiles /SILENT "$R6" "$R0\Options.before-modern.ini"
		${EndIf}
		FileOpen $R7 "$R6" a
		FileSeek $R7 0 END
		FileWrite $R7 "$\r$\n"
	${Else}
		FileOpen $R7 "$R6" w
		System::Call 'user32::GetSystemMetrics(i 0) i .R1'
		System::Call 'user32::GetSystemMetrics(i 1) i .R2'
		FileWrite $R7 "Resolution = $R1 $R2$\r$\n"
		!insertmacro AddMissing "$PLUGINSDIR\new.ini"
	${EndIf}
	!insertmacro AddMissing "$PLUGINSDIR\modern.ini"
	FileClose $R7
	Delete "$R6.old"
FunctionEnd

; the game reads its language from the registry; a copied game has no entry there
!macro Lang file name
	${If} $R0 == ""
	${AndIf} ${FileExists} "$INSTDIR\${file}ZH.big"
		StrCpy $R0 "${name}"
	${EndIf}
!macroend
Function Language
	SetRegView 32
	ReadRegStr $R0 HKLM "${EA}\Command and Conquer Generals Zero Hour" "Language"
	${If} $R0 == ""
		!insertmacro Lang German german
		!insertmacro Lang French french
		!insertmacro Lang Spanish spanish
		!insertmacro Lang Italian italian
		!insertmacro Lang Polish polish
		!insertmacro Lang Brazilian brazilian
		!insertmacro Lang Korean korean
		!insertmacro Lang Chinese chinese
		!insertmacro Lang English english
		; an empty value makes the game look in Data\Language and stop; without the value it uses English
		${If} $R0 != ""
			WriteRegStr HKCU "${EA}\Command and Conquer Generals Zero Hour" "Language" "$R0"
		${EndIf}
	${EndIf}
FunctionEnd

Section Uninstall
	; only a folder that this setup made
	${IfNot} ${FileExists} "$INSTDIR\GeneralsXZH.exe"
		Abort
	${EndIf}
	Delete "$INSTDIR\*.big"
	Delete "$INSTDIR\*.log"
	Delete "$INSTDIR\*.dxvk-cache"
	Delete "$INSTDIR\GeneralsXZH.exe"
	Delete "$INSTDIR\d3d8.dll"
	Delete "$INSTDIR\d3d9.dll"
	Delete "$INSTDIR\mss32.dll"
	Delete "$INSTDIR\binkw32.dll"
	Delete "$INSTDIR\dxvk.conf"
	Delete "$INSTDIR\icon.ico"
	RMDir /r "$INSTDIR\Data"
	RMDir /r "$INSTDIR\MSS"
	RMDir /r "$INSTDIR\ZH_Generals"
	RMDir /r "$INSTDIR\licenses"
	Delete "$INSTDIR\Uninstall.exe"
	RMDir "$INSTDIR"
	Delete "$DESKTOP\${NAME}.lnk"
	Delete "$SMPROGRAMS\${NAME}.lnk"
	DeleteRegKey HKCU "${UKEY}"
SectionEnd
