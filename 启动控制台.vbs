' 启动控制台（绕开 .bat 关联问题）
Option Explicit
Dim fso, sh, here, bat, q
Set fso = CreateObject("Scripting.FileSystemObject")
Set sh = CreateObject("WScript.Shell")
q = Chr(34)
here = fso.GetParentFolderName(WScript.ScriptFullName)
bat = fso.BuildPath(here, "A7M3稳定版控制台.bat")
If Not fso.FileExists(bat) Then
  MsgBox "找不到控制台文件：" & vbCrLf & bat, 16, "错误"
  WScript.Quit 1
End If
sh.CurrentDirectory = here
sh.Run "cmd.exe /k " & q & bat & q, 1, False
