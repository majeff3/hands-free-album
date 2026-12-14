[CmdletBinding()]
param([Parameter(Mandatory)][string] $Executable,[switch] $Mouse,[switch] $Pan,[switch] $Edges,[switch] $SideButtons,[switch] $HistoryOnly,[switch] $ThemeOnly,[switch] $AlbumMenuOnly,[string] $Formats)

$ErrorActionPreference='Stop'
$exe=(Resolve-Path -LiteralPath $Executable).Path
$repo=(Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$qa=(New-Item -ItemType Directory -Path (Join-Path $repo ('build\qa\settings-'+[guid]::NewGuid().ToString('N')))).FullName
$profileDir=Join-Path $qa 'User'
foreach ($folder in 'Desktop','Documents','Pictures','Downloads','Music','Videos','AppData\Roaming','AppData\Local\HandsFreeAlbum') {
    [void][IO.Directory]::CreateDirectory((Join-Path $profileDir $folder))
}
$local=Join-Path $profileDir 'AppData\Local'
$data=Join-Path $local 'HandsFreeAlbum'
$config=Join-Path $data 'settings.json'
[IO.File]::WriteAllText($config,'{"roots":[],"sort":0,"durationMs":4500}')
foreach ($name in 'Alpha\Branch\Same\Same\Leaf','Alpha\Branch\Same\MarkerOne','Alpha\Branch\MarkerBranch','Alpha\Album2','Alpha\Album1','Gamma') {
    $folder=[IO.Directory]::CreateDirectory((Join-Path $qa $name))
    [IO.File]::Copy((Join-Path $repo 'app\Assets\Album150.png'),(Join-Path $folder.FullName 'Page.png'))
}
if ($Formats) {
    $mixed=Join-Path (Resolve-Path -LiteralPath $Formats).Path 'F-FORMATS\Mixed'
    $photos='P10.PNG','P6.png','P6.jpg','P5.BmP','P4.jpeg','P3.GiF','P2-extra.JPG','P2.WeBp','P1.SvG'
    foreach ($name in $photos) {
        [IO.File]::Copy((Join-Path $mixed $name),(Join-Path $qa "Gamma\$name"))
    }
}
$leaf=Join-Path $qa 'Alpha\Branch\Same\Same\Leaf'
$longName='測試長路徑影集名稱'*8
foreach ($i in 0..95) {
    $path=Join-Path $qa ('Beta\Book{0:D3}' -f $i)
    if ($i -eq 90) { $path=Join-Path $path $longName }
    elseif ($i%3 -eq 0) { $path=Join-Path $path '內頁' }
    [void][IO.Directory]::CreateDirectory($path)
    [IO.File]::Copy((Join-Path $repo 'app\Assets\Album150.png'),(Join-Path $path 'Page.png'))
}
foreach ($i in 1..51) {
    [IO.File]::Copy((Join-Path $repo 'app\Assets\Album150.png'),(Join-Path $leaf ("P{0:D2}.png" -f $i)))
}

Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
Add-Type @'
using System;
using System.Runtime.InteropServices;

public static class AlbumSettingsPicker {
    [DllImport("user32.dll")] public static extern IntPtr GetLastActivePopup(IntPtr window);
    [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr window, int id);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr window, int msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr window, IntPtr after, int x, int y, int width, int height, uint flags);
    [StructLayout(LayoutKind.Sequential)] struct Point { public int X,Y; }
    [StructLayout(LayoutKind.Sequential)] struct MouseInput {
        public int X,Y; public uint Data,Flags,Time; public UIntPtr Extra;
    }
    [StructLayout(LayoutKind.Sequential)] struct Input { public uint Type; public MouseInput Mouse; }
    [DllImport("user32.dll")] static extern IntPtr WindowFromPoint(Point point);
    [DllImport("user32.dll")] static extern IntPtr GetAncestor(IntPtr window,uint flags);
    [DllImport("user32.dll")] static extern bool GetCursorPos(out Point point);
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    public static bool InForeground(IntPtr window) { return GetForegroundWindow()==window; }
    [DllImport("user32.dll")] static extern bool SetCursorPos(int x,int y);
    [DllImport("user32.dll")] static extern uint SendInput(uint count,Input[] inputs,int size);
    [DllImport("user32.dll")] static extern short GetAsyncKeyState(int key);
    [DllImport("user32.dll")] static extern int GetSystemMetrics(int index);
    public static bool OnWindow(IntPtr window,int x,int y) {
        return GetAncestor(WindowFromPoint(new Point { X=x,Y=y }),2)==window;
    }
    public static bool ReadyForMouse(IntPtr window,int x,int y) {
        Point before,after;
        if (!OnWindow(window,x,y) || GetAsyncKeyState(1)<0 || !GetCursorPos(out before)) return false;
        System.Threading.Thread.Sleep(120);
        return GetCursorPos(out after) && before.X==after.X && before.Y==after.Y &&
               GetAsyncKeyState(1)>=0 && OnWindow(window,x,y);
    }
    public static string PointerStatus(IntPtr window,int x,int y) {
        Point p;
        return String.Format("target ({0},{1}), over test window {2}, cursor available {3}, foreground {4}",x,y,OnWindow(window,x,y),GetCursorPos(out p),InForeground(window));
    }
    public static void ClickAt(IntPtr window,int x,int y) {
        ClickAt(window,x,y,0);
    }
    public static void ClickAt(IntPtr window,int x,int y,uint side) {
        ClickAt(window,x,y,side,false);
    }
    public static void ClickAt(IntPtr window,int x,int y,uint side,bool right) {
        if (right && (side!=0 || GetAsyncKeyState(2)<0)) throw new InvalidOperationException("Expected released right button.");
        if (side>2 || GetAsyncKeyState(5)<0 || GetAsyncKeyState(6)<0)
            throw new InvalidOperationException("Expected released mouse side buttons.");
        if (!OnWindow(window,x,y)) throw new InvalidOperationException("Click target is outside the test window.");
        Point old; if (GetAsyncKeyState(1)<0 || !GetCursorPos(out old) || !(side==0 ? MoveMouse(x,y) : SetCursorPos(x,y))) throw new InvalidOperationException("Could not position the test pointer.");
        try {
            System.Threading.Thread.Sleep(80);
            Point current;
            if (!GetCursorPos(out current) || current.X!=x || current.Y!=y || GetAncestor(WindowFromPoint(current),2)!=window)
                throw new InvalidOperationException("Test pointer moved away from the target.");
            if (side!=0 && !InForeground(window)) throw new InvalidOperationException("Test window lost focus before side button.");
            var inputs=new [] { new Input { Mouse=new MouseInput { Flags=right ? 8u : side==0 ? 2u : 0x80u, Data=side } },
                                new Input { Mouse=new MouseInput { Flags=right ? 16u : side==0 ? 4u : 0x100u, Data=side } } };
            if (side==0) {
                if (SendInput(2,inputs,Marshal.SizeOf(typeof(Input)))!=2) throw new InvalidOperationException("Mouse input failed.");
            } else {
                var size=Marshal.SizeOf(typeof(Input));
                if (SendInput(1,new[]{inputs[0]},size)!=1) throw new InvalidOperationException("Side-button press failed.");
                try { System.Threading.Thread.Sleep(70); }
                finally { if (SendInput(1,new[]{inputs[1]},size)!=1) throw new InvalidOperationException("Side-button release failed."); }
            }
            System.Threading.Thread.Sleep(100);
        } finally {
            Point current;
            if (GetCursorPos(out current) && current.X==x && current.Y==y) SetCursorPos(old.X,old.Y);
        }
    }
    static void LeftButton(uint flags) {
        var inputs=new [] { new Input { Mouse=new MouseInput { Flags=flags } } };
        if (SendInput(1,inputs,Marshal.SizeOf(typeof(Input)))!=1) throw new InvalidOperationException("Mouse button input failed.");
    }
    static bool MoveMouse(int x,int y) {
        // Generate pointer updates as well as positioning the system cursor, including on secondary displays.
        var move=new MouseInput {
            X=(int)(((long)(x-GetSystemMetrics(76))*65536+32768)/GetSystemMetrics(78)),
            Y=(int)(((long)(y-GetSystemMetrics(77))*65536+32768)/GetSystemMetrics(79)),
            Flags=0x8000|0x4000|1
        };
        return SendInput(1,new [] { new Input { Mouse=move } },Marshal.SizeOf(typeof(Input)))==1;
    }
    public static void Drag(IntPtr window,int x,int y,int dx,int dy) {
        Point old;
        if (GetAsyncKeyState(1)<0 || !GetCursorPos(out old) || !OnWindow(window,x,y) || !OnWindow(window,x+dx,y+dy))
            throw new InvalidOperationException("Drag requires an unobstructed test window and released left button.");
        bool down=false;
        int lastX=old.X,lastY=old.Y;
        try {
            for (int i=0;i<=6;i++) {
                Point current;
                if (!GetCursorPos(out current) || current.X!=lastX || current.Y!=lastY)
                    throw new InvalidOperationException("Test pointer moved during drag.");
                lastX=x+dx*i/6; lastY=y+dy*i/6;
                if (!OnWindow(window,lastX,lastY) || !MoveMouse(lastX,lastY))
                    throw new InvalidOperationException("Drag left the test window.");
                System.Threading.Thread.Sleep(35);
                if (i==0) {
                    if (!GetCursorPos(out current) || current.X!=x || current.Y!=y || !OnWindow(window,x,y))
                        throw new InvalidOperationException("Test pointer moved before press.");
                    LeftButton(2); down=true;
                    System.Threading.Thread.Sleep(60);
                }
            }
        } finally {
            if (down) LeftButton(4);
            System.Threading.Thread.Sleep(60);
            Point current;
            if (GetCursorPos(out current) && current.X==lastX && current.Y==lastY) SetCursorPos(old.X,old.Y);
        }
    }
    [StructLayout(LayoutKind.Sequential)] struct GuiThreadInfo {
        public int Size, Flags;
        public IntPtr Active, Focus, Capture, MenuOwner, MoveSize, Caret;
        public int Left, Top, Right, Bottom;
    }
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window, IntPtr process);
    [DllImport("user32.dll")] static extern bool GetGUIThreadInfo(uint thread, ref GuiThreadInfo info);
    [DllImport("user32.dll")] static extern bool IsChild(IntPtr parent, IntPtr child);
    [DllImport("user32.dll")] static extern IntPtr SendMessageTimeout(IntPtr window, uint msg, IntPtr w, IntPtr l, uint flags, uint timeout, out IntPtr result);
    public static void NavigateHistory(IntPtr window, bool forward) {
        IntPtr result;
        int command=forward ? 2 : 1;
        if (SendMessageTimeout(window,0x319u,window,new IntPtr((0x8000 | command)<<16),2,3000,out result)==IntPtr.Zero)
            throw new InvalidOperationException("Could not deliver navigation to the test window.");
    }
    static IntPtr Focused(IntPtr window) {
        var info=new GuiThreadInfo { Size=Marshal.SizeOf(typeof(GuiThreadInfo)) };
        if (!GetGUIThreadInfo(GetWindowThreadProcessId(window,IntPtr.Zero),ref info) ||
            (info.Focus!=window && !IsChild(window,info.Focus))) throw new InvalidOperationException("Test window does not own keyboard focus.");
        return info.Focus;
    }
    public static void Escape(IntPtr window) {
        var target=Focused(window);
        if (!PostMessage(target,0x100,new IntPtr(27),new IntPtr(0x10001)) ||
            !PostMessage(target,0x101,new IntPtr(27),new IntPtr(unchecked((int)0xc0010001))))
            throw new InvalidOperationException("Could not send Esc to the test window.");
    }
    [DllImport("user32.dll")] static extern uint MapVirtualKey(uint key, uint kind);
    public static void Arrow(IntPtr window, bool right) {
        var target=Focused(window);
        uint key=right ? 0x27u : 0x25u;
        uint down=0x01000001u | (MapVirtualKey(key,0)<<16);
        if (!PostMessage(target,0x100,new IntPtr((int)key),new IntPtr((int)down)) ||
            !PostMessage(target,0x101,new IntPtr((int)key),new IntPtr(unchecked((int)(down | 0xc0000000u)))))
            throw new InvalidOperationException("Could not send an arrow to the test window.");
    }
    public static void Wheel(IntPtr window, int x, int y, int delta, bool horizontal) {
        IntPtr result;
        if (SendMessageTimeout(Focused(window), horizontal ? 0x020Eu : 0x020Au, new IntPtr(delta << 16), new IntPtr((y << 16) | (x & 65535)),2,3000,out result)==IntPtr.Zero)
            throw new InvalidOperationException("Could not send wheel to the test window.");
    }
}
'@
function Wait-For($description,[scriptblock]$check) {
    $deadline=[DateTime]::UtcNow.AddSeconds(18)
    do {
        if ($app -and $description -ne 'isolated album window' -and $app.HasExited) { throw "Album exited ($($app.ExitCode)) while waiting for $description" }
        $result=& $check
        if ($result) { return $result }
        Start-Sleep -Milliseconds 100
    } while ([DateTime]::UtcNow -lt $deadline)
    $visible=@()
    if ($window -and $app -and !$app.HasExited) {
        $errorBar=Elements ([Windows.Automation.AutomationElement]::AutomationIdProperty) 'SettingsError' | Select-Object -First 1
        if ($errorBar -and !$errorBar.Current.IsOffscreen) {
            $details=$errorBar.FindAll([Windows.Automation.TreeScope]::Descendants,[Windows.Automation.Condition]::TrueCondition) | ForEach-Object {$_.Current.Name}
            Write-Warning "Settings error: $($details -join ' ')"
            Elements ([Windows.Automation.AutomationElement]::AutomationIdProperty) 'RootPath' | ForEach-Object {
                Write-Warning ("Draft path: "+$_.GetCurrentPattern([Windows.Automation.ValuePattern]::Pattern).Current.Value)
            }
        }
        $visible=$window.FindAll([Windows.Automation.TreeScope]::Descendants,[Windows.Automation.Condition]::TrueCondition) |
            Where-Object {$_.Current.AutomationId} | ForEach-Object { "$($_.Current.AutomationId)($($_.Current.IsEnabled),$($_.Current.IsOffscreen))" }
        foreach ($id in 'Breadcrumb','AlbumItems','AncestorList','ChildList') {
            $scope=Elements ([Windows.Automation.AutomationElement]::AutomationIdProperty) $id | Select-Object -First 1
            if ($scope) {
                $labels=$scope.FindAll([Windows.Automation.TreeScope]::Descendants,[Windows.Automation.Condition]::TrueCondition) |
                    Where-Object { !$_.Current.IsOffscreen -and $_.Current.Name } | ForEach-Object { $_.Current.Name }
                Write-Warning ("$id "+($labels -join ', '))
            }
        }
        Write-Warning ((Get-PSCallStack | ForEach-Object { "$($_.FunctionName) at $($_.ScriptLineNumber)" }) -join ' / ')
    }
    throw "Timed out: $description. Controls (enabled, offscreen): $($visible -join ' ')"
}
function Elements($property,$value) {
    $c=[Windows.Automation.PropertyCondition]::new($property,$value)
    $window.FindAll([Windows.Automation.TreeScope]::Descendants,$c)
}
function Control($id,$index=0) {
    Wait-For "$id [$index]" {
        $items=@(Elements ([Windows.Automation.AutomationElement]::AutomationIdProperty) $id | Where-Object { $_.Current.IsEnabled -and !$_.Current.IsOffscreen })
        if ($items.Count -gt $index) { $items[$index] }
    }
}
function Control-Pattern($id,$pattern,$index=0) {
    Wait-For "automation pattern for $id" {
        $ready=$null
        if ((Control $id $index).TryGetCurrentPattern($pattern,[ref]$ready)) { $ready }
    }
}
function Click($id,$index=0) { (Control-Pattern $id ([Windows.Automation.InvokePattern]::Pattern) $index).Invoke() }
function Set-PathField($index,$path) {
    $pattern=(Control 'RootPath' $index).GetCurrentPattern([Windows.Automation.ValuePattern]::Pattern)
    $pattern.SetValue($path)
    [void](Wait-For 'typed path' { $pattern.Current.Value -eq $path })
}
function Choose-Folder([switch]$Confirm) {
    Click 'BrowsePath'
    $dialog=Wait-For 'owned folder picker' {
        $h=[AlbumSettingsPicker]::GetLastActivePopup($app.MainWindowHandle)
        if ($h -ne [IntPtr]::Zero -and $h -ne $app.MainWindowHandle -and [AlbumSettingsPicker]::GetDlgItem($h,2) -ne [IntPtr]::Zero) { $h }
    }
    if ($Confirm) {
        $accept=[AlbumSettingsPicker]::GetDlgItem($dialog,1)
        [void][AlbumSettingsPicker]::PostMessage($accept,0x00f5,[IntPtr]::Zero,[IntPtr]::Zero)
    } else {
        [void][AlbumSettingsPicker]::PostMessage($dialog,16,[IntPtr]::Zero,[IntPtr]::Zero)
    }
    [void](Wait-For 'folder picker closed' { [AlbumSettingsPicker]::GetLastActivePopup($app.MainWindowHandle) -ne $dialog })
}
function Range($id) { Control-Pattern $id ([Windows.Automation.RangeValuePattern]::Pattern) }
function Select-Preference($id,$name) {
    $combo=Control $id
    $expand=$combo.GetCurrentPattern([Windows.Automation.ExpandCollapsePattern]::Pattern)
    $expand.Expand()
    $item=Wait-For "$id $name" {
        Elements ([Windows.Automation.AutomationElement]::NameProperty) $name | Where-Object {
            $_.Current.ControlType -eq [Windows.Automation.ControlType]::ListItem
        } | Select-Object -First 1
    }
    $item.GetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern).Select()
    if ($expand.Current.ExpandCollapseState -eq 'Expanded') { $expand.Collapse() }
}
function Change-Language($name) { Select-Preference 'Language' $name }
function Assert-Theme($name) {
    $selection=Control-Pattern 'Theme' ([Windows.Automation.SelectionPattern]::Pattern)
    $selected=$selection.Current.GetSelection()[0].Current.Name
    if ($selected -ne $name) { throw "Expected theme $name, got $selected" }
}
function Page-Action($scopeId,$name,$index=0,[switch]$AsPattern) {
    $scope=if ($scopeId) { Control $scopeId } else { $window }
    $condition=[Windows.Automation.PropertyCondition]::new([Windows.Automation.AutomationElement]::NameProperty,$name)
    Wait-For "$scopeId item $name [$index]" {
        $found=@()
        foreach ($match in $scope.FindAll([Windows.Automation.TreeScope]::Descendants,$condition)) {
            $node=$match
            while ($node -and !$node.Equals($scope)) {
                $invoke=$null
                if ($node.TryGetCurrentPattern([Windows.Automation.InvokePattern]::Pattern,[ref]$invoke) -and !$node.Current.IsOffscreen) {
                    if ($found -notcontains $node) {
                        if ($found.Count -eq $index) {
                            if ($AsPattern) { return $invoke }
                            return $node
                        }
                        $found+=$node
                    }
                    break
                }
                $node=[Windows.Automation.TreeWalker]::RawViewWalker.GetParent($node)
            }
        }
    }
}
function Click-AlbumItem($name) { (Page-Action 'AlbumItems' $name -AsPattern).Invoke() }
function Click-LocationControl($item) {
    $rect=Wait-For "clickable $($item.Current.Name) inside the test window" {
        $bounds=$item.Current.BoundingRectangle
        $frame=$window.Current.BoundingRectangle
        if ($bounds.Width -gt 0 -and $bounds.Height -gt 0 -and $frame.Contains($bounds) -and
            (!$Mouse -or [AlbumSettingsPicker]::OnWindow($app.MainWindowHandle,[int]($bounds.Left+$bounds.Width/2),[int]($bounds.Top+$bounds.Height/2)))) { $bounds }
    }
    if ($Mouse) {
        [AlbumSettingsPicker]::ClickAt($app.MainWindowHandle,[int]($rect.Left+$rect.Width/2),[int]($rect.Top+$rect.Height/2))
        return
    }
    $invoke=$null
    if ($item.TryGetCurrentPattern([Windows.Automation.InvokePattern]::Pattern,[ref]$invoke)) { $invoke.Invoke() }
    else { $item.GetCurrentPattern([Windows.Automation.ExpandCollapsePattern]::Pattern).Expand() }
}
function Click-Crumb($name,$index=0) { Click-LocationControl (Page-Action 'Breadcrumb' $name $index) }
function Choose-Location($list,$name) {
    (Page-Action $list $name -AsPattern).Invoke()
    [void](Wait-For "location menu closed after selecting $name" {
        $button=Elements ([Windows.Automation.AutomationElement]::AutomationIdProperty) 'ChildLocations' | Select-Object -First 1
        $button -and $button.Current.IsEnabled -and
            $button.GetCurrentPattern([Windows.Automation.ExpandCollapsePattern]::Pattern).Current.ExpandCollapseState -eq 'Collapsed'
    })
}
function Auto-Mode { (Control 'AutoCoverPage').GetCurrentPattern([Windows.Automation.TogglePattern]::Pattern) }
function Wheel-Over($tile,[int]$delta,[switch]$Horizontal) {
    $item=Page-Action 'AlbumItems' $tile
    $item.SetFocus()
    $rect=$item.Current.BoundingRectangle
    [AlbumSettingsPicker]::Wheel($app.MainWindowHandle,[int]($rect.Left+$rect.Width/2),[int]($rect.Top+$rect.Height/2),$delta,$Horizontal.IsPresent)
}
function Press-SideButton($item,[int]$button) {
    $r=$item.Current.BoundingRectangle
    $x=[int]($r.Left+$r.Width/2); $y=[int]($r.Top+$r.Height/2)
    [void](Wait-For ("test window ready for side button, "+[AlbumSettingsPicker]::PointerStatus($app.MainWindowHandle,$x,$y)) { [AlbumSettingsPicker]::ReadyForMouse($app.MainWindowHandle,$x,$y) })
    [AlbumSettingsPicker]::ClickAt($app.MainWindowHandle,$x,$y,$button)
}
function Test-SideButtons {
    $capacity=(Measure-GridPage).Count
    $next='P{0:D2}.png' -f (52-$capacity)
    Wheel-Over 'Page.png' -120
    Press-SideButton (Page-Action 'AlbumItems' $next) 1
    Press-SideButton (Page-Action 'AlbumItems' 'Leaf') 2
    [void](Page-Action 'AlbumItems' $next)
    Click-Crumb 'Branch'
    Press-SideButton (Page-Action 'AlbumItems' 'Same') 1
    [void](Page-Action 'AlbumItems' $next)
    Click-AlbumItem $next
    Wait-Photo $next
    Press-SideButton (Control 'Photo') 1
    Wait-Photo $next
    Click 'Playback'
    Click 'StartPlayback'
    Press-SideButton (Control 'Photo') 2
    Wait-Photo $next
    Click 'StopPlayback'
    [AlbumSettingsPicker]::Escape($app.MainWindowHandle)
    [void](Page-Action 'AlbumItems' $next)
    Click 'Settings'
    Press-SideButton (Control 'CancelSettings') 1
    Click 'CancelSettings'
    [void](Page-Action 'AlbumItems' $next)
    Click-Crumb 'Alpha'
    Press-SideButton (Page-Action 'AlbumItems' 'Branch') 2
    foreach ($name in 'Branch','Same','Same','Leaf') { Click-AlbumItem $name }
    [void](Page-Action 'AlbumItems' 'Page.png')
    Write-Output 'PASS mouse XBUTTON1 and XBUTTON2 on the packaged library, image page, breadcrumb branch, viewer, playback and settings'
}
function Test-CollapsedBreadcrumb {
    $bar=Control 'Breadcrumb'
    $rect=$window.Current.BoundingRectangle
    try {
        if (![AlbumSettingsPicker]::SetWindowPos($app.MainWindowHandle,[IntPtr]::Zero,0,0,300,[int]$rect.Height,0x16)) { throw 'Could not narrow the test window' }
        $more=Wait-For 'collapsed breadcrumb menu' {
            $buttons=foreach ($item in $bar.FindAll([Windows.Automation.TreeScope]::Descendants,[Windows.Automation.Condition]::TrueCondition)) {
                $invoke=$null
                $bounds=$item.Current.BoundingRectangle
                if (!$item.Current.IsOffscreen -and $bounds.Width -gt 0 -and $item.TryGetCurrentPattern([Windows.Automation.InvokePattern]::Pattern,[ref]$invoke)) { $item }
            }
            $leftmost=$buttons | Sort-Object {$_.Current.BoundingRectangle.Left} | Select-Object -First 1
            if ($leftmost -and $leftmost.Current.Name -notin 'Library','Alpha','Branch','Same','Leaf') { $leftmost }
        }
        $more.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
        (Page-Action '' 'Alpha').GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
        [void](Page-Action 'AlbumItems' 'Branch')
    } finally {
        [void][AlbumSettingsPicker]::SetWindowPos($app.MainWindowHandle,[IntPtr]::Zero,0,0,[int]$rect.Width,[int]$rect.Height,0x16)
    }
}
function Test-LibraryNavigation {
    $defaultWidth=(Page-Action 'AlbumItems' 'Alpha').Current.BoundingRectangle.Width
    Click 'Settings'
    if ((Auto-Mode).Current.ToggleState -ne 'On') { throw 'Upgraded settings should default to window-sized pages' }
    (Auto-Mode).Toggle()
    if ((Range 'CoverWidth').Current.Value -ne 140 -or (Range 'CoversPerPage').Current.Value -ne 12) { throw 'Legacy cover layout defaults' }
    (Range 'CoverWidth').SetValue(220)
    (Range 'CoversPerPage').SetValue(1)
    Click 'SaveSettings'
    [void](Wait-For 'cover preferences saved' { $s=Read-Preferences; $s.coverWidth -eq 220 -and $s.coversPerPage -eq 1 })
    $largeWidth=Wait-For 'larger cover rendered' {
        $width=(Page-Action 'AlbumItems' 'Alpha').Current.BoundingRectangle.Width
        if ($width -gt $defaultWidth*1.3) { $width }
    }

    Wheel-Over 'Alpha' -60
    Wheel-Over 'Alpha' -60
    [void](Page-Action 'AlbumItems' 'Beta')
    Wheel-Over 'Beta' -120
    Wheel-Over 'Beta' 120 -Horizontal
    Click 'Settings'
    (Range 'CoverWidth').SetValue(100)
    Click 'SaveSettings'
    [void](Wait-For 'width updated on the same page' { (Page-Action 'AlbumItems' 'Beta').Current.BoundingRectangle.Width -lt $largeWidth*0.7 })
    Wheel-Over 'Beta' 120
    Wheel-Over 'Alpha' 120
    Click-AlbumItem 'Alpha'
    Wheel-Over 'Branch' -240
    Wheel-Over 'Album1' 240
    Click-AlbumItem 'Branch'
    Click-AlbumItem 'Same'
    Click-AlbumItem 'Same'
    Click-AlbumItem 'Leaf'
    [void](Page-Action 'AlbumItems' 'P51.png')
    if ($SideButtons) {
        # Keep only this temporary test window above other windows during pointer injection.
        $hwnd=$app.MainWindowHandle
        if (![AlbumSettingsPicker]::SetWindowPos($hwnd,[IntPtr](-1),0,0,0,0,0x43)) { throw 'Could not show the test window' }
        try {
            if (![AlbumSettingsPicker]::InForeground($hwnd)) {
                $status=(Control 'LibraryStatus').Current.BoundingRectangle
                [AlbumSettingsPicker]::ClickAt($hwnd,[int]($status.Left+$status.Width/2),[int]($status.Top+$status.Height/2))
                [void](Wait-For 'active test window' { [AlbumSettingsPicker]::InForeground($hwnd) })
            }
            Test-SideButtons
        }
        finally { [void][AlbumSettingsPicker]::SetWindowPos($hwnd,[IntPtr](-2),0,0,0,0,0x13) }
    }
    Test-AdaptivePhotos
    Click-Crumb 'Same'
    Wheel-Over 'Same' -120
    [void](Page-Action 'AlbumItems' 'MarkerOne')
    Click-Crumb 'Branch'
    [void](Page-Action 'AlbumItems' 'Same')
    Click-Crumb 'Alpha'
    foreach ($name in 'Branch','Same','Same','Leaf') { Click-AlbumItem $name }
    [void](Page-Action 'AlbumItems' 'Page.png')
    Click-LocationControl (Control 'ChildLocations')
    Choose-Location 'AncestorList' 'Alpha\Branch\Same\Same'
    Click-AlbumItem 'Leaf'
    Test-CollapsedBreadcrumb
    Click 'NextPage'
    [void](Page-Action 'AlbumItems' 'Album2')
    Click 'Settings'
    (Range 'CoversPerPage').SetValue(2)
    Click 'SaveSettings'
    [void](Page-Action 'AlbumItems' 'Branch')
    [void](Page-Action 'AlbumItems' 'Album2')
    Click 'NextPage'
    [void](Page-Action 'AlbumItems' 'Album1')
    Click-Crumb 'Library'
    [void](Page-Action 'AlbumItems' 'Alpha')
    [void](Page-Action 'AlbumItems' 'Beta')
    Close-Album
    Start-Album
    Click 'Settings'
    if ((Range 'CoverWidth').Current.Value -ne 100 -or (Range 'CoversPerPage').Current.Value -ne 2) { throw 'Layout preferences did not survive restart' }
    (Range 'CoverWidth').SetValue(320)
    (Range 'CoversPerPage').SetValue(100)
    Click 'CancelSettings'
    $saved=Read-Preferences
    if ($saved.coverWidth -ne 100 -or $saved.coversPerPage -ne 2) { throw 'Cancelled cover settings were written' }
    Write-Output 'PASS breadcrumbs for repeated names, ancestor and home jumps, and narrow-window overflow'
    Write-Output 'PASS independent cover width and page count, reflow, cancel and restart'
    Write-Output 'PASS vertical wheel over root, group and photo pages, half and multiple detents'
}
function Set-WindowSize([int]$width,[int]$height) {
    if (![AlbumSettingsPicker]::SetWindowPos($app.MainWindowHandle,[IntPtr]::Zero,0,0,$width,$height,0x16)) { throw 'Could not resize the test window' }
    [void](Wait-For 'test window resized' {
        $rect=$window.Current.BoundingRectangle
        [Math]::Abs($rect.Width-$width) -lt 2 -and [Math]::Abs($rect.Height-$height) -lt 2
    })
}
function Measure-GridPage {
    $grid=Control 'AlbumItems'
    $listItem=[Windows.Automation.PropertyCondition]::new([Windows.Automation.AutomationElement]::ControlTypeProperty,[Windows.Automation.ControlType]::ListItem)
    $result=Wait-For 'full rows and columns of visible tiles' {
        if (!$grid.Current.IsEnabled) { return }
        $area=$grid.Current.BoundingRectangle
        $bounds=@($grid.FindAll([Windows.Automation.TreeScope]::Descendants,$listItem) |
            Where-Object { !$_.Current.IsOffscreen } | ForEach-Object { $_.Current.BoundingRectangle })
        if (!$bounds.Count -or $bounds[0].Width -le 0 -or $bounds[0].Height -le 0) { return }
        $cols=[Math]::Max(1,[int][Math]::Floor(($area.Width+0.1)/$bounds[0].Width))
        $rows=[Math]::Max(1,[int][Math]::Floor(($area.Height+0.1)/$bounds[0].Height))
        if ($bounds.Count -ne $cols*$rows) { return }
        foreach ($rect in $bounds) {
            if ($rect.Left -lt $area.Left-1 -or $rect.Top -lt $area.Top-1 -or $rect.Right -gt $area.Right+1 -or $rect.Bottom -gt $area.Bottom+1) { return }
        }
        if (@($bounds.Left | Sort-Object -Unique).Count -ne $cols -or @($bounds.Top | Sort-Object -Unique).Count -ne $rows) { return }
        [pscustomobject]@{Count=$bounds.Count;Columns=$cols;Rows=$rows;Width=$area.Width;Height=$area.Height;CellWidth=$bounds[0].Width;CellHeight=$bounds[0].Height}
    }
    Write-Host ("Grid {0}x{1}, cell {2}x{3}, {4} columns x {5} rows = {6}" -f $result.Width,$result.Height,$result.CellWidth,$result.CellHeight,$result.Columns,$result.Rows,$result.Count)
    $result
}
function Test-PageOrder([int]$capacity,[string[]]$expected) {
    $condition=[Windows.Automation.PropertyCondition]::new([Windows.Automation.AutomationElement]::ControlTypeProperty,[Windows.Automation.ControlType]::ListItem)
    for ($offset=0; $offset -lt $expected.Count; $offset+=$capacity) {
        $count=[Math]::Min($capacity,$expected.Count-$offset)
        $grid=Control 'AlbumItems'
        $names=@(Wait-For "rendered page at offset $offset" {
            $items=@($grid.FindAll([Windows.Automation.TreeScope]::Descendants,$condition) |
                Where-Object { !$_.Current.IsOffscreen } | ForEach-Object { $_.Current.Name })
            if ($items.Count -eq $count -and $items[0] -eq $expected[$offset]) { $items }
        })
        for ($j=0; $j -lt $count; ++$j) {
            if ($names[$j] -ne $expected[$offset+$j]) { throw "Unexpected grid item at index $($offset+$j)" }
        }
        if ($offset+$count -lt $expected.Count) { Click 'NextPage' }
    }
    if ((Elements ([Windows.Automation.AutomationElement]::AutomationIdProperty) 'NextPage').Current.IsEnabled) { throw 'Extra page after final item' }
}
function Zoom-Photo {
    foreach ($level in '125%','150%','200%') {
        Click 'ZoomIn'
        [void](Wait-For "zoom $level" { (Control 'ZoomPercent').Current.Name -eq $level })
    }
}
function Test-PhotoPan {
    Zoom-Photo
    $scroll=Control-Pattern 'PhotoScroller' ([Windows.Automation.ScrollPattern]::Pattern)
    $area=(Control 'PhotoScroller').Current.BoundingRectangle
    $x=[int]($area.Left+$area.Width/2)
    $y=[int]($area.Top+$area.Height/2)
    if (!$scroll.Current.HorizontallyScrollable -or !$scroll.Current.VerticallyScrollable) { throw 'Zoomed square photo must overflow both axes' }
    # UI Automation's Current properties are live. Keep the numeric values for comparison.
    $left=$scroll.Current.HorizontalScrollPercent
    $top=$scroll.Current.VerticalScrollPercent
    [AlbumSettingsPicker]::Drag($app.MainWindowHandle,$x,$y,-55,-65)
    Start-Sleep -Milliseconds 120
    $right=$scroll.Current.HorizontalScrollPercent
    $bottom=$scroll.Current.VerticalScrollPercent
    if ($right -le $left -or $bottom -le $top) {
        throw "Left/up drag did not pan both axes: ($left,$top) -> ($right,$bottom)"
    }
    Start-Sleep -Milliseconds 120
    if ($scroll.Current.HorizontalScrollPercent -ne $right -or $scroll.Current.VerticalScrollPercent -ne $bottom) { throw 'Photo moved after release' }
    $scroll.SetScrollPercent(2,2)
    [void](Wait-For 'near both scroll boundaries' { $scroll.Current.HorizontalScrollPercent -lt 4 -and $scroll.Current.VerticalScrollPercent -lt 4 })
    [AlbumSettingsPicker]::Drag($app.MainWindowHandle,$x,$y,55,65)
    if ($scroll.Current.HorizontalScrollPercent -ne 0 -or $scroll.Current.VerticalScrollPercent -ne 0) { throw 'Drag did not stop at the top left corner' }
    Click 'FitView'
    [void](Wait-For 'fit after panning' { (Control 'ZoomPercent').Current.Name -eq '100%' -and !$scroll.Current.HorizontallyScrollable -and !$scroll.Current.VerticallyScrollable })
    [AlbumSettingsPicker]::Drag($app.MainWindowHandle,$x,$y,-55,-65)
    if ($scroll.Current.HorizontallyScrollable -or $scroll.Current.VerticallyScrollable) { throw 'Fit image moved on drag' }
    Write-Output ("PASS left-button drag ({0:F1}%, {1:F1}%) -> ({2:F1}%, {3:F1}%), release, boundary and fit reset" -f $left,$top,$right,$bottom)

    $name=(Control 'Photo').Current.Name
    Click 'Playback'
    (Range 'Duration').SetValue(3)
    $clock=[Diagnostics.Stopwatch]::StartNew()
    Click 'StartPlayback'
    [void](Control 'StopPlayback')
    Start-Sleep -Milliseconds 1100
    Zoom-Photo
    $top=$scroll.Current.VerticalScrollPercent
    [AlbumSettingsPicker]::Drag($app.MainWindowHandle,$x,$y,-55,-65)
    if ($scroll.Current.VerticalScrollPercent -le $top) { throw 'Playback prevented panning' }
    [void](Wait-For 'next photo after panning during playback' { (Control 'Photo').Current.Name -ne $name })
    $elapsed=$clock.ElapsedMilliseconds
    if ($elapsed -lt 2900 -or $elapsed -gt 3950) { throw "Panning changed the 3 s playback interval ($elapsed ms)" }
    [void](Control 'StopPlayback')
    [void](Wait-For 'fit on the next photo' { (Control 'ZoomPercent').Current.Name -eq '100%' })
    Click 'StopPlayback'
    [void](Control 'Playback')
    Write-Output "PASS pan during playback, automatic advance after $elapsed ms and fit reset"
}
function Wait-Photo([string]$name) {
    [void](Wait-For "photo $name" { (Control 'Photo').Current.Name -eq $name })
}
function Photo-Target([int]$side) {
    Wait-For "unobstructed photo area on side $side" {
        $area=(Control 'PhotoScroller').Current.BoundingRectangle
        if ($area.Width -lt 100 -or $area.Height -lt 60 -or !$window.Current.BoundingRectangle.Contains($area)) { return }
        $x=[int]($area.Left+$area.Width/2+$side*($area.Width/2-24))
        $y=[int]($area.Top+$area.Height/2)
        if ([AlbumSettingsPicker]::ReadyForMouse($app.MainWindowHandle,$x,$y)) {
            [pscustomobject]@{X=$x;Y=$y}
        }
    }
}
function Click-PhotoAt([int]$side) {
    $target=Photo-Target $side
    [AlbumSettingsPicker]::ClickAt($app.MainWindowHandle,$target.X,$target.Y)
}
function Test-PhotoEdges([string]$previous,[string]$selected,[string]$next) {
    Wait-Photo $selected
    Click-PhotoAt 0
    Wait-Photo $selected
    Click-PhotoAt 1
    Wait-Photo $next
    Click-PhotoAt -1
    Wait-Photo $selected
    Zoom-Photo
    $target=Photo-Target -1
    $scroll=Control-Pattern 'PhotoScroller' ([Windows.Automation.ScrollPattern]::Pattern)
    $start=$scroll.Current.HorizontalScrollPercent
    [AlbumSettingsPicker]::Drag($app.MainWindowHandle,$target.X,$target.Y,55,10)
    Wait-Photo $selected
    if ((Control 'ZoomPercent').Current.Name -ne '200%' -or $scroll.Current.HorizontalScrollPercent -ge $start) {
        throw 'Dragging from the edge did not pan the zoomed photo'
    }
    Click-PhotoAt -1
    Wait-Photo $previous
    if ((Control 'ZoomPercent').Current.Name -ne '100%') { throw 'Edge navigation retained the previous zoom' }
    Click-PhotoAt 1
    Wait-Photo $selected
    Write-Output "PASS viewer centre, left/right margins, zoomed edge drag and clicks ($previous / $selected / $next)"

    Click 'Playback'
    (Range 'Duration').SetValue(2.5)
    Click 'StartPlayback'
    [void](Control 'StopPlayback')
    Start-Sleep -Milliseconds 1100
    $target=Photo-Target -1
    $clock=[Diagnostics.Stopwatch]::StartNew()
    [AlbumSettingsPicker]::ClickAt($app.MainWindowHandle,$target.X,$target.Y)
    Wait-Photo $previous
    [void](Control 'StopPlayback')
    Wait-Photo $selected
    $elapsed=$clock.ElapsedMilliseconds
    if ($elapsed -lt 2400 -or $elapsed -gt 3500) { throw "Left edge failed to restart the 2.5 s interval ($elapsed ms)" }
    Click-PhotoAt 1
    Wait-Photo $next
    Click 'StopPlayback'
    [void](Control 'Playback')
    Click-PhotoAt -1
    Wait-Photo $selected
    Write-Output "PASS both edges during playback, automatic advance after $elapsed ms from a left click"
}
function Test-PhotoBoundary([string]$name,[int]$direction) {
    Click-AlbumItem $name
    Wait-Photo $name
    Click 'ZoomIn'
    [void](Wait-For 'boundary zoom' { (Control 'ZoomPercent').Current.Name -eq '125%' })
    Click-PhotoAt $direction
    Start-Sleep -Milliseconds 200
    if ((Control 'Photo').Current.Name -ne $name -or (Control 'ZoomPercent').Current.Name -ne '125%') {
        throw "Boundary click wrapped or reset $name"
    }
    [AlbumSettingsPicker]::Escape($app.MainWindowHandle)
    [void](Page-Action 'AlbumItems' $name)
    Write-Output "PASS edge at $name preserves photo, zoom and source page"
}
function Test-AdaptivePhotos {
    $initial=$window.Current.BoundingRectangle
    $expected=@('Page.png')+@(51..1 | ForEach-Object { 'P{0:D2}.png' -f $_ })
    try {
        Set-WindowSize 670 510
        $small=Measure-GridPage
        Wheel-Over 'Page.png' -120
        [void](Page-Action 'AlbumItems' $expected[$small.Count])
        Click-Crumb 'Leaf'
        [void](Page-Action 'AlbumItems' $expected[$small.Count])
        Set-WindowSize 1030 510
        $wide=Measure-GridPage
        [void](Page-Action 'AlbumItems' $expected[$small.Count])
        Set-WindowSize 1030 790
        $tall=Measure-GridPage
        if ($small.Columns -ge $wide.Columns -or $wide.Rows -ge $tall.Rows) { throw 'Photos failed to adapt to width and height' }
        $picked=$expected[$tall.Count-1]
        Click-AlbumItem $picked
        [void](Control 'ZoomIn')
        Set-WindowSize 670 510
        if ($Edges) { Test-PhotoEdges $expected[$tall.Count-2] $picked $expected[$tall.Count] }
        if ($Pan) { Test-PhotoPan }
        [AlbumSettingsPicker]::Escape($app.MainWindowHandle)
        [void](Page-Action 'AlbumItems' $picked)
        $offset=$tall.Count-1
        $offset-=$offset%$small.Count
        while ($offset -gt 0) {
            Click 'PrevPage'
            $offset-=$small.Count
            [void](Page-Action 'AlbumItems' $expected[$offset])
        }
        if ($Edges) { Test-PhotoBoundary $expected[0] -1 }
        Test-PageOrder $small.Count $expected
        [void](Page-Action 'AlbumItems' 'P01.png')
        # Repeated reflow must use the saved position, never a previously rounded page start.
        $anchor=$expected.Count-1
        $anchor-=$anchor%$small.Count
        foreach ($size in @(@(1030,790,$tall.Count),@(1030,510,$wide.Count),@(670,510,$small.Count))) {
            Set-WindowSize $size[0] $size[1]
            $first=$anchor-($anchor%$size[2])
            [void](Page-Action 'AlbumItems' $expected[$first])
            [void](Page-Action 'AlbumItems' $expected[$anchor])
        }
        [void](Page-Action 'AlbumItems' 'P01.png')
        if ($Edges) { Test-PhotoBoundary $expected[-1] 1 }
        Write-Output "PASS 52 photos across adaptive pages, wheel, resize, Esc to $picked and previous page"
        Write-Output "PASS last-page anchor at index $anchor survives three consecutive resizes"
    } finally {
        Set-WindowSize ([int]$initial.Width) ([int]$initial.Height)
    }
}
function Test-AdaptiveLibrary {
    $initial=$window.Current.BoundingRectangle
    Click 'Settings'
    (Auto-Mode).Toggle()
    (Range 'CoverWidth').SetValue(140)
    Click 'SaveSettings'
    [void](Wait-For 'automatic paging saved' { (Read-Preferences).autoCoverPage })
    try {
        Set-WindowSize 670 510
        Click-LocationControl (Control 'ChildLocations')
        Choose-Location 'ChildList' (Join-Path $qa 'Beta')
        [void](Page-Action 'AlbumItems' 'Book093')
        $small=Measure-GridPage
        Click 'NextPage'
        [void](Control 'PrevPage')
        Set-WindowSize 1030 510
        [void](Page-Action 'AlbumItems' 'Book093')
        $wide=Measure-GridPage
        Set-WindowSize 1030 790
        $tall=Measure-GridPage
        if ($small.Columns -ge $wide.Columns -or $wide.Rows -ge $tall.Rows) { throw 'Cover count failed to adapt independently to width and height' }
        Click 'Settings'
        (Range 'CoverWidth').SetValue(220)
        Click 'SaveSettings'
        [void](Wait-For 'wider automatic covers' { (Page-Action 'AlbumItems' 'Book093').Current.BoundingRectangle.Width -gt $tall.CellWidth*1.3 })
        $large=Measure-GridPage
        if ($large.Count -ge $tall.Count) { throw 'Cover size did not affect capacity' }
        Click-LocationControl (Control 'ChildLocations')
        [void](Page-Action 'ChildList' 'Book093')
        $scroll=(Control 'ChildList').GetCurrentPattern([Windows.Automation.ScrollPattern]::Pattern)
        $scroll.SetScrollPercent(-1,100)
        Choose-Location 'ChildList' 'Book001'
        [void](Page-Action 'AlbumItems' 'Page.png')
        Click-Crumb 'Beta'
        [void](Page-Action 'AlbumItems' 'Book093')
        $groups=@(95..0 | Where-Object { $_ % 3 -eq 0 })
        $albums=@(95..0 | Where-Object { $_ % 3 -ne 0 })
        Test-PageOrder $large.Count @(($groups+$albums) | ForEach-Object { 'Book{0:D3}' -f $_ })
        Write-Output 'PASS all 32 folders followed by 64 albums in descending natural order across page boundaries'
        Click-LocationControl (Control 'ChildLocations')
        Choose-Location 'ChildList' 'Book093'
        [void](Page-Action 'AlbumItems' '內頁')
        Click-LocationControl (Control 'ChildLocations')
        Choose-Location 'ChildList' '內頁'
        [void](Page-Action 'AlbumItems' 'Page.png')
        Click-Crumb 'Book093'
        [void](Page-Action 'AlbumItems' '內頁')
        Click-Crumb 'Beta'
        Click-AlbumItem 'Book090'
        Click-AlbumItem $longName
        [void](Page-Action 'AlbumItems' 'Page.png')
        Set-WindowSize 420 570
        Click-LocationControl (Control 'ChildLocations')
        Choose-Location 'AncestorList' 'Beta\Book090'
        [void](Page-Action 'AlbumItems' $longName)
        Set-WindowSize 1030 790
        Click-Crumb 'Library'
        [void](Page-Action 'AlbumItems' 'Alpha')
        Write-Output 'PASS responsive rows, columns, cover scale and direct navigation to off-page folders and albums'
    } finally {
        Set-WindowSize ([int]$initial.Width) ([int]$initial.Height)
    }
}
function Read-Preferences {
    $share=[IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete
    $stream=[IO.File]::Open($config,[IO.FileMode]::Open,[IO.FileAccess]::Read,$share)
    $reader=[IO.StreamReader]::new($stream,[Text.Encoding]::UTF8)
    try { $json=$reader.ReadToEnd() } finally { $reader.Dispose() }
    $json | ConvertFrom-Json
}
function Start-Album {
    $start=[Diagnostics.ProcessStartInfo]::new($exe)
    $start.UseShellExecute=$false
    $start.WindowStyle=[Diagnostics.ProcessWindowStyle]::Hidden
    $start.WorkingDirectory=$qa
    $start.EnvironmentVariables['USERPROFILE']=$profileDir
    $start.EnvironmentVariables['LOCALAPPDATA']=$local
    $start.EnvironmentVariables['APPDATA']=Join-Path $profileDir 'AppData\Roaming'
    $launcher=[Diagnostics.Process]::Start($start)
    if (!$launcher.WaitForExit(45000) -or $launcher.ExitCode) { throw 'Standalone launcher failed' }
    $prefix=(Join-Path $data 'Runtime')+'\'
    $script:app=Wait-For 'isolated album window' {
        Get-Process -Name HandsFreeAlbum -ErrorAction SilentlyContinue | Where-Object {
            $_.Path -and $_.Path.StartsWith($prefix,[StringComparison]::OrdinalIgnoreCase) -and $_.MainWindowHandle -ne 0
        } | Select-Object -First 1
    }
    $script:window=[Windows.Automation.AutomationElement]::FromHandle($app.MainWindowHandle)
}
function Close-Album {
    if ($app -and !$app.HasExited) {
        [void]$app.CloseMainWindow()
        if (!$app.WaitForExit(5000)) { $app.Kill(); throw 'Test window did not close normally' }
    }
}

function Test-HistoryRestoration {
    Start-Album
    Click 'Settings'
    Click 'AddPath'
    Set-PathField 0 (Join-Path $qa 'Alpha')
    Change-Language 'English'
    Click 'SaveSettings'
    foreach ($name in 'Alpha','Branch','Same','Same','Leaf') { Click-AlbumItem $name }
    [void](Page-Action 'AlbumItems' 'Page.png')
    $ordered=@('Page.png')+@(51..1 | ForEach-Object { 'P{0:D2}.png' -f $_ })
    Set-WindowSize 1030 790
    $wide=Measure-GridPage
    Set-WindowSize 670 510
    $small=(Measure-GridPage).Count
    $anchor=$ordered.Count-1-(($ordered.Count-1)%$small)
    $wideStart=$anchor-($anchor%$wide.Count)
    if (($wideStart-($wideStart%$small)) -eq $anchor) { throw 'Test window capacities do not exercise anchor drift' }
    for ($i=$small;$i -le $anchor;$i+=$small) {
        Click 'NextPage'
        [void](Page-Action 'AlbumItems' $ordered[$i])
    }
    [AlbumSettingsPicker]::NavigateHistory($app.MainWindowHandle,$false)
    [void](Page-Action 'AlbumItems' 'Leaf')
    Set-WindowSize 1030 790
    [void](Wait-For 'wide parent grid' {
        $bounds=(Control 'AlbumItems').Current.BoundingRectangle
        [math]::Abs($bounds.Width-$wide.Width) -lt 3 -and [math]::Abs($bounds.Height-$wide.Height) -lt 3
    })
    [AlbumSettingsPicker]::NavigateHistory($app.MainWindowHandle,$true)
    [void](Page-Action 'AlbumItems' $ordered[$wideStart])
    [void](Page-Action 'AlbumItems' $ordered[$anchor])
    Set-WindowSize 670 510
    Test-PageOrder $small ($ordered[$anchor..($ordered.Count-1)])
    Write-Output "PASS resize $small/$($wide.Count)/$small restored $($ordered[$anchor]) through $($ordered[-1]) on the last page"

    Set-WindowSize 1030 790
    Click-AlbumItem $ordered[$anchor]
    Wait-Photo $ordered[$anchor]
    Click 'Library'
    [void](Page-Action 'AlbumItems' $ordered[$anchor])
    Click-Crumb 'Alpha'
    Click-AlbumItem 'Album1'
    [void](Page-Action 'AlbumItems' 'Page.png')
    Click 'Viewer'
    Wait-Photo $ordered[$anchor]
    [AlbumSettingsPicker]::Escape($app.MainWindowHandle)
    [void](Page-Action 'AlbumItems' $ordered[$anchor])
    [AlbumSettingsPicker]::NavigateHistory($app.MainWindowHandle,$false)
    [void](Page-Action 'Breadcrumb' 'Album1')
    [void](Page-Action 'AlbumItems' 'Page.png')
    [AlbumSettingsPicker]::NavigateHistory($app.MainWindowHandle,$true)
    [void](Page-Action 'AlbumItems' $ordered[$anchor])
    Write-Output "PASS Esc returned to Leaf, Back restored Album1 and Forward restored $($ordered[$anchor])"

    Close-Album
    Start-Album
    Click-AlbumItem 'Alpha'
    Click-AlbumItem 'Album1'
    [void](Page-Action 'AlbumItems' 'Page.png')
    [AlbumSettingsPicker]::NavigateHistory($app.MainWindowHandle,$false)
    [void](Page-Action 'AlbumItems' 'Album1')
    Rename-Item -LiteralPath (Join-Path $qa 'Alpha\Album1') -NewName 'AlbumRenamed'
    Click 'Refresh'
    [void](Page-Action 'AlbumItems' 'AlbumRenamed')
    [AlbumSettingsPicker]::NavigateHistory($app.MainWindowHandle,$true)
    [void](Page-Action 'AlbumItems' 'AlbumRenamed')
    [AlbumSettingsPicker]::NavigateHistory($app.MainWindowHandle,$false)
    [void](Page-Action 'AlbumItems' 'Alpha')
    [AlbumSettingsPicker]::NavigateHistory($app.MainWindowHandle,$true)
    [void](Page-Action 'AlbumItems' 'AlbumRenamed')
    Write-Output 'PASS Forward skipped the renamed folder, stayed in Alpha and preserved Back and Forward'
}

Write-Output "Fixture $qa"
if ($AlbumMenuOnly) {
    try {
        Start-Album
        Click 'Settings'
        Click 'AddPath'
        Set-PathField 0 (Join-Path $qa 'Alpha')
        Click 'SaveSettings'
        Click-AlbumItem 'Alpha'
        $tile=Page-Action 'AlbumItems' 'Album1'
        $hwnd=$app.MainWindowHandle
        if (![AlbumSettingsPicker]::SetWindowPos($hwnd,[IntPtr](-1),0,0,0,0,0x43)) { throw 'Could not show the test window' }
        try {
            $rect=$tile.Current.BoundingRectangle
            $x=[int]($rect.Left+$rect.Width/2); $y=[int]($rect.Top+$rect.Height/3)
            [void](Wait-For 'unobstructed test cover' { [AlbumSettingsPicker]::ReadyForMouse($hwnd,$x,$y) })
            [AlbumSettingsPicker]::ClickAt($hwnd,$x,$y,0,$true)
            if ((Control 'DeleteAlbum').Current.Name -ne '刪除') { throw 'Delete menu label' }
            Click 'AlbumProperties'
            [void](Wait-For 'album path in properties' {
                Elements ([Windows.Automation.AutomationElement]::NameProperty) (Join-Path $qa 'Alpha\Album1')
            })
            Write-Output 'PASS right click opened album menu, delete entry and properties with the expected path'
        } finally { [void][AlbumSettingsPicker]::SetWindowPos($hwnd,[IntPtr](-2),0,0,0,0,0x13) }
    } finally { Close-Album }
    return
}
if ($ThemeOnly) {
    try {
        Start-Album
        Click 'Settings'
        Assert-Theme '白'
        Select-Preference 'Theme' '黑'
        Click 'CancelSettings'
        Click 'Settings'
        Assert-Theme '白'
        foreach ($step in @(
            @{ choice='黃（護眼）'; language='English'; tag='yellow'; restored='Yellow (eye comfort)' }
            @{ choice='Black'; language='简体中文'; tag='black'; restored='黑' }
            @{ choice='白'; language='繁體中文'; tag='white'; restored='白' }
        )) {
            Select-Preference 'Theme' $step.choice
            Change-Language $step.language
            Click 'SaveSettings'
            [void](Wait-For 'saved theme' { (Read-Preferences).theme -eq $step.tag })
            [void](Control 'Settings')
            Close-Album
            Start-Album
            Click 'Settings'
            Assert-Theme $step.restored
            Write-Output "PASS $($step.tag) restored in $($step.language)"
        }
    } finally { Close-Album }
    return
}
if ($HistoryOnly) {
    try { Test-HistoryRestoration } finally { Close-Album }
    return
}
try {
    Start-Album
    Click 'Settings'
    if ((Range 'DefaultDuration').Current.Value -ne 4.5) { throw 'Old duration was lost' }
    Assert-Theme '白'
    Select-Preference 'Theme' '黑'
    Click 'AddPath'
    Set-PathField 0 (Join-Path $qa 'Alpha')
    Change-Language 'English'
    (Range 'DefaultDuration').SetValue(30)
    Click 'CancelSettings'
    if ((Read-Preferences).roots.Count -ne 0 -or (Read-Preferences).language) { throw 'Cancelled draft was saved' }
    Write-Output 'PASS legacy 4.5 s and cancelling a settings draft'

    Click 'Settings'
    Assert-Theme '白'
    Select-Preference 'Theme' '黃（護眼）'
    Click 'AddPath'; Set-PathField 0 ('"'+(Join-Path $qa 'Alpha')+'"')
    Click 'AddPath'; Set-PathField 1 (Join-Path $qa 'Beta')
    Change-Language 'English'
    (Range 'DefaultDuration').SetValue(30)
    Click 'SaveSettings'
    [void](Wait-For 'saved English and two folders' { $s=Read-Preferences; $s.roots.Count -eq 2 -and $s.language -eq 'en' -and $s.defaultDurationMs -eq 30000 })
    if ((Control 'Settings').Current.Name -ne 'Settings') { throw 'Settings button language' }
    if ((Read-Preferences).theme -ne 'yellow') { throw 'Yellow theme was not saved' }
    [void](Control 'AlbumItems')
    Test-LibraryNavigation
    Test-AdaptiveLibrary
    Click 'Settings'
    Assert-Theme 'Yellow (eye comfort)'
    Choose-Folder
    if ((Control 'RootPath').GetCurrentPattern([Windows.Automation.ValuePattern]::Pattern).Current.Value -ne (Join-Path $qa 'Alpha')) { throw 'Cancelled folder picker changed the path' }
    Set-PathField 0 (Join-Path $qa 'Beta')
    Click 'SaveSettings'
    [void](Control 'SettingsError')
    if ((Read-Preferences).roots[0].name -ne 'Alpha') { throw 'Invalid edit changed the library' }
    Set-PathField 0 'draft-before-picker'
    Choose-Folder -Confirm
    $returned=(Control 'RootPath').GetCurrentPattern([Windows.Automation.ValuePattern]::Pattern).Current.Value
    if (![IO.Path]::IsPathRooted($returned) -or ![IO.Directory]::Exists($returned)) { throw 'The confirmed folder was not returned to the draft' }
    Set-PathField 0 (Join-Path $qa 'Gamma')
    Click 'RemovePath' 1
    Select-Preference 'Theme' 'Black'
    Change-Language '简体中文'
    (Range 'DefaultDuration').SetValue(0.5)
    Click 'SaveSettings'
    [void](Wait-For 'saved replacement' { $s=Read-Preferences; $s.roots.Count -eq 1 -and $s.roots[0].name -eq 'Gamma' -and $s.language -eq 'zh-Hans' })
    if ((Control 'Settings').Current.Name -ne '设置') { throw 'Simplified settings button' }
    if ((Read-Preferences).theme -ne 'black') { throw 'Black theme was not saved' }
    Write-Output 'PASS add, replace, remove, picker selection, cancellation and duplicate validation'

    Close-Album
    Start-Album
    Click-AlbumItem 'Gamma'
    Click-AlbumItem 'Page.png'
    Click 'Playback'
    if ((Range 'Duration').Current.Value -ne 0.5) { throw 'Reopened playback missed the default' }
    (Range 'Duration').SetValue(2.5)
    Click 'StartPlayback'
    [void](Wait-For 'session override saved independently' { $s=Read-Preferences; $s.durationMs -eq 2500 -and $s.defaultDurationMs -eq 500 })
    if ($Formats) {
        foreach ($name in $photos) { Wait-Photo $name }
        $notice=Join-Path (Split-Path $app.Path) 'ThirdPartyNotices.txt'
        if ((Get-FileHash -LiteralPath $notice).Hash -ne (Get-FileHash -LiteralPath (Join-Path $repo 'third_party\codecs\ThirdPartyNotices.txt')).Hash) {
            throw 'Missing or stale image codec notices in standalone runtime'
        }
        Write-Output 'PASS packaged viewer playback through all seven extensions in mixed natural order and codec notices'
        [AlbumSettingsPicker]::Arrow($app.MainWindowHandle,$false)
        Wait-Photo 'P2.WeBp'
        $fromLeft=[Diagnostics.Stopwatch]::StartNew()
        [AlbumSettingsPicker]::Arrow($app.MainWindowHandle,$false)
        Wait-Photo 'P2-extra.JPG'
        Start-Sleep -Milliseconds 700
        $fromRight=[Diagnostics.Stopwatch]::StartNew()
        [AlbumSettingsPicker]::Arrow($app.MainWindowHandle,$true)
        Wait-Photo 'P2.WeBp'
        if ($fromLeft.ElapsedMilliseconds -ge 2500) { throw 'Right arrow did not advance before automatic playback' }
        Wait-Photo 'P1.SvG'
        $elapsed=$fromRight.ElapsedMilliseconds
        if ($elapsed -lt 2500) { throw 'Playback did not reset its deadline after the right arrow' }
        [void](Control 'StopPlayback')
        Write-Output "PASS packaged playback across SVG, WebP and JPG with left/right keys, automatic advance after $elapsed ms"
    }
    Click 'StopPlayback'
    Click 'Settings'
    if ((Range 'DefaultDuration').Current.Value -ne 0.5) { throw 'Temporary playback override changed default' }
    Assert-Theme '黑'
    Select-Preference 'Theme' '白'
    Change-Language '繁體中文'
    Click 'SaveSettings'
    if ((Control 'Settings').Current.Name -ne '設置') { throw 'Traditional settings button' }
    if ((Read-Preferences).theme -ne 'white') { throw 'White theme was not saved' }
    Write-Output 'PASS theme default, cancel, localization and persistence across restart'
    if (!(Test-Path -LiteralPath (Join-Path $qa 'Beta\Book001\Page.png'))) { throw 'Removed folder lost an original' }
    Write-Output 'PASS three languages, persisted paths, reopened image and independent playback duration'
} catch {
    Write-Warning $_.ScriptStackTrace
    throw
} finally { Close-Album }
