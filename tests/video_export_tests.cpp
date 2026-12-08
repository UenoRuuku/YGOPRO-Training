#include "../gframe/video_export.h"
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#include <fstream>
#include <iostream>
#include <thread>
#include <stdexcept>
#include <cmath>
using namespace ygo;using Microsoft::WRL::ComPtr;
void check(bool ok,const char* text) {if(!ok) throw std::runtime_error(text);}
void hr(HRESULT result,const char* text) {if(FAILED(result)) {std::cerr<<std::hex<<result<<std::dec<<' ';throw std::runtime_error(text);}}

int inspectMovie(const std::filesystem::path& file) {
    hr(CoInitializeEx(nullptr,COINIT_MULTITHREADED),"Initialize inspection");hr(MFStartup(MF_VERSION),"MF inspection");
    UINT32 width=0,height=0,rate=0,den=0;uint64_t frames=0,audioFrames=0;double energy=0;LONGLONG videoEnd=0,videoStart=0;
    bool audioPresent=false;double lumaVariance=0;
    {
        ComPtr<IMFSourceReader> reader;hr(MFCreateSourceReaderFromURL(file.c_str(),nullptr,&reader),"Open MP4 for inspection");
        reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS,FALSE);reader->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM,TRUE);
        ComPtr<IMFMediaType> native;hr(reader->GetNativeMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,0,&native),"Video metadata");
        GUID subtype{};native->GetGUID(MF_MT_SUBTYPE,&subtype);check(subtype==MFVideoFormat_H264,"Inspection expects H264");
        MFGetAttributeSize(native.Get(),MF_MT_FRAME_SIZE,&width,&height);MFGetAttributeRatio(native.Get(),MF_MT_FRAME_RATE,&rate,&den);
        ComPtr<IMFMediaType> decoded;MFCreateMediaType(&decoded);decoded->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Video);decoded->SetGUID(MF_MT_SUBTYPE,MFVideoFormat_NV12);
        hr(reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,nullptr,decoded.Get()),"Video decoder");
        for(;;) {
            ComPtr<IMFSample> sample;DWORD flags=0;LONGLONG at=0;
            hr(reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM,0,nullptr,&flags,&at,&sample),"Decode video");
            if(sample) {
                if(!frames) videoStart=at;++frames;LONGLONG duration=0;sample->GetSampleDuration(&duration);videoEnd=at+duration;
                if(frames==1) {
                    ComPtr<IMFMediaBuffer> buffer;hr(sample->ConvertToContiguousBuffer(&buffer),"Decoded video buffer");BYTE* p=nullptr;DWORD length=0;buffer->Lock(&p,nullptr,&length);
                    double sum=0,squares=0;size_t count=std::min(size_t(width)*height,size_t(length));
                    for(size_t i=0;i<count;++i) {sum+=p[i];squares+=p[i]*p[i];}
                    if(count) lumaVariance=squares/count-(sum/count)*(sum/count);buffer->Unlock();
                }
            }
            if(flags&MF_SOURCE_READERF_ENDOFSTREAM) break;
        }
    }
    {
        ComPtr<IMFSourceReader> reader;hr(MFCreateSourceReaderFromURL(file.c_str(),nullptr,&reader),"Open audio inspection");
        ComPtr<IMFMediaType> native;audioPresent=SUCCEEDED(reader->GetNativeMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM,0,&native));
        if(audioPresent) {
            GUID subtype{};native->GetGUID(MF_MT_SUBTYPE,&subtype);check(subtype==MFAudioFormat_AAC,"Inspection expects AAC");
            reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS,FALSE);reader->SetStreamSelection(MF_SOURCE_READER_FIRST_AUDIO_STREAM,TRUE);
            ComPtr<IMFMediaType> decoded;MFCreateMediaType(&decoded);decoded->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Audio);decoded->SetGUID(MF_MT_SUBTYPE,MFAudioFormat_PCM);
            decoded->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE,16);decoded->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS,2);decoded->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND,48000);
            hr(reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM,nullptr,decoded.Get()),"Audio decoder");
            for(;;) {
                ComPtr<IMFSample> sample;DWORD flags=0;
                hr(reader->ReadSample(MF_SOURCE_READER_FIRST_AUDIO_STREAM,0,nullptr,&flags,nullptr,&sample),"Decode audio");
                if(sample) {
                    ComPtr<IMFMediaBuffer> buffer;sample->ConvertToContiguousBuffer(&buffer);BYTE* p=nullptr;DWORD length=0;buffer->Lock(&p,nullptr,&length);
                    const auto* pcm=reinterpret_cast<const int16_t*>(p);for(DWORD i=0;i<length/2;++i) energy+=double(pcm[i])*pcm[i];
                    audioFrames+=length/4;buffer->Unlock();
                }
                if(flags&MF_SOURCE_READERF_ENDOFSTREAM) break;
            }
        }
    }
    MFShutdown();CoUninitialize();
    std::cout<<"{\"width\":"<<width<<",\"height\":"<<height<<",\"fps\":"<<double(rate)/den
        <<",\"video_frames\":"<<frames<<",\"video_start\":"<<videoStart/10000000.0<<",\"duration\":"<<(videoEnd-videoStart)/10000000.0<<",\"luma_variance\":"<<lumaVariance
        <<",\"audio\":"<<(audioPresent?"true":"false")<<",\"audio_frames\":"<<audioFrames
        <<",\"audio_rms\":"<<(audioFrames?std::sqrt(energy/(audioFrames*2)):0)<<"}\n";return 0;
}

int main(int argc,char** argv) {
    try {
        if(argc==3 && std::string(argv[1])=="--inspect") return inspectMovie(std::filesystem::u8path(argv[2]));
        auto dir=argc>1?std::filesystem::u8path(argv[1]):std::filesystem::path("build-tools/video-export-tests");std::filesystem::create_directories(dir);
        ReplayExportClock clock;std::atomic<bool> woke{false};std::thread worker([&]{check(clock.WaitFrames(3),"Clock cancelled unexpectedly");woke=true;clock.Finish();});
        while(!clock.Ready()) std::this_thread::yield();clock.Tick();clock.Tick();check(!woke,"Worker cannot advance early");clock.Tick();worker.join();check(woke&&clock.Finished(),"Clock handshake completes");
        ReplayExportClock cancelled;std::thread waiter([&]{check(!cancelled.WaitFrames(9),"Cancellation wakes the worker");});while(!cancelled.Ready()) std::this_thread::yield();cancelled.Cancel();waiter.join();
        std::cout<<"PASS deterministic clock and cancellation\n";
        std::vector<uint8_t> white(4*4*4,255),nv12;BgraToNv12(white.data(),16,4,4,nv12);
        check(nv12[0]==235&&nv12[16]==128&&nv12[17]==128,"NV12 white and chroma levels");
        for(size_t i=0;i<white.size();++i) white[i]=0;BgraToNv12(white.data(),16,4,4,nv12);check(nv12[0]==16,"NV12 black level");
        CoInitializeEx(nullptr,COINIT_MULTITHREADED);hr(MFStartup(MF_VERSION),"MF startup");
        for(int variant=0;variant<4;++variant) {
            VideoExportOptions o;o.replay=L"test.yrp";o.output=dir/("encoded-"+std::to_string(variant)+".mp4");o.width=variant%2?720:1280;o.height=variant%2?1280:720;o.fps=variant<2?30:60;o.music=false;o.overwrite=true;
            std::vector<uint8_t> pixels(size_t(o.width)*o.height*4,255);
            for(unsigned y=0;y<o.height;++y) for(unsigned x=0;x<o.width;++x) {auto i=(size_t(y)*o.width+x)*4;pixels[i]=y<o.height/2?0:255;pixels[i+1]=0;pixels[i+2]=y<o.height/2?255:0;}
            {VideoEncoder encoder;encoder.Open(o);for(unsigned tick=0;tick<60;++tick) {
                if(tick%(60/o.fps)==0) encoder.Video(pixels.data(),o.width*4);
                std::vector<int16_t> pcm(1600);for(unsigned i=0;i<800;++i) pcm[i*2]=pcm[i*2+1]=(int16_t)(std::sin((tick*800+i)*6.28318530718*440/48000)*8000);
                encoder.Audio(pcm.data(),800);
            }check(encoder.VideoFrames()==o.fps&&encoder.AudioFrames()==48000,"Output clocks agree at one second");encoder.Commit();}
            ComPtr<IMFSourceReader> reader;hr(MFCreateSourceReaderFromURL(o.output.c_str(),nullptr,&reader),"Read encoded MP4");
            ComPtr<IMFMediaType> native;hr(reader->GetNativeMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,0,&native),"Read H264 format");GUID subtype;native->GetGUID(MF_MT_SUBTYPE,&subtype);check(subtype==MFVideoFormat_H264,"Real H264 video");
            UINT32 w=0,h=0,n=0,d=0;MFGetAttributeSize(native.Get(),MF_MT_FRAME_SIZE,&w,&h);MFGetAttributeRatio(native.Get(),MF_MT_FRAME_RATE,&n,&d);check(w==o.width&&h==o.height&&n==o.fps*d,"MP4 dimensions and frame rate");
            ComPtr<IMFMediaType> audio;hr(reader->GetNativeMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM,0,&audio),"Read AAC format");audio->GetGUID(MF_MT_SUBTYPE,&subtype);check(subtype==MFAudioFormat_AAC,"Real AAC audio");
            ComPtr<IMFMediaType> decoded;MFCreateMediaType(&decoded);decoded->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Video);decoded->SetGUID(MF_MT_SUBTYPE,MFVideoFormat_NV12);
            hr(reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,nullptr,decoded.Get()),"Decode H264 to NV12");
            ComPtr<IMFSample> sample;DWORD flags=0;LONGLONG at=0;
            while(!sample) {hr(reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM,0,nullptr,&flags,&at,&sample),"Decode first video frame");check(!(flags&MF_SOURCE_READERF_ENDOFSTREAM),"Video has a frame");}
            ComPtr<IMFMediaBuffer> buffer;sample->ConvertToContiguousBuffer(&buffer);BYTE* bytes=nullptr;DWORD length=0;buffer->Lock(&bytes,nullptr,&length);
            // These test widths are multiples of 16, so NV12 stride is the visible width.
            check(std::abs((int)bytes[40*o.width+40]-63)<12,"Red stays at the top; video is not flipped");
            check(std::abs((int)bytes[(o.height-40)*o.width+40]-32)<12,"Blue stays at the bottom");buffer->Unlock();
            check(std::filesystem::file_size(o.output)>1024,"MP4 finalized");std::cout<<"PASS H264/AAC "<<o.width<<'x'<<o.height<<" @ "<<o.fps<<", color, orientation and clocks\n";
        }
        VideoExportOptions o;o.replay=L"test.yrp";o.output=dir/"preserved.mp4";
        {std::ofstream old(o.output);old<<"preserved";}
        bool rejected=false;try {VideoEncoder e;e.Open(o);}catch(...) {rejected=true;}check(rejected,"Existing output requires explicit overwrite");
        o.overwrite=true;{VideoEncoder e;e.Open(o);} // cancellation before commit must keep the original.
        std::ifstream original(o.output);std::string contents;original>>contents;check(contents=="preserved","Cancelled export preserves existing output");
        for(auto& file:std::filesystem::directory_iterator(dir)) check(file.path().filename().wstring().find(L".partial-")==std::wstring::npos,"No temporary output after cancellation");
        MFShutdown();CoUninitialize();std::cout<<"ALL VIDEO EXPORT TESTS PASSED\n";return 0;
    }catch(const std::exception& e) {std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
