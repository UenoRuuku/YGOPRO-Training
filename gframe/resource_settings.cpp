#include "resource_manager.h"
#ifdef _WIN32
#include <windows.h>
#include <shobjidl.h>
#include <thread>
#include <memory>
namespace ygo {
namespace {
constexpr int PathEdit=1001, Browse=1002, Suggest=1003, Check=1004, SavePath=1005, Status=1006;
constexpr UINT Finished=WM_APP+1;
struct Panel {
    HWND window=nullptr;
    bool first=false, accepted=false, busy=false;
    std::thread worker;
    HFONT font=nullptr;
};
std::wstring wide(const std::string& text) {
    int n=MultiByteToWideChar(CP_UTF8,0,text.data(),(int)text.size(),nullptr,0);
    std::wstring out(n,L'\0');
    MultiByteToWideChar(CP_UTF8,0,text.data(),(int)text.size(),out.data(),n);
    return out;
}
std::filesystem::path selected(HWND window) {
    wchar_t path[32768]{}; GetDlgItemTextW(window,PathEdit,path,32768);
    return path;
}
void status(HWND window,const std::wstring& text) { SetDlgItemTextW(window,Status,text.c_str()); }
void busy(Panel& panel,bool value) {
    panel.busy=value;
    for(int id : {PathEdit,Browse,Suggest,Check,SavePath,IDCANCEL}) EnableWindow(GetDlgItem(panel.window,id),!value);
}
HWND control(Panel& p,const wchar_t* kind,const wchar_t* text,DWORD style,int x,int y,int w,int h,int id) {
    auto child=CreateWindowExW(kind==std::wstring(L"EDIT")?WS_EX_CLIENTEDGE:0,kind,text,WS_CHILD|WS_VISIBLE|style,x,y,w,h,p.window,(HMENU)(INT_PTR)id,GetModuleHandleW(nullptr),nullptr);
    SendMessageW(child,WM_SETFONT,(WPARAM)p.font,TRUE); return child;
}
void choose(HWND window) {
    IFileOpenDialog* dialog=nullptr;
    auto result=CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog));
    if(FAILED(result)) { status(window,L"\u65e0\u6cd5\u6253\u5f00\u7cfb\u7edf\u76ee\u5f55\u9009\u62e9\u5668\uff0c\u8bf7\u76f4\u63a5\u8f93\u5165\u8def\u5f84\u3002"); return; }
    DWORD options=0; dialog->GetOptions(&options);
    dialog->SetOptions(options|FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|FOS_NOCHANGEDIR);
    dialog->SetTitle(L"\u9009\u62e9\u539f\u7248 YGOPRO \u76ee\u5f55\uff08\u5305\u542b cards.cdb \u548c script\uff09");
    auto path=selected(window); IShellItem* folder=nullptr;
    if(!path.empty() && SUCCEEDED(SHCreateItemFromParsingName(path.c_str(),nullptr,IID_PPV_ARGS(&folder)))) {
        dialog->SetFolder(folder); folder->Release();
    }
    if(SUCCEEDED(dialog->Show(window))) {
        IShellItem* item=nullptr;
        if(SUCCEEDED(dialog->GetResult(&item))) {
            PWSTR name=nullptr;
            if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&name))) { SetDlgItemTextW(window,PathEdit,name); CoTaskMemFree(name); }
            item->Release();
        }
    }
    dialog->Release();
}
LRESULT CALLBACK windowProc(HWND window,UINT msg,WPARAM wp,LPARAM lp) {
    auto panel=(Panel*)GetWindowLongPtrW(window,GWLP_USERDATA);
    if(msg==WM_NCCREATE) { panel=(Panel*)((CREATESTRUCTW*)lp)->lpCreateParams; panel->window=window; SetWindowLongPtrW(window,GWLP_USERDATA,(LONG_PTR)panel); }
    if(!panel) return DefWindowProcW(window,msg,wp,lp);
    switch(msg) {
    case WM_CREATE: {
        panel->font=CreateFontW(-16,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Microsoft YaHei UI");
        control(*panel,L"STATIC",L"\u8bf7\u9009\u62e9\u672c\u673a\u539f\u7248 YGOPRO \u7684\u5b89\u88c5\u76ee\u5f55",0,20,18,640,28,0);
        control(*panel,L"EDIT",L"",WS_TABSTOP|ES_AUTOHSCROLL,20,54,510,30,PathEdit);
        control(*panel,L"BUTTON",L"\u9009\u62e9\u76ee\u5f55...",WS_TABSTOP,540,54,130,30,Browse);
        control(*panel,L"BUTTON",L"\u68c0\u6d4b MyCard",WS_TABSTOP,20,98,160,32,Suggest);
        control(*panel,L"BUTTON",L"\u68c0\u67e5\u8d44\u6e90",WS_TABSTOP,194,98,180,32,Check);
        control(*panel,L"EDIT",L"",ES_MULTILINE|ES_READONLY|WS_VSCROLL,20,146,650,170,Status);
        control(*panel,L"STATIC",L"\u4ec5\u4fdd\u5b58\u539f\u7248\u76ee\u5f55\uff0c\u6240\u6709\u8d44\u6e90\u76f4\u63a5\u8bfb\u53d6\uff0c\u4e0d\u590d\u5236\u5361\u5e93\u6216\u811a\u672c\u3002\n\u539f\u7248\u76ee\u5f55\u53ea\u8bfb\u3002\u66f4\u6362\u8def\u5f84\u6216\u539f\u7248\u66f4\u65b0\u540e\uff0c\u91cd\u542f\u5ba2\u6237\u7aef\u751f\u6548\u3002",0,20,330,650,54,0);
        control(*panel,L"BUTTON",L"\u4fdd\u5b58\u8def\u5f84",WS_TABSTOP|BS_DEFPUSHBUTTON,300,394,220,36,SavePath);
        control(*panel,L"BUTTON",panel->first?L"\u53d6\u6d88\u5e76\u9000\u51fa":L"\u5173\u95ed",WS_TABSTOP,540,394,130,36,IDCANCEL);
        auto suggestion=resources.Source().empty()?resources.SuggestSource():resources.Source(); SetDlgItemTextW(window,PathEdit,suggestion.c_str());
        std::string message;
        if(resources.Active()) status(window,L"\u5df2\u5173\u8054\u539f\u7248\u76ee\u5f55\uff0c\u8d44\u6e90\u76f4\u63a5\u8bfb\u53d6\u3002\u65e0\u9700\u5bfc\u5165\u6216\u540c\u6b65\u3002");
        else status(window,L"\u9009\u62e9\u539f\u7248\u76ee\u5f55\u540e\uff0c\u70b9\u51fb\u201c\u4fdd\u5b58\u8def\u5f84\u201d\u5373\u53ef\u3002\n\u9700\u8981 cards.cdb\u3001strings.conf \u548c script \u76ee\u5f55\u3002");
        return 0;
    }
    case WM_COMMAND: {
        if(panel->busy) return 0;
        switch(LOWORD(wp)) {
        case Browse: choose(window); break;
        case Suggest: {
            // A suggestion is never silently accepted or imported.
            auto candidate=resources.SuggestSource();
            if(candidate.empty()) status(window,L"\u672a\u627e\u5230\u9ed8\u8ba4 MyCard \u76ee\u5f55\uff0c\u8bf7\u624b\u52a8\u9009\u62e9\u3002");
            else SetDlgItemTextW(window,PathEdit,candidate.c_str());
            break;
        }
        case Check:
        case SavePath: {
            bool saving=LOWORD(wp)==SavePath;
            auto source=selected(window);
            if(source.empty()) { status(window,L"\u8bf7\u5148\u9009\u62e9\u76ee\u5f55\u3002"); break; }
            busy(*panel,true);
            status(window,saving?L"\u6b63\u5728\u68c0\u67e5\u5e76\u4fdd\u5b58\u8def\u5f84...":L"\u6b63\u5728\u68c0\u67e5\u8d44\u6e90\u8def\u5f84...");
            if(panel->worker.joinable()) panel->worker.join();
            panel->worker=std::thread([window,source,saving]() {
                std::string message;
                bool ok=saving?resources.SaveSource(source,message):resources.CheckSource(source,message);
                PostMessageW(window,Finished,(WPARAM)(ok && saving),(LPARAM)new std::string(message));
            });
            break;
        }
        case IDCANCEL: DestroyWindow(window); break;
        }
        return 0;
    }
    case Finished: {
        if(panel->worker.joinable()) panel->worker.join();
        std::unique_ptr<std::string> message((std::string*)lp);
        busy(*panel,false); status(window,wide(*message));
        if(wp) {
            panel->accepted=true;
            if(panel->first) DestroyWindow(window);
            else MessageBoxW(window,L"\u8d44\u6e90\u914d\u7f6e\u5df2\u4fdd\u5b58\u3002\u8bf7\u5173\u95ed\u5e76\u91cd\u65b0\u542f\u52a8\u5ba2\u6237\u7aef\u4f7f\u5176\u751f\u6548\u3002",L"YGO-PRO-Training",MB_OK|MB_ICONINFORMATION);
        }
        return 0;
    }
    case WM_CLOSE: if(!panel->busy) DestroyWindow(window); return 0;
    case WM_DESTROY: return 0;
    }
    return DefWindowProcW(window,msg,wp,lp);
}
}
bool ShowResourceSettings(bool firstLaunch) {
    HRESULT co=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    Panel panel; panel.first=firstLaunch;
    WNDCLASSW cls{}; cls.lpfnWndProc=windowProc; cls.hInstance=GetModuleHandleW(nullptr);
    cls.lpszClassName=L"YGOTrainingResourceSettings"; cls.hCursor=LoadCursor(nullptr,IDC_ARROW);
    cls.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1); cls.hIcon=LoadIconW(cls.hInstance,MAKEINTRESOURCEW(1));
    RegisterClassW(&cls);
    HWND owner=GetActiveWindow();
    RECT bounds{0,0,690,450}; AdjustWindowRectEx(&bounds,WS_CAPTION|WS_SYSMENU,FALSE,WS_EX_DLGMODALFRAME);
    int w=bounds.right-bounds.left,h=bounds.bottom-bounds.top;
    HWND window=CreateWindowExW(WS_EX_DLGMODALFRAME,cls.lpszClassName,L"YGO-PRO-Training - \u8d44\u6e90\u8bbe\u7f6e",WS_CAPTION|WS_SYSMENU,(GetSystemMetrics(SM_CXSCREEN)-w)/2,(GetSystemMetrics(SM_CYSCREEN)-h)/2,w,h,owner,nullptr,cls.hInstance,&panel);
    if(window) {
        if(owner) EnableWindow(owner,FALSE);
        ShowWindow(window,SW_SHOW); UpdateWindow(window);
        MSG msg{};
        while(IsWindow(window)) {
            int result=GetMessageW(&msg,nullptr,0,0);
            if(result<=0) { if(result==0) PostQuitMessage((int)msg.wParam); break; }
            if(!IsDialogMessageW(window,&msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        }
        if(panel.worker.joinable()) panel.worker.join();
        if(IsWindow(window)) DestroyWindow(window);
        if(owner) { EnableWindow(owner,TRUE); SetForegroundWindow(owner); }
    }
    if(panel.font) DeleteObject(panel.font);
    if(SUCCEEDED(co)) CoUninitialize();
    return panel.accepted;
}
}
#else
namespace ygo { bool ShowResourceSettings(bool) { return false; } }
#endif
