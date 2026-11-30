No Remote Reopen (NoRemoteReopen) - Notepad++ plugin

When Notepad++ exits, files on other computers (UNC paths and mapped network drives) are
removed from the saved session, so the next start does not wait for the network.
Removed files are added to the recent files list. Network files with unsaved changes stay
in the session. Local files, unsaved tabs and snapshot backups are never touched.

Menu: Plugins > No Remote Reopen
  Drop network files from session on exit   (default on)
  Also clean recent files list              (default off)
  Also clean Find in Files folder history   (default off)
  Close network files now
  About

Settings: <plugin config folder>\NoRemoteReopen.ini
Log:      <plugin config folder>\NoRemoteReopen.log
The first cleanup keeps one copy of the originals as session.xml.nrr-original.bak and
config.xml.nrr-original.bak next to the files.

The UI is English, or Korean when Notepad++ uses the Korean localization.

License: GPL-3.0-or-later (LICENSE.txt)
