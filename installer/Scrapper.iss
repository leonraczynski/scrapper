; Pakiet bieżącego użytkownika. Wersja przenośna pozostaje osobnym artefaktem.
#define ScrapperVersion "0.0.7"

[Setup]
AppId={{94414D29-8483-4DC2-8AEB-EEE09D72E8AD}
AppName=Scrapper
AppVersion={#ScrapperVersion}
VersionInfoVersion={#ScrapperVersion}
AppPublisher=Scrapper
DefaultDirName={localappdata}\Programs\Scrapper
DisableDirPage=no
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0.22000
AppMutex={code:uninstallAppMutex}
UninstallDisplayIcon={app}\Scrapper.exe
SetupIconFile=..\assets\scrapper.ico
OutputDir=..\build\releases\Scrapper-{#ScrapperVersion}
OutputBaseFilename=Scrapper-{#ScrapperVersion}-Setup
WizardStyle=modern
WizardSizePercent=100
ShowLanguageDialog=no
LanguageDetectionMethod=uilanguage
UsePreviousLanguage=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "polish"; MessagesFile: "compiler:Languages\Polish.isl"

[CustomMessages]
english.RunAtStartup=Run the application at system startup
polish.RunAtStartup=Uruchamiaj aplikację podczas startu systemu
english.CreateDesktopShortcut=Create a desktop shortcut
polish.CreateDesktopShortcut=Utwórz skrót na pulpicie
english.MonitorDidNotClose=Scrapper did not close. Exit Scrapper from the notification area and run Setup again.
polish.MonitorDidNotClose=Nie udało się zamknąć Scrappera. Zakończ działanie aplikacji z menu ikony w zasobniku i uruchom instalator ponownie.

[Tasks]
Name: "autostart"; Description: "{cm:RunAtStartup}"
Name: "desktopicon"; Description: "{cm:CreateDesktopShortcut}"; Flags: unchecked

[Files]
Source: "..\build\Scrapper.exe"; DestDir: "{app}"; DestName: "Scrapper.exe"; Flags: ignoreversion
Source: "..\assets\fonts\Inter-OFL.txt"; DestDir: "{app}"

[Icons]
Name: "{userprograms}\Scrapper"; Filename: "{app}\Scrapper.exe"; WorkingDir: "{app}"
Name: "{userstartup}\Scrapper"; Filename: "{app}\Scrapper.exe"; WorkingDir: "{app}"; Tasks: autostart
Name: "{userdesktop}\Scrapper"; Filename: "{app}\Scrapper.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[InstallDelete]
Type: files; Name: "{userstartup}\Scrapper.lnk"; Tasks: not autostart; Check: isCurrentScrapperShortcut('{userstartup}\Scrapper.lnk')
Type: files; Name: "{userdesktop}\Scrapper.lnk"; Tasks: not desktopicon; Check: isCurrentScrapperShortcut('{userdesktop}\Scrapper.lnk')

[Run]
Filename: "{app}\Scrapper.exe"; WorkingDir: "{app}"; Flags: nowait runasoriginaluser; Check: shouldRestartMonitor

[Code]
const
  monitorMutex = 'Local\ScrapperTaskbarMonitor';
  monitorWindowClass = 'ScrapperTaskbarOverlay';
  closeWindowMessage = $0010;
  cacheKey = 'Software\Classes\Local Settings\Software\Microsoft\Windows\Shell\MuiCache';

var
  restartMonitor: Boolean;

// Przy deinstalacji nadal obowiązuje kontrola uruchomionego procesu przez Inno Setup.
function uninstallAppMutex(unused: String): String;
begin
  Result := '';
  if IsUninstaller then
    Result := monitorMutex;
end;

function shouldRestartMonitor(): Boolean;
begin
  Result := restartMonitor;
end;

// Tuż przed podmianą plików pozwala monitorowi usunąć ikonę i zakończyć się samodzielnie.
function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  monitorWindow: HWND;
  attempt: Integer;
begin
  Result := '';
  if not FileExists(ExpandConstant('{app}\Scrapper.exe')) or
      not CheckForMutexes(monitorMutex) then
    Exit;

  monitorWindow := FindWindowByClassName(monitorWindowClass);
  if monitorWindow <> 0 then
    PostMessage(monitorWindow, closeWindowMessage, 0, 0);

  for attempt := 1 to 50 do
  begin
    if not CheckForMutexes(monitorMutex) then
    begin
      restartMonitor := True;
      Exit;
    end;
    Sleep(100);
  end;

  Result := ExpandConstant('{cm:MonitorDidNotClose}');
end;

// Przy ponownej instalacji odznaczenie opcji usuwa skrót wskazujący na tę kopię aplikacji.
function isCurrentScrapperShortcut(relativePath: String): Boolean;
var
  shortcutPath: String;
  shell, shortcut: Variant;
begin
  Result := False;
  shortcutPath := ExpandConstant(relativePath);
  if not FileExists(shortcutPath) then
    Exit;

  try
    shell := CreateOleObject('WScript.Shell');
    shortcut := shell.CreateShortcut(shortcutPath);
    Result := CompareText(shortcut.TargetPath, ExpandConstant('{app}\Scrapper.exe')) = 0;
  except
    Log('Could not inspect the existing Scrapper shortcut: ' + GetExceptionMessage());
  end;
end;

// Usuwa tylko przestarzały opis tej kopii. Windows odczyta aktualną nazwę z pliku EXE.
procedure CurStepChanged(CurStep: TSetupStep);
var
  valueName, cachedName: String;
begin
  if CurStep <> ssPostInstall then
    Exit;

  valueName := ExpandConstant('{app}\Scrapper.exe') + '.FriendlyAppName';
  if RegQueryStringValue(HKCU, cacheKey, valueName, cachedName) and
      (cachedName = 'Scrapper system resource monitor') then
  begin
    if RegDeleteValue(HKCU, cacheKey, valueName) then
      Log('Removed the cached previous name for Scrapper.')
    else
      Log('Could not remove the cached previous name for Scrapper.');
  end;
end;
