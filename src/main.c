// SPDX-License-Identifier: GPL-3.0-only
// DualScreenAlerts | C17, x64 Windows 11
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shellscalingapi.h>
#include <dwmapi.h>
#include <wtsapi32.h>

#define COUNT(a) (sizeof(a)/sizeof((a)[0]))
#define W(r) ((r).right-(r).left)
#define H(r) ((r).bottom-(r).top)
#define TOAST_CLASS L"Windows.UI.Core.CoreWindow"
#define SWAP_FLAGS (SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_ASYNCWINDOWPOS)
static WCHAR shellPath[MAX_PATH], altShellPath[MAX_PATH];
static BOOL trusted(HWND w) {
    DWORD pid=0, len=MAX_PATH;
    WCHAR path[MAX_PATH], title[64], cls[64];
    if(!GetClassNameW(w,cls,COUNT(cls)) || lstrcmpW(cls,TOAST_CLASS)) return FALSE;
    if(!GetWindowTextW(w,title,COUNT(title)) ||
        (lstrcmpW(title,L"新通知") && lstrcmpiW(title,L"New notification"))) return FALSE;
    GetWindowThreadProcessId(w,&pid);
    HANDLE proc=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if(!proc) return FALSE;
    BOOL ok=QueryFullProcessImageNameW(proc,0,path,&len) &&
             (!lstrcmpiW(path,shellPath) || !lstrcmpiW(path,altShellPath));
    CloseHandle(proc);
    return ok;
}
static void paths(void) {
    UINT n=GetWindowsDirectoryW(shellPath,MAX_PATH);
    if(!n || n>=MAX_PATH-90) return;
    lstrcpyW(altShellPath,shellPath);
    lstrcatW(shellPath,L"\\SystemApps\\ShellExperienceHost_cw5n1h2txyewy\\ShellExperienceHost.exe");
    lstrcatW(altShellPath,L"\\System32\\ShellHost.exe");
}
static BOOL shown(HWND w, RECT *r){
    DWORD cloaked=1;
    return w && IsWindowVisible(w) && !IsIconic(w) && GetWindowRect(w,r) &&
        W(*r)>=80 && H(*r)>=24 &&
        SUCCEEDED(DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && !cloaked;
}
static HWND discover(void){
    HWND w=NULL;
    for(int i=0;i<64;i++){
        w=FindWindowExW(NULL,w,TOAST_CLASS,NULL);
        if(!w || trusted(w)) return w;
    }
    return NULL;
}
static BOOL layout(HMONITOR m, SIZE size, UINT from, RECT *out){
    MONITORINFO mi={sizeof(mi)};
    UINT x=96,y=96;
    if(!GetMonitorInfoW(m,&mi) || !from || size.cx<1 || size.cy<1) return FALSE;
    if(FAILED(GetDpiForMonitor(m,MDT_EFFECTIVE_DPI,&x,&y))) x=96;
    RECT a=mi.rcWork;
    LONG w=MulDiv(size.cx,x,from), h=MulDiv(size.cy,x,from);
    if(w>W(a)) {h=MulDiv(h,W(a),w);w=W(a);}
    if(h>H(a)) {w=MulDiv(w,H(a),h);h=H(a);}
    *out=(RECT){a.right-w,a.bottom-h,a.right,a.bottom};
    return w>0 && h>0;
}
static BOOL moveNative(HWND w,const RECT *at) {
    RECT r;
    if(!trusted(w) || !shown(w,&r)) return FALSE;
    return SetWindowPos(w,NULL,at->left,at->top,W(*at),H(*at),SWAP_FLAGS);
}

// A single live source is shared by every other display. We never forward
// keystrokes or simulate clicks. Once the pointer enters a mirror, the user's
// next physical click goes to the Windows UI itself.
enum { TRAY_MSG=WM_APP+10, OPEN_MENU, DEMO_MSG, RESCAN, POLL=1, RETRY_ICON=2 };
typedef struct {
    HWND window;
    HTHUMBNAIL image;
    HMONITOR display;
    RECT rect;
    BOOL used, dismissed;
} Mirror;

static const WCHAR trayClass[]=L"DualScreenAlerts.Owner.v2";
static const WCHAR panelClass[]=L"DualScreenAlerts.Mirror.v2";
static HWND control, source;
static HINSTANCE app;
static Mirror panels[16];
static HWINEVENTHOOK watcher;
static DWORD sourcePid, period;
static UINT taskbarCreated;
static BOOL paused, locked, visible, passive, inRefresh, cn, inMenu;
static SYSTEMTIME lastShown;
static ULONGLONG pendingUntil;
static HMONITOR pending;
static RECT targetArea;
static BOOL secondPass;
static HANDLE visibleEvent;
#define L10N(a,b) (cn ? L##a : L##b)

static void drop(Mirror *p) {
    if(p->image) DwmUnregisterThumbnail(p->image);
    if(p->window) DestroyWindow(p->window);
    *p=(Mirror){0};
}
static void resetAll(void) {
    for(UINT i=0;i<COUNT(panels);i++) if(panels[i].display) drop(&panels[i]);
    if(visible) ResetEvent(visibleEvent);
    visible=FALSE;
    pending=NULL;
}
static void pollIn(DWORD ms){
    if(ms!=period){
        if(ms) SetTimer(control,POLL,ms,NULL);
        else KillTimer(control,POLL);
        period=ms;
    }
}
static void transfer(Mirror *p) {
    RECT at;
    POINT cursor;
    if(!p || !p->image || !IsWindowVisible(p->window) || p->dismissed ||
       paused || locked || passive || inRefresh || pending || !shown(source,&at)) return;
    if(!GetCursorPos(&cursor) || WindowFromPoint(cursor)!=p->window) return;
    // Leave the transparent shadow alone. Avoid switching under a drag.
    RECT hit=p->rect;
    int margin=MulDiv(12,GetDpiForWindow(p->window),96);
    InflateRect(&hit,-margin,-margin);
    if(!PtInRect(&hit,cursor) || (GetKeyState(VK_RBUTTON)&0x8000)) return;
    HMONITOR origin=MonitorFromWindow(source,MONITOR_DEFAULTTONULL);
    if(!origin || origin==p->display) return;
    SIZE now={W(at),H(at)};
    RECT target;
    if(!layout(p->display,now,GetDpiForWindow(source),&target) ||
       !EqualRect(&target,&p->rect)) return;
    // On Windows 11 a simultaneous DPI and size change can leave XAML using
    // the old clip. Finish sizing once on the target monitor (one pixel).
    targetArea=target;
    secondPass=GetDpiForWindow(source)!=GetDpiForWindow(p->window);
    if(secondPass){target.left++;target.top++;}
    if(moveNative(source,&target)){
        pending=p->display;
        pendingUntil=GetTickCount64()+480;
        pollIn(15);
    }
}
static LRESULT CALLBACK panelProc(HWND w,UINT msg,WPARAM wp,LPARAM lp) {
    Mirror *p=(Mirror*)GetWindowLongPtrW(w,GWLP_USERDATA);
    switch(msg) {
        case WM_NCCREATE:
            SetWindowLongPtrW(w,GWLP_USERDATA,(LONG_PTR)((CREATESTRUCTW*)lp)->lpCreateParams);
            break;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_MOUSEMOVE:
            if(!(wp & (MK_LBUTTON|MK_RBUTTON|MK_MBUTTON))) transfer(p);
            return 0;
        case WM_LBUTTONDOWN:
            if(!passive){transfer(p);return 0;}
            // In view-only mode clicking hides just this copy.
            // fall through
        case WM_RBUTTONDOWN:
            if(p){p->dismissed=TRUE;ShowWindow(w,SW_HIDE);}
            return 0;
        case WM_CLOSE: return 0;
        case WM_ERASEBKGND:
            { RECT r;GetClientRect(w,&r);FillRect((HDC)wp,&r,GetStockObject(BLACK_BRUSH)); }
            return 1;
    }
    return DefWindowProcW(w,msg,wp,lp);
}

typedef struct {
    HMONITOR origin;
    SIZE size;
    UINT dpi;
    BOOL any;
} Frame;
static BOOL CALLBACK mirrorOn(HMONITOR m,HDC dc,LPRECT bounds,LPARAM data) {
    (void)dc;(void)bounds;
    Frame *frame=(Frame*)data;
    if(m==frame->origin) return TRUE;
    Mirror *p=NULL;
    for(UINT i=0;i<COUNT(panels);i++) {
        if(panels[i].display==m){p=&panels[i];break;}
        if(!panels[i].display && !p) p=&panels[i];
    }
    RECT r;
    if(!p || !layout(m,frame->size,frame->dpi,&r)) return TRUE;
    p->used=TRUE;
    if(p->dismissed) return TRUE;
    if(!p->window){
        p->display=m;
        p->window=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW|WS_EX_TOPMOST,
            panelClass,L"DualScreenAlerts",WS_POPUP,r.left,r.top,W(r),H(r),NULL,NULL,app,p);
        if(!p->window){drop(p);return TRUE;}
        MARGINS glass={-1,-1,-1,-1};
        DwmExtendFrameIntoClientArea(p->window,&glass);
        if(FAILED(DwmRegisterThumbnail(p->window,source,&p->image))){
            drop(p);return TRUE;
        }
    }
    if(!EqualRect(&p->rect,&r)){
        DWM_THUMBNAIL_PROPERTIES opts={0};
        opts.dwFlags=DWM_TNP_RECTDESTINATION|DWM_TNP_VISIBLE|DWM_TNP_OPACITY;
        opts.fVisible=TRUE;opts.opacity=255;
        opts.rcDestination=(RECT){0,0,W(r),H(r)};
        if(FAILED(DwmUpdateThumbnailProperties(p->image,&opts)) ||
           !SetWindowPos(p->window,HWND_TOPMOST,r.left,r.top,W(r),H(r),SWP_NOACTIVATE|SWP_SHOWWINDOW)){
            drop(p);return TRUE;
        }
        p->rect=r;
    }
    frame->any=TRUE;
    return TRUE;
}

// Listen only to events from the shell process hosting this banner. No DLL
// injection. The idle timer is also a fallback after Explorer restarts.
static void CALLBACK changed(HWINEVENTHOOK hook,DWORD event,HWND w,LONG obj,
                             LONG child,DWORD thread,DWORD at) {
    (void)hook;(void)child;(void)thread;(void)at;
    if(w!=source || obj!=OBJID_WINDOW || !control) return;
    if(event==EVENT_OBJECT_LOCATIONCHANGE || event==EVENT_OBJECT_SHOW ||
       event==EVENT_OBJECT_HIDE || event==EVENT_OBJECT_CLOAKED ||
       event==EVENT_OBJECT_UNCLOAKED || event==EVENT_OBJECT_DESTROY)
        PostMessageW(control,RESCAN,0,0);
}
static void detach(void) {
    if(watcher) UnhookWinEvent(watcher);
    watcher=NULL;source=NULL;sourcePid=0;resetAll();
}
static void refresh(void) {
    if(paused || locked || GetSystemMetrics(SM_CMONITORS)<2){
        if(source) detach();
        pollIn(0);return;
    }
    DWORD pid=0;
    if(source && (!GetWindowThreadProcessId(source,&pid) || pid!=sourcePid)) detach();
    if(!source){
        source=discover();
        if(!source){pollIn(950);return;}
        GetWindowThreadProcessId(source,&sourcePid);
        if(sourcePid) watcher=SetWinEventHook(EVENT_OBJECT_DESTROY,EVENT_OBJECT_UNCLOAKED,
            NULL,changed,sourcePid,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
    }
    RECT r;
    if(!shown(source,&r)){
        resetAll();
        pollIn(watcher ? 550 : 160);
        return;
    }
    if(!trusted(source)){detach();pollIn(600);return;}
    Frame f={MonitorFromWindow(source,MONITOR_DEFAULTTONULL),{W(r),H(r)},GetDpiForWindow(source),FALSE};
    if(!f.origin || f.dpi<48){resetAll();pollIn(150);return;}
    if(pending && (pending==f.origin || GetTickCount64()>=pendingUntil)){
        // An app may already have expanded or replaced the banner. Never
        // overwrite a new layout, retry indefinitely or move the pointer.
        BOOL finish=secondPass && pending==f.origin &&
            r.left==targetArea.left+1 && r.top==targetArea.top+1 &&
            r.right==targetArea.right && r.bottom==targetArea.bottom;
        pending=NULL;
        if(finish) moveNative(source,&targetArea);
    }
    // Tear down the old projection before exposing the real native controls.
    for(UINT i=0;i<COUNT(panels);i++){
        if(panels[i].display==f.origin) drop(&panels[i]);
        panels[i].used=FALSE;
    }
    EnumDisplayMonitors(NULL,NULL,mirrorOn,(LPARAM)&f);
    BOOL retained=FALSE;
    for(UINT i=0;i<COUNT(panels);i++){
        if(panels[i].display && !panels[i].used) drop(&panels[i]);
        if(panels[i].display) retained=TRUE;
    }
    if(f.any && !visible){ GetLocalTime(&lastShown);SetEvent(visibleEvent); }
    if(!f.any && visible) ResetEvent(visibleEvent);
    visible=f.any;
    if(!retained) pending=NULL;
    pollIn(pending ? 15 : 115);
}

// The only optional file outside the program is an ordinary per-user
// Startup shortcut. Inspect both the path and arguments before removing it.
static WCHAR exe[MAX_PATH], linkFile[MAX_PATH], tempDir[MAX_PATH], tempLink[MAX_PATH];
static WCHAR target[MAX_PATH], arguments[64];
static int startup(BOOL toggle) {
    if(!GetModuleFileNameW(NULL,exe,MAX_PATH) || lstrlenW(exe)>=MAX_PATH-1 ||
       FAILED(SHGetFolderPathW(NULL,CSIDL_STARTUP,NULL,SHGFP_TYPE_CURRENT,linkFile)) ||
       lstrlenW(linkFile)>MAX_PATH-24) return -1;
    lstrcatW(linkFile,L"\\双屏提醒.lnk");
    BOOL exists=GetFileAttributesW(linkFile)!=INVALID_FILE_ATTRIBUTES;
    if(!exists && !toggle) return 0;
    IShellLinkW *lnk=NULL;
    IPersistFile *file=NULL;
    HRESULT hr=CoCreateInstance(&CLSID_ShellLink,NULL,CLSCTX_INPROC_SERVER,
        &IID_IShellLinkW,(void**)&lnk);
    if(FAILED(hr)) return -1;
    int result=-1;
    if(FAILED(IShellLinkW_QueryInterface(lnk,&IID_IPersistFile,(void**)&file))) goto done;
    if(exists){
        if(FAILED(IPersistFile_Load(file,linkFile,STGM_READ)) ||
           FAILED(IShellLinkW_GetPath(lnk,target,MAX_PATH,NULL,SLGP_RAWPATH)) ||
           FAILED(IShellLinkW_GetArguments(lnk,arguments,COUNT(arguments))) ||
           lstrcmpiW(target,exe) || lstrcmpW(arguments,L"--login")) goto done;
        result=toggle ? (DeleteFileW(linkFile)?0:-1) : 1;
    }else{
        DWORD n=GetTempPathW(MAX_PATH,tempDir);
        if(!n || n>=MAX_PATH-16 || FAILED(IShellLinkW_SetPath(lnk,exe)) ||
           FAILED(IShellLinkW_SetArguments(lnk,L"--login")) ||
           !GetTempFileNameW(tempDir,L"dsa",0,tempLink)) goto done;
        if(SUCCEEDED(IPersistFile_Save(file,tempLink,TRUE)) &&
            CopyFileW(tempLink,linkFile,TRUE) &&
            GetFileAttributesW(linkFile)!=INVALID_FILE_ATTRIBUTES) result=1;
        DeleteFileW(tempLink);
    }
done:
    if(file) IPersistFile_Release(file);
    IShellLinkW_Release(lnk);
    return result;
}

static NOTIFYICONDATAW tray;
static void icon(BOOL add) {
    tray.cbSize=sizeof(tray);
    tray.hWnd=control;tray.uID=1;tray.uCallbackMessage=TRAY_MSG;
    tray.uFlags=NIF_ICON|NIF_TIP|NIF_MESSAGE;
    if(!tray.hIcon) tray.hIcon=LoadIconW(app,MAKEINTRESOURCEW(101));
    lstrcpyW(tray.szTip,paused? L10N("双屏提醒 · 已暂停","DualScreenAlerts · Paused"):
        L10N("双屏提醒 · Windows 通知同步","DualScreenAlerts · Mirroring Windows notifications"));
    if(Shell_NotifyIconW(add?NIM_ADD:NIM_MODIFY,&tray)) KillTimer(control,RETRY_ICON);
    else SetTimer(control,RETRY_ICON,3000,NULL);
}
static void demo(void){
    tray.uFlags=NIF_INFO;
    tray.dwInfoFlags=NIIF_INFO|NIIF_NOSOUND;
    lstrcpyW(tray.szInfoTitle,L10N("双屏提醒 · 本机测试","DualScreenAlerts · Local test"));
    lstrcpyW(tray.szInfo,L10N("移入副屏通知，等原通知就位后点击这里。成功后会打开确认窗口。",
        "Hover over the mirror, then click this text after the handoff. A confirmation window should open."));
    Shell_NotifyIconW(NIM_MODIFY,&tray);
}
static void menu(void){
    if(inMenu) return;
    inMenu=TRUE;
    HMENU m=CreatePopupMenu();
    WCHAR line[96];
    wsprintfW(line,L10N("双屏提醒  ·  %d 台显示器","DualScreenAlerts  ·  %d displays"),GetSystemMetrics(SM_CMONITORS));
    AppendMenuW(m,MF_STRING|MF_GRAYED,0,line);
    if(lastShown.wYear){
        wsprintfW(line,L10N("上次同步   %02d:%02d:%02d","Last mirrored   %02d:%02d:%02d"),
            lastShown.wHour,lastShown.wMinute,lastShown.wSecond);
        AppendMenuW(m,MF_STRING|MF_GRAYED,0,line);
    }
    AppendMenuW(m,MF_SEPARATOR,0,NULL);
    AppendMenuW(m,MF_STRING,1,paused?L10N("恢复同步","Resume"):L10N("暂停同步","Pause"));
    AppendMenuW(m,MF_STRING|(passive?0:MF_CHECKED),2,L10N("鼠标移入时切换原通知","Move original on hover"));
    AppendMenuW(m,MF_STRING,6,L10N("发送本机测试通知","Show a local test notification"));
    int enabled=startup(FALSE);
    AppendMenuW(m,MF_STRING|(enabled==1?MF_CHECKED:0),3,L10N("登录 Windows 时启动","Start at sign-in"));
    AppendMenuW(m,MF_STRING,4,L10N("使用说明","How to use"));
    AppendMenuW(m,MF_SEPARATOR,0,NULL);
    AppendMenuW(m,MF_STRING,5,L10N("退出双屏提醒","Exit"));
    POINT pt;GetCursorPos(&pt);
    SetForegroundWindow(control);
    int action=TrackPopupMenu(m,TPM_RETURNCMD|TPM_RIGHTBUTTON,pt.x,pt.y,0,control,NULL);
    PostMessageW(control,WM_NULL,0,0);
    DestroyMenu(m);inMenu=FALSE;
    if(action==1){paused=!paused;icon(FALSE);PostMessageW(control,RESCAN,0,0);}
    if(action==2) passive=!passive;
    if(action==3 && startup(TRUE)<0) MessageBoxW(NULL,
        L10N("未能修改启动项。请检查启动文件夹中是否已有指向其他位置的同名快捷方式。",
             "Could not change startup. Check for an existing shortcut pointing to another location."),
        L"DualScreenAlerts",MB_OK|MB_ICONWARNING);
    if(action==4) MessageBoxW(NULL,L10N(
        "鼠标移入副屏横幅后，Windows 原通知会移到鼠标下方。等它就位后再点击、输入或回复。可用按钮由发送通知的应用决定。\n\n关闭切换功能后，点击只隐藏副本。共享屏幕前可暂停同步。程序不读取或保存消息正文。\n\n取消登录启动并退出后即可删除程序。",
        "Hover over a mirror and let the Windows banner move under the pointer before clicking or typing. Available actions depend on the app.\n\nWith handoff off, a click hides the copy. Pause before screen sharing. No message content is read or saved.\n\nDisable start at sign-in and exit before deleting the executable."),
        L"DualScreenAlerts  2.0.0  ·  GPL-3.0",MB_OK|MB_ICONINFORMATION);
    if(action==5) DestroyWindow(control);
    if(action==6) demo();
}
static LRESULT CALLBACK owner(HWND w,UINT msg,WPARAM wp,LPARAM lp){
    if(taskbarCreated && msg==taskbarCreated){icon(TRUE);detach();PostMessageW(w,RESCAN,0,0);return 0;}
    switch(msg){
        case TRAY_MSG:
            if(lp==NIN_BALLOONUSERCLICK && !inMenu)
                MessageBoxW(NULL,L10N("测试成功，Windows 已将这次点击交给双屏提醒。",
                    "Success. Windows delivered the click to DualScreenAlerts."),
                    L"DualScreenAlerts",MB_OK|MB_ICONINFORMATION|MB_SETFOREGROUND);
            if(lp==WM_RBUTTONUP || lp==WM_LBUTTONUP) PostMessageW(w,OPEN_MENU,0,0);
            return 0;
        case OPEN_MENU:menu();return 0;
        case DEMO_MSG:demo();return 0;
        case WM_WTSSESSION_CHANGE:
            if(wp==WTS_SESSION_LOCK || wp==WTS_SESSION_UNLOCK) locked=wp==WTS_SESSION_LOCK;
            PostMessageW(w,RESCAN,0,0);return 0;
        case WM_DISPLAYCHANGE:case WM_SETTINGCHANGE:
            PostMessageW(w,RESCAN,0,0);return 0;
        case WM_TIMER:
            if(wp==RETRY_ICON){icon(TRUE);return 0;}
            // fall through
        case RESCAN:
            if(!inRefresh){inRefresh=TRUE;refresh();inRefresh=FALSE;}
            return 0;
        case WM_DESTROY:
            detach();WTSUnRegisterSessionNotification(w);
            Shell_NotifyIconW(NIM_DELETE,&tray);PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(w,msg,wp,lp);
}

void wWinMainCRTStartup(void){
    HANDLE singleton=CreateMutexW(NULL,FALSE,L"Local\\DualScreenAlerts.Mirror.Win11.v2");
    if(!singleton) ExitProcess(1);
    BOOL alreadyOpen=GetLastError()==ERROR_ALREADY_EXISTS;
    int argc=0;LPWSTR *argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    BOOL test=argv && argc>1 && !lstrcmpiW(argv[1],L"--test");
    if(alreadyOpen){
        HWND w=FindWindowW(trayClass,NULL);
        if(w && !(argv && argc>1 && !lstrcmpiW(argv[1],L"--login")))
            PostMessageW(w,test?DEMO_MSG:OPEN_MENU,0,0);
        ExitProcess(0);
    }
    cn=PRIMARYLANGID(GetUserDefaultUILanguage())==LANG_CHINESE;
    paths();
    app=GetModuleHandleW(NULL);
    CoInitializeEx(NULL,COINIT_APARTMENTTHREADED);
    WNDCLASSW cls={0};
    cls.hInstance=app;cls.lpszClassName=trayClass;cls.lpfnWndProc=owner;
    if(!RegisterClassW(&cls)) ExitProcess(2);
    cls.lpszClassName=panelClass;cls.lpfnWndProc=panelProc;
    cls.hCursor=LoadCursorW(NULL,IDC_ARROW);
    if(!RegisterClassW(&cls)) ExitProcess(3);
    control=CreateWindowExW(WS_EX_TOOLWINDOW,trayClass,L"DualScreenAlerts",WS_POPUP,
        0,0,0,0,NULL,NULL,app,NULL);
    if(!control) ExitProcess(4);
    taskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");
    WTSRegisterSessionNotification(control,NOTIFY_FOR_THIS_SESSION);
    visibleEvent=CreateEventW(NULL,TRUE,FALSE,L"Local\\DualScreenAlerts.Visible.Win11.v2");
    icon(TRUE);PostMessageW(control,RESCAN,0,0);
    if(test) PostMessageW(control,DEMO_MSG,0,0);
    if(argv) LocalFree(argv);
    MSG msg;
    while(GetMessageW(&msg,NULL,0,0)>0){
        TranslateMessage(&msg);DispatchMessageW(&msg);
    }
    CoUninitialize();ExitProcess(0);
}
