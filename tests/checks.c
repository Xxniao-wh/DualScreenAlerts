// SPDX-License-Identifier: GPL-3.0-only
// Windows-only smoke tests. Redirect the startup folder to a new scratch
// directory before including the application. No real startup item is changed.
#define wWinMainCRTStartup appEntry
#define CSIDL_TEST 1
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
static WCHAR sandbox[MAX_PATH];
static HRESULT privateFolder(HWND a, int b, HANDLE c, DWORD d, LPWSTR dest) {
    (void)a;(void)b;(void)c;(void)d;
    if(!sandbox[0]) return E_FAIL;
    lstrcpyW(dest,sandbox);return S_OK;
}
#ifdef SHGetFolderPathW
#undef SHGetFolderPathW
#endif
#define SHGetFolderPathW privateFolder
#undef INITGUID
#include "../src/main.c"
#undef wWinMainCRTStartup

static BOOL CALLBACK checkScreen(HMONITOR m, HDC dc, LPRECT monitor, LPARAM unused){
    (void)dc;(void)monitor;(void)unused;
    MONITORINFO mi={sizeof(mi)};
    RECT r;
    if(!GetMonitorInfoW(m,&mi)) ExitProcess(10);
    if(!layout(m,(SIZE){693,266},168,&r) || r.right!=mi.rcWork.right ||
        r.bottom!=mi.rcWork.bottom || r.left<mi.rcWork.left || r.top<mi.rcWork.top) ExitProcess(11);
    if(layout(m,(SIZE){0,0},168,&r) || layout(m,(SIZE){72,90},0,&r)) ExitProcess(12);
    if(!layout(m,(SIZE){30000,20000},96,&r) || W(r)>W(mi.rcWork) || H(r)>H(mi.rcWork)) ExitProcess(13);
    return TRUE;
}

void wWinMainCRTStartup(void) {
    paths();
    if(trusted(GetDesktopWindow())) ExitProcess(14);
    if(!EnumDisplayMonitors(NULL,NULL,checkScreen,0)) ExitProcess(15);
    if(FAILED(CoInitializeEx(NULL,COINIT_APARTMENTTHREADED))) ExitProcess(16);
    if(!GetTempPathW(MAX_PATH,tempDir) || !GetTempFileNameW(tempDir,L"dqa",0,sandbox) ||
        !DeleteFileW(sandbox) || !CreateDirectoryW(sandbox,NULL)) ExitProcess(17);
    if(startup(FALSE)!=0) ExitProcess(18);
    if(startup(TRUE)!=1 || startup(FALSE)!=1) ExitProcess(19);
    if(startup(TRUE)!=0 || startup(FALSE)!=0) ExitProcess(20);
    HANDLE f=CreateFileW(linkFile,GENERIC_WRITE,0,NULL,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,NULL);
    if(f==INVALID_HANDLE_VALUE) ExitProcess(21);
    CloseHandle(f);
    if(startup(TRUE)!=-1 || GetFileAttributesW(linkFile)==INVALID_FILE_ATTRIBUTES) ExitProcess(22);
    if(!DeleteFileW(linkFile) || !RemoveDirectoryW(sandbox)) ExitProcess(23);
    CoUninitialize();ExitProcess(0);
}
