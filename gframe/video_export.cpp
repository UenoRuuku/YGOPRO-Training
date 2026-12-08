#include "video_export.h"
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#include <shobjidl.h>
#include <shellapi.h>
#endif
namespace ygo {
bool VideoExportOptions::Valid(std::string& error) const {
    bool size=(width==1920&&height==1080)||(width==1080&&height==1920)||(width==1280&&height==720)||(width==720&&height==1280);
    if(!size || (fps!=30 && fps!=60)) {error="Unsupported export size or frame rate";return false;}
    auto extension=output.extension().wstring();std::transform(extension.begin(),extension.end(),extension.begin(),[](wchar_t c){return c>=L'A'&&c<=L'Z'?c+(L'a'-L'A'):c;});
    if(replay.empty() || output.empty() || extension!=L".mp4") {error="Choose a replay and an .mp4 destination";return false;}
    std::error_code ec;
    if(std::filesystem::exists(output,ec) && !overwrite) {error="The destination already exists";return false;}
    return true;
}
void BgraToNv12(const uint8_t* bgra,unsigned pitch,unsigned w,unsigned h,std::vector<uint8_t>& out) {
    if(!bgra || !w || !h || w%2 || h%2 || pitch<w*4) throw std::runtime_error("Invalid BGRA frame");
    out.resize(size_t(w)*h*3/2);auto* uv=out.data()+size_t(w)*h;
    auto byte=[](int v){return (uint8_t)std::max(0,std::min(255,v));};
    for(unsigned y=0;y<h;y+=2) for(unsigned x=0;x<w;x+=2) {
        int r=0,g=0,b=0;
        for(unsigned dy=0;dy<2;++dy) for(unsigned dx=0;dx<2;++dx) {
            auto* p=bgra+size_t(y+dy)*pitch+(x+dx)*4;
            out[size_t(y+dy)*w+x+dx]=byte(((47*p[2]+157*p[1]+16*p[0]+128)>>8)+16);
            r+=p[2];g+=p[1];b+=p[0];
        }
        r=(r+2)/4;g=(g+2)/4;b=(b+2)/4;
        uv[size_t(y/2)*w+x]=byte(((-26*r-87*g+113*b+128)>>8)+128);
        uv[size_t(y/2)*w+x+1]=byte(((112*r-102*g-10*b+128)>>8)+128);
    }
}
#ifdef _WIN32
using Microsoft::WRL::ComPtr;
namespace {
void check(HRESULT hr,const char* stage) {
    if(FAILED(hr)) {char code[32];std::snprintf(code,sizeof(code)," (0x%08lX)",(unsigned long)hr);throw std::runtime_error(std::string(stage)+code);}
}
void videoType(IMFMediaType* t,const VideoExportOptions& o,REFGUID subtype) {
    check(t->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Video),"Video type");check(t->SetGUID(MF_MT_SUBTYPE,subtype),"Video format");
    check(t->SetUINT32(MF_MT_INTERLACE_MODE,MFVideoInterlace_Progressive),"Progressive video");
    check(MFSetAttributeSize(t,MF_MT_FRAME_SIZE,o.width,o.height),"Video dimensions");
    check(MFSetAttributeRatio(t,MF_MT_FRAME_RATE,o.fps,1),"Video frame rate");
    check(MFSetAttributeRatio(t,MF_MT_PIXEL_ASPECT_RATIO,1,1),"Pixel ratio");
    t->SetUINT32(MF_MT_YUV_MATRIX,MFVideoTransferMatrix_BT709);t->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE,MFNominalRange_16_235);
    t->SetUINT32(MF_MT_VIDEO_PRIMARIES,MFVideoPrimaries_BT709);t->SetUINT32(MF_MT_TRANSFER_FUNCTION,MFVideoTransFunc_709);
}
// Keep COM alive through ShellExecuteEx as well as the native picker.
struct StaApartment {
    HRESULT result=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE);
    ~StaApartment() {if(SUCCEEDED(result)) CoUninitialize();}
};
std::wstring windowsError(DWORD code) {
    wchar_t* buffer=nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER|FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,code,0,reinterpret_cast<wchar_t*>(&buffer),0,nullptr);
    std::wstring text=buffer?buffer:L"未知错误";
    if(buffer) LocalFree(buffer);
    while(!text.empty() && (text.back()==L'\r'||text.back()==L'\n')) text.pop_back();
    return text+L" ("+std::to_wstring(code)+L")";
}
bool elevatedProcess() {
    HANDLE token=nullptr;
    if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token)) return false;
    TOKEN_ELEVATION elevation{};DWORD size=0;
    bool elevated=GetTokenInformation(token,TokenElevation,&elevation,sizeof(elevation),&size) && elevation.TokenIsElevated;
    CloseHandle(token);return elevated;
}
DWORD destinationAccess(const std::filesystem::path& output) {
    // The encoder creates a sibling partial file and atomically replaces the destination.
    // Probe these permissions without modifying an existing video.
    GUID id{};HRESULT hr=CoCreateGuid(&id);
    if(FAILED(hr)) return ERROR_GEN_FAILURE;
    wchar_t token[48];StringFromGUID2(id,token,48);
    auto probe=output.parent_path()/(std::wstring(L".ygo-export-access-")+token+L".tmp");
    HANDLE file=CreateFileW(probe.c_str(),GENERIC_WRITE|DELETE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        nullptr,CREATE_NEW,FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
    if(file==INVALID_HANDLE_VALUE) return GetLastError();
    CloseHandle(file);
    DWORD attributes=GetFileAttributesW(output.c_str());
    if(attributes==INVALID_FILE_ATTRIBUTES) {
        DWORD error=GetLastError();return error==ERROR_FILE_NOT_FOUND?ERROR_SUCCESS:error;
    }
    if(attributes&FILE_ATTRIBUTE_DIRECTORY) return ERROR_DIRECTORY;
    if(attributes&FILE_ATTRIBUTE_READONLY) return ERROR_WRITE_PROTECT;
    file=CreateFileW(output.c_str(),GENERIC_WRITE|DELETE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE) return GetLastError();
    CloseHandle(file);return ERROR_SUCCESS;
}
std::wstring quote(const std::wstring& s) {
    std::wstring q=L"\"";size_t slashes=0;
    for(wchar_t c:s) {if(c==L'\\') {++slashes;continue;}if(c==L'"') q.append(slashes*2+1,L'\\');else q.append(slashes,L'\\');slashes=0;q+=c;}
    q.append(slashes*2,L'\\');return q+L"\"";
}
}
struct VideoEncoder::Impl {
    VideoExportOptions options;ComPtr<IMFSinkWriter> writer;DWORD video=0,audio=0;
    bool com=false,mf=false,committed=false;uint64_t videos=0,audios=0;
    std::filesystem::path temporary;std::vector<uint8_t> nv12;
    ~Impl() {writer.Reset();if(mf) MFShutdown();if(com) CoUninitialize();if(!committed && !temporary.empty()) {std::error_code ec;std::filesystem::remove(temporary,ec);}}
    void sample(DWORD stream,const void* bytes,DWORD length,LONGLONG time,LONGLONG duration) {
        ComPtr<IMFMediaBuffer> buffer;ComPtr<IMFSample> sample;
        check(MFCreateMemoryBuffer(length,&buffer),"Allocate encoder buffer");BYTE* target=nullptr;
        check(buffer->Lock(&target,nullptr,nullptr),"Lock encoder buffer");std::memcpy(target,bytes,length);buffer->Unlock();buffer->SetCurrentLength(length);
        check(MFCreateSample(&sample),"Create media sample");check(sample->AddBuffer(buffer.Get()),"Add media buffer");
        sample->SetSampleTime(time);sample->SetSampleDuration(duration);check(writer->WriteSample(stream,sample.Get()),"Encode media sample");
    }
};
VideoEncoder::VideoEncoder()=default;
VideoEncoder::~VideoEncoder()=default;
void VideoEncoder::Open(const VideoExportOptions& o) {
    std::string error;if(!o.Valid(error)) throw std::runtime_error(error);
    impl_=std::make_unique<Impl>();auto& p=*impl_;p.options=o;
    auto hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);if(hr!=RPC_E_CHANGED_MODE) check(hr,"Initialize COM");p.com=SUCCEEDED(hr);
    check(MFStartup(MF_VERSION),"Media Foundation is unavailable; install the Windows Media Feature Pack");p.mf=true;
    GUID id;check(CoCreateGuid(&id),"Create output identity");wchar_t token[48];StringFromGUID2(id,token,48);
    p.temporary=o.output.parent_path()/(o.output.filename().wstring()+L".partial-"+token+L".mp4");
    ComPtr<IMFAttributes> attributes;check(MFCreateAttributes(&attributes,2),"Encoder attributes");
    attributes->SetUINT32(MF_READWRITE_DISABLE_CONVERTERS,FALSE);attributes->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING,TRUE);
    check(MFCreateSinkWriterFromURL(p.temporary.c_str(),nullptr,attributes.Get(),&p.writer),"Create MP4 file");
    ComPtr<IMFMediaType> output,input;check(MFCreateMediaType(&output),"H264 media type");videoType(output.Get(),o,MFVideoFormat_H264);
    output->SetUINT32(MF_MT_AVG_BITRATE,(o.width*o.height>=1920*1080?8000000:4000000)*(o.fps==60?2:1));output->SetUINT32(MF_MT_MPEG2_PROFILE,77);
    check(p.writer->AddStream(output.Get(),&p.video),"Add H264 stream");
    check(MFCreateMediaType(&input),"NV12 media type");videoType(input.Get(),o,MFVideoFormat_NV12);
    check(p.writer->SetInputMediaType(p.video,input.Get(),nullptr),"Configure H264 encoder");
    if(o.effects || o.music) {
        output.Reset();input.Reset();check(MFCreateMediaType(&output),"AAC media type");
        output->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Audio);output->SetGUID(MF_MT_SUBTYPE,MFAudioFormat_AAC);
        output->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS,2);output->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND,48000);
        output->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE,16);output->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND,16000);
        check(p.writer->AddStream(output.Get(),&p.audio),"Add AAC stream");
        check(MFCreateMediaType(&input),"PCM media type");input->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Audio);input->SetGUID(MF_MT_SUBTYPE,MFAudioFormat_PCM);
        input->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS,2);input->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND,48000);input->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE,16);
        input->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT,4);input->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND,192000);input->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT,TRUE);
        check(p.writer->SetInputMediaType(p.audio,input.Get(),nullptr),"Configure AAC encoder");
    }
    check(p.writer->BeginWriting(),"Start H264/AAC encoding");
}
void VideoEncoder::Video(const uint8_t* bgra,unsigned pitch) {
    auto& p=*impl_;BgraToNv12(bgra,pitch,p.options.width,p.options.height,p.nv12);
    auto at=p.videos*10000000/p.options.fps,next=(p.videos+1)*10000000/p.options.fps;
    p.sample(p.video,p.nv12.data(),(DWORD)p.nv12.size(),at,next-at);++p.videos;
}
void VideoEncoder::Audio(const int16_t* stereo,unsigned frames) {
    auto& p=*impl_;if(!p.options.effects && !p.options.music) return;
    auto at=p.audios*10000000/48000,next=(p.audios+frames)*10000000/48000;p.sample(p.audio,stereo,frames*4,at,next-at);p.audios+=frames;
}
void VideoEncoder::Commit() {
    auto& p=*impl_;if(!p.videos) throw std::runtime_error("The replay produced no video frames");
    check(p.writer->Finalize(),"Finalize MP4 file");p.writer.Reset();
    DWORD flags=MOVEFILE_WRITE_THROUGH|(p.options.overwrite?MOVEFILE_REPLACE_EXISTING:0);
    if(!MoveFileExW(p.temporary.c_str(),p.options.output.c_str(),flags)) throw std::runtime_error("Could not save the completed video; check destination permissions");p.committed=true;
}
uint64_t VideoEncoder::VideoFrames() const {return impl_?impl_->videos:0;}
uint64_t VideoEncoder::AudioFrames() const {return impl_?impl_->audios:0;}
struct VideoExportLauncher::Impl {
    std::thread worker;
    std::atomic<bool> cancelled{false},done{false};
    bool launched=false;
    std::wstring error;
    IFileSaveDialog* dialog=nullptr; // Accessed exclusively by the STA thread.
    static LRESULT CALLBACK WindowProc(HWND window,UINT message,WPARAM w,LPARAM l) {
        auto* self=reinterpret_cast<Impl*>(GetWindowLongPtrW(window,GWLP_USERDATA));
        if(message==WM_NCCREATE) {
            self=static_cast<Impl*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        if(message==WM_TIMER && self && self->cancelled && self->dialog)
            self->dialog->Close(HRESULT_FROM_WIN32(ERROR_CANCELLED));
        return DefWindowProcW(window,message,w,l);
    }
    void Run(VideoExportOptions options,HWND owner) {
        // COM initialization, shell objects and the modal loop must share this STA.
        StaApartment apartment;HRESULT initialized=apartment.result;
        HRESULT result=initialized;
        HWND timer=nullptr;
        ComPtr<IFileSaveDialog> picker;
        if(SUCCEEDED(initialized) && !cancelled) {
            WNDCLASSW cls{};cls.lpfnWndProc=WindowProc;cls.hInstance=GetModuleHandleW(nullptr);
            cls.lpszClassName=L"YgoVideoExportPickerCancellation";
            RegisterClassW(&cls);
            timer=CreateWindowExW(0,cls.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,cls.hInstance,this);
            if(!timer || !SetTimer(timer,1,100,nullptr)) result=HRESULT_FROM_WIN32(GetLastError());
            else result=CoCreateInstance(CLSID_FileSaveDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&picker));
            if(SUCCEEDED(result)) {
                dialog=picker.Get();
                COMDLG_FILTERSPEC filter[]={{L"MP4 视频 (*.mp4)",L"*.mp4"}};
                picker->SetFileTypes(1,filter);picker->SetDefaultExtension(L"mp4");
                picker->SetFileName((options.replay.stem().wstring()+L".mp4").c_str());
                picker->SetTitle(L"导出录像视频");
                DWORD flags=0;picker->GetOptions(&flags);
                picker->SetOptions(flags|FOS_OVERWRITEPROMPT|FOS_FORCEFILESYSTEM|FOS_NOCHANGEDIR|FOS_DONTADDTORECENT|FOS_NOTESTFILECREATE);
                // Start in a known local folder instead of enumerating Quick Access/network history.
                ComPtr<IShellItem> folder;
                auto directory=options.replay.parent_path().parent_path();
                if(SUCCEEDED(SHCreateItemFromParsingName(directory.c_str(),nullptr,IID_PPV_ARGS(&folder))))
                    picker->SetFolder(folder.Get());
                result=cancelled?HRESULT_FROM_WIN32(ERROR_CANCELLED):picker->Show(owner);
                if(SUCCEEDED(result) && !cancelled) {
                    ComPtr<IShellItem> item;result=picker->GetResult(&item);
                    PWSTR name=nullptr;
                    if(SUCCEEDED(result)) result=item->GetDisplayName(SIGDN_FILESYSPATH,&name);
                    if(SUCCEEDED(result)) options.output=name;
                    CoTaskMemFree(name);
                }
            }
        }
        dialog=nullptr;picker.Reset();
        if(timer) DestroyWindow(timer);
        if(cancelled || result==HRESULT_FROM_WIN32(ERROR_CANCELLED)) return;
        if(FAILED(result)) {
            wchar_t code[32];swprintf_s(code,L" (0x%08lX)",static_cast<unsigned long>(result));
            error=L"无法打开视频保存窗口。"+std::wstring(code);return;
        }
        wchar_t exe[32768];GetModuleFileNameW(nullptr,exe,32768);
        DWORD access=destinationAccess(options.output);
        bool needsElevation=access==ERROR_ACCESS_DENIED || access==ERROR_PRIVILEGE_NOT_HELD;
        if(access!=ERROR_SUCCESS && (!needsElevation || elevatedProcess())) {
            error=L"无法保存到所选位置："+windowsError(access)+L"\n请选择其他目录或解除文件占用。";return;
        }
        std::wstring parameters=L"--export-replay "+quote(options.replay.wstring())+L" --export-output "+quote(options.output.wstring())+
            L" --export-size "+std::to_wstring(options.width)+L"x"+std::to_wstring(options.height)+L" --export-fps "+std::to_wstring(options.fps)+L" --export-interactive --export-overwrite";
        if(!options.effects) parameters+=L" --export-no-effects";
        if(!options.music) parameters+=L" --export-no-music";
        if(cancelled) return;
        auto directory=std::filesystem::path(exe).parent_path();
        if(!needsElevation) {
            std::wstring args=quote(exe)+L" "+parameters;
            STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
            if(CreateProcessW(exe,args.data(),nullptr,nullptr,FALSE,0,nullptr,directory.c_str(),&si,&pi)) {
                CloseHandle(pi.hThread);CloseHandle(pi.hProcess);launched=true;return;
            }
            DWORD failure=GetLastError();
            if(failure!=ERROR_ELEVATION_REQUIRED) {error=L"无法启动视频导出进程："+windowsError(failure);return;}
        }
        // Request consent through Windows UAC only for the isolated export worker.
        SHELLEXECUTEINFOW launch{};launch.cbSize=sizeof(launch);
        launch.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC|SEE_MASK_FLAG_NO_UI;
        launch.hwnd=owner;launch.lpVerb=L"runas";launch.lpFile=exe;
        launch.lpParameters=parameters.c_str();launch.lpDirectory=directory.c_str();launch.nShow=SW_SHOWNORMAL;
        if(!ShellExecuteExW(&launch)) {
            DWORD failure=GetLastError();
            error=failure==ERROR_CANCELLED?L"已取消管理员授权，未开始导出。":L"无法请求管理员授权："+windowsError(failure);
            return;
        }
        if(launch.hProcess) CloseHandle(launch.hProcess);
        launched=true;
    }
};
VideoExportLauncher::VideoExportLauncher()=default;
VideoExportLauncher::~VideoExportLauncher() {Shutdown();}
bool VideoExportLauncher::Start(const VideoExportOptions& input,void* owner,std::wstring& error) {
    error.clear();
    if(impl_) return false;
    try {
        // Resolve paths before the shell can change any process-wide current directory.
        auto options=input;options.replay=std::filesystem::absolute(options.replay);
        impl_=std::make_unique<Impl>();auto* state=impl_.get();
        state->worker=std::thread([state,options,owner] {
            try {state->Run(options,static_cast<HWND>(owner));}
            catch(...) {state->error=L"无法选择视频保存位置或启动导出。";}
            state->done.store(true,std::memory_order_release);
        });
        return true;
    } catch(...) {impl_.reset();error=L"无法创建视频保存窗口线程。";return false;}
}
bool VideoExportLauncher::Poll(bool& launched,std::wstring& error) {
    if(!impl_ || !impl_->done.load(std::memory_order_acquire)) return false;
    impl_->worker.join();launched=impl_->launched;error=std::move(impl_->error);impl_.reset();return true;
}
void VideoExportLauncher::Cancel() {if(impl_) impl_->cancelled=true;}
void VideoExportLauncher::Shutdown() {
    if(!impl_) return;
    Cancel();
    // An owned native dialog can synchronously message its owner while closing.
    // Keep dispatching those messages until the STA finishes, including during exit.
    HANDLE thread=impl_->worker.native_handle();
    while(MsgWaitForMultipleObjects(1,&thread,FALSE,INFINITE,QS_ALLINPUT)==WAIT_OBJECT_0+1) {
        MSG message;
        while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)) {
            if(message.message!=WM_QUIT) {TranslateMessage(&message);DispatchMessageW(&message);}
        }
    }
    impl_->worker.join();impl_.reset();
}
#else
struct VideoEncoder::Impl {};
VideoEncoder::VideoEncoder()=default;VideoEncoder::~VideoEncoder()=default;
void VideoEncoder::Open(const VideoExportOptions&) {throw std::runtime_error("Video export currently requires Windows");}
void VideoEncoder::Video(const uint8_t*,unsigned) {}void VideoEncoder::Audio(const int16_t*,unsigned) {}void VideoEncoder::Commit() {}
uint64_t VideoEncoder::VideoFrames() const {return 0;}uint64_t VideoEncoder::AudioFrames() const {return 0;}
struct VideoExportLauncher::Impl {};
VideoExportLauncher::VideoExportLauncher()=default;VideoExportLauncher::~VideoExportLauncher()=default;
bool VideoExportLauncher::Start(const VideoExportOptions&,void*,std::wstring& error) {error=L"Video export currently requires Windows";return false;}
bool VideoExportLauncher::Poll(bool&,std::wstring&) {return false;}
void VideoExportLauncher::Cancel() {}void VideoExportLauncher::Shutdown() {}
#endif
}
