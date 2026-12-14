#include "DesktopPetShell.h"
#include "DesktopPetSettings.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogDesktopPetShell, Log, All);

void FDesktopPetShell::Attach(HWND InWindow)
{
    Window = InWindow;
    const HRESULT Init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bUninitializeCOM = SUCCEEDED(Init);
    // UE 已用其他 COM 模型初始化时仍可创建任务栏对象，不重复反初始化该线程。
    if (SUCCEEDED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&Taskbar))))
    {
        if (FAILED(Taskbar->HrInit()))
        {
            Taskbar->Release();
            Taskbar = nullptr;
        }
    }
    TaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    TaskbarButtonCreated = RegisterWindowMessageW(L"TaskbarButtonCreated");
    ChangeWindowMessageFilterEx(Window, TaskbarCreated, MSGFLT_ALLOW, nullptr);
    ChangeWindowMessageFilterEx(Window, TaskbarButtonCreated, MSGFLT_ALLOW, nullptr);
    // 继承打包 EXE 的应用图标；项目更换应用图标后无需在插件中绑定角色资产。
    wchar_t Executable[32768]{};
    GetModuleFileNameW(nullptr, Executable, UE_ARRAY_COUNT(Executable));
    // 编辑器独立运行的 EXE 属于引擎；先使用项目在 Windows 设置中选择的原始 ICO。
    const FString ProjectIcon = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Build/Windows/Application.ico"));
    Icon = static_cast<HICON>(LoadImageW(nullptr, *ProjectIcon, IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_LOADFROMFILE));
    // 打包后使用游戏 EXE 的专用资源 ID，不能取索引 0（可能是 UE 默认图标）。
    if (!Icon && !GIsEditor)
        Icon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(123), IMAGE_ICON,
            GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));
    if (!Icon) ExtractIconExW(Executable, 0, nullptr, &Icon, 1);
    bOwnIcon = Icon != nullptr;
    if (!Icon)
    {
        Icon = LoadIconW(nullptr, IDI_APPLICATION);
    }
    SendMessageW(Window, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(Icon));
}
void FDesktopPetShell::ApplyWindowStyle()
{
    if (!Window) return;
    const LONG_PTR OldStyle = GetWindowLongPtr(Window, GWL_EXSTYLE);
    const LONG_PTR NewStyle = (OldStyle & ~(WS_EX_APPWINDOW | WS_EX_TOOLWINDOW)) |
        (bAllowWindowSwitching && !bInTray ? WS_EX_APPWINDOW : WS_EX_TOOLWINDOW);
    if (OldStyle == NewStyle) return;

    // Shell 缓存可见窗口的身份；先隐藏再修改，避免遗留或缺失的切换入口。
    // 保留同一 HWND、分层位图、位置和置顶位；托盘/预热中的窗口绝不能被提前显示。
    const bool bWasVisible = IsWindowVisible(Window) != 0;
    const bool bWasForeground = GetForegroundWindow() == Window;
    if (bWasVisible) ShowWindow(Window, SW_HIDE);
    SetWindowLongPtr(Window, GWL_EXSTYLE, NewStyle);
    SetWindowPos(Window, nullptr, 0, 0, 0, 0,
        SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    if (bWasVisible)
    {
        ShowWindow(Window, SW_SHOWNOACTIVATE);
        if (bWasForeground) SetForegroundWindow(Window);
    }
}
void FDesktopPetShell::ApplyTaskbar()
{
    // COM 调用可能泵送 TaskbarButtonCreated；不能在回调里再次递归 AddTab。
    if (!Window || bApplyingTaskbar) return;
    TGuardValue<bool> Applying(bApplyingTaskbar, true);
    // TaskbarButtonCreated 会再次校准，避免 Explorer 异步创建按钮后覆盖策略。
    bTaskbarPolicyApplied = Taskbar && SUCCEEDED(
        bAllowWindowSwitching && !bInTray && IsWindowVisible(Window)
            ? Taskbar->AddTab(Window) : Taskbar->DeleteTab(Window));
}
void FDesktopPetShell::ApplyFlags(bool bAllowWindowSwitchingIn, bool bAllowCaptureIn)
{
    bAllowWindowSwitching = bAllowWindowSwitchingIn;
    bAllowCapture = bAllowCaptureIn;
    ApplyWindowStyle();
    ApplyTaskbar();
    // 这是 Windows 捕获排除提示，不是进程隐藏，也不承诺阻止所有第三方捕获路径。
    bCapturePolicyApplied = SetWindowDisplayAffinity(Window, bAllowCapture ? WDA_NONE : WDA_EXCLUDEFROMCAPTURE) != 0;
    if (!bCapturePolicyApplied)
    {
        UE_LOG(LogDesktopPetShell, Warning, TEXT("Window capture policy failed: %u"), GetLastError());
    }
}
NOTIFYICONDATAW FDesktopPetShell::MakeIconData() const
{
    NOTIFYICONDATAW Data{};
    Data.cbSize = sizeof(Data);
    Data.hWnd = Window;
    Data.uID = 1;
    Data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    Data.uCallbackMessage = CallbackMessage;
    Data.hIcon = Icon;
    const FString Tip = GetDefault<UDesktopPetSettings>()->TrayTooltip;
    FCString::Strncpy(Data.szTip, *Tip, UE_ARRAY_COUNT(Data.szTip));
    return Data;
}
bool FDesktopPetShell::AddTrayIcon()
{
    auto Data = MakeIconData();
    // 重复的 TaskbarCreated 通知不一定意味着图标已删除；允许更新仍存在的同一入口。
    if (!Shell_NotifyIconW(NIM_ADD, &Data) && !Shell_NotifyIconW(NIM_MODIFY, &Data))
    {
        return false;
    }
    bIconAdded = true;
    Data.uVersion = NOTIFYICON_VERSION_4;
    if (!Shell_NotifyIconW(NIM_SETVERSION, &Data))
    {
        DeleteTrayIcon();
        return false;
    }
    return true;
}
void FDesktopPetShell::DeleteTrayIcon()
{
    if (!bIconAdded)
    {
        return;
    }
    auto Data = MakeIconData();
    Shell_NotifyIconW(NIM_DELETE, &Data);
    bIconAdded = false;
}
bool FDesktopPetShell::HideToTray()
{
    if (bInTray)
    {
        return true;
    }
    if (!Window || !AddTrayIcon())
    {
        return false;
    }
    bInTray = true;
    ShowWindow(Window, SW_HIDE);
    ApplyWindowStyle();
    ApplyTaskbar();
    return true;
}
bool FDesktopPetShell::RestoreFromTray(bool bShowWindow)
{
    if (!bInTray)
    {
        return false;
    }
    bInTray = false;
    // 在显示新画面前恢复最新置顶策略，避免短暂出现在错误的切换列表中。
    ApplyWindowStyle();
    if (bShowWindow)
    {
        ShowWindow(Window, SW_SHOWNOACTIVATE);
    }
    ApplyTaskbar();
    DeleteTrayIcon();
    return true;
}
FDesktopPetShell::EAction FDesktopPetShell::HandleMessage(UINT Message, WPARAM WParam, LPARAM LParam, bool bInputEnabled)
{
    if (Message == TaskbarCreated)
    {
        bIconAdded = false;
        // Explorer 重启后重新登记；如果恢复入口不可建立，自动恢复桌宠，避免不可操作。
        if (bInTray && !AddTrayIcon())
        {
            return EAction::Restore;
        }
        ApplyTaskbar();
    }
    if (Message == TaskbarButtonCreated)
    {
        ApplyTaskbar();
    }
    if (!bInputEnabled || Message != CallbackMessage || !bInTray || HIWORD(LParam) != 1)
    {
        return EAction::None;
    }
    const UINT Event = LOWORD(LParam);
    UE_LOG(LogDesktopPetShell, Verbose, TEXT("Tray callback: event=0x%04x icon=%u"), Event, HIWORD(LParam));
    // Version 4 also reports mouse activation as NIN_SELECT. Treat all activation
    // notifications as the same idempotent restore request; do not wait for another click.
    if (Event == NIN_SELECT || Event == WM_LBUTTONDBLCLK || Event == NIN_KEYSELECT)
    {
        return EAction::Restore;
    }
    if (Event == WM_CONTEXTMENU)
    {
        // 简单的恢复/退出菜单提供键盘及无双击设备的备用入口。
        HMENU Menu = CreatePopupMenu();
        if (!Menu)
        {
            return EAction::None;
        }
        AppendMenuW(Menu, MF_STRING, 1, L"显示小克");
        AppendMenuW(Menu, MF_STRING, 2, L"关闭");
        POINT Point{};
        GetCursorPos(&Point);
        SetForegroundWindow(Window);
        const UINT Choice =
            TrackPopupMenu(Menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, Point.x, Point.y, 0, Window, nullptr);
        DestroyMenu(Menu);
        PostMessageW(Window, WM_NULL, 0, 0);
        if (Choice == 1)
        {
            return EAction::Restore;
        }
        if (Choice == 2)
        {
            return EAction::Close;
        }
    }
    return EAction::None;
}
void FDesktopPetShell::Detach()
{
    DeleteTrayIcon();
    bInTray = false;
    if (Taskbar)
    {
        if (Window) Taskbar->DeleteTab(Window);
        Taskbar->Release();
        Taskbar = nullptr;
    }
    if (bOwnIcon && Icon)
    {
        DestroyIcon(Icon);
    }
    Icon = nullptr;
    bOwnIcon = false;
    Window = nullptr;
    if (bUninitializeCOM)
    {
        CoUninitialize();
        bUninitializeCOM = false;
    }
}
