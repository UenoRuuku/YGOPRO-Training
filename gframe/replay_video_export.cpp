#include "game.h"
#include "CGUITTFont.h"
#include "replay_mode.h"
#include "data_manager.h"
#include "image_manager.h"
#include "sound_manager.h"
#include <cmath>
#include <fstream>
#include <iostream>
#include <thread>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif
namespace ygo {
void Game::FailVideoExport(const std::string& error) {
    {std::lock_guard<std::mutex> lock(videoExportErrorMutex);if(videoExportError.empty()) videoExportError=error;}
    videoExportFailed=true;videoClock.Cancel();
}
namespace {
struct ExportInput:irr::IEventReceiver {
    Game& game;explicit ExportInput(Game& value):game(value) {}
    bool OnEvent(const irr::SEvent& e) override {
        if(e.EventType==irr::EET_KEY_INPUT_EVENT && e.KeyInput.PressedDown && e.KeyInput.Key==irr::KEY_ESCAPE) {
            game.videoExportCancelled=true;game.videoClock.Cancel();return true;
        }
        return false;
    }
};
std::string json(const std::string& s) {
    std::string r="\"";for(unsigned char c:s) {if(c=='\\'||c=='"') {r+='\\';r+=c;}else if(c=='\n') r+="\\n";else if(c=='\r') r+="\\r";else if(c<32) r+=' ';else r+=c;}return r+'"';
}
}
int Game::RunVideoExport(const VideoExportOptions& o) {
    VideoEncoder encoder;std::thread worker;irr::video::ITexture* target=nullptr;
    uint64_t ticks=0,frames=0,audioFrames=0;std::string error;bool success=false;
    ExportInput input(*this);device->setEventReceiver(&input);
#ifdef _WIN32
    if(o.quiet) ShowWindow(hWnd,SW_HIDE);
#endif
    try {
        if(!videoExporting) throw std::runtime_error("Export worker was not initialized");
        if((o.effects||o.music) && !soundManager.OfflineAudioReady()) throw std::runtime_error("Could not initialize offline audio for export");
        if(!ReplayMode::cur_replay.OpenReplay(o.replay.wstring().c_str())) throw std::runtime_error("The replay is invalid or cannot be read");
        encoder.Open(o); // preflight the codec and destination before starting the replay.
        target=driver->addRenderTargetTexture({o.width,o.height},"video-export",irr::video::ECF_A8R8G8B8);
        if(!target) throw std::runtime_error("The graphics driver cannot render this export resolution");
        gameConf.quick_animation=false;gameConf.use_image_load_background_thread=false;
        chkEnableSound->setChecked(o.effects);chkEnableMusic->setChecked(o.music);
        actionSignal.SetNoWait(true);replaySignal.SetNoWait(true);closeDoneSignal.SetNoWait(true);
        appearance->Apply(true);appearance->SetShellVisible(false);
        wMainMenu->setVisible(false);wReplay->setVisible(false);wReplayControl->setVisible(false);wChat->setVisible(false);
        window_size={o.width,o.height};xScale=o.width/1024.f;yScale=o.height/640.f;
        env->getRootGUIElement()->setRelativePosition({0,0,(int)o.width,(int)o.height});
        camera=smgr->addCameraSceneNode(0);smgr->setAmbientLight(irr::video::SColorf(1,1,1));
        // drawAll normally applies this state; the export renders the board directly.
        driver->setAmbientLight(irr::video::SColorf(1,1,1));
        worker=std::thread([&] {
            try {ReplayMode::ReplayThread();}catch(const std::exception& e) {FailVideoExport(e.what());}
            videoClock.Finish();
        });
        bool layoutReady=false;unsigned tail=0;
        std::vector<uint8_t> pixels(size_t(o.width)*o.height*4);std::vector<int16_t> pcm(1600);
        while(true) {
            if(!device->run()) {videoExportCancelled=true;videoClock.Cancel();}
            if(videoExportCancelled || videoExportFailed) break;
            bool done=videoClock.Finished(),ready=videoClock.Ready();
            if(!done && !ready) {std::this_thread::sleep_for(std::chrono::milliseconds(1));continue;}
            if(done && tail++>=120 && ticks%(60/o.fps)==0) break;
            if(o.cancelAfterTicks && ticks>=o.cancelAfterTicks) {videoExportCancelled=true;videoClock.Cancel();break;}
            driver->beginScene(true,true,irr::video::SColor(0xfff5f5f7));
            driver->setRenderTarget(target,true,true,irr::video::SColor(0xfff5f5f7));
            {
                std::lock_guard<std::mutex> lock(gMutex);
                if(!layoutReady) {OnResize();layoutReady=true;}
                UpdateReplayCardPreview();imageManager.UpdateTextures();
                if(showingcode) imgCard->setImage(imageManager.GetTexture(showingcode,true));
                linePattern=(linePattern+1)%30;stippleMask=(stippleMask<<1)|(stippleMask>>15);atkdy=std::sin(ticks*.1f);
                soundManager.PlayBGM(dInfo.isFinished && showcardcode==1?BGM_WIN:dInfo.isFinished?BGM_LOSE:BGM_DUEL);
                camera->render();appearance->DrawBackground();DrawBackGround();DrawActivationPulse();DrawCards();DrawMisc();
                driver->setMaterial(irr::video::IdentityMaterial);driver->clearZBuffer();
                if(wCardImg->isVisible()) wCardImg->draw();if(wInfos->isVisible()) wInfos->draw();
                DrawSpec();
                if(ticks%(60/o.fps)==0) {
                    auto* image=driver->createImage(target,{0,0},{o.width,o.height});
                    if(!image) throw std::runtime_error("Could not read the rendered video frame");
                    image->copyToScaling(pixels.data(),o.width,o.height,irr::video::ECF_A8R8G8B8,o.width*4);
                    if(!o.poster.empty() && frames==o.fps) driver->writeImageToFile(image,o.poster.u8string().c_str());
                    image->drop();
                }
                soundManager.ReadOfflineAudio(pcm.data(),800);
            }
            // No global game lock is held during encoding or disk writes.
            if(ticks%(60/o.fps)==0) {encoder.Video(pixels.data(),o.width*4);++frames;}
            encoder.Audio(pcm.data(),800);audioFrames+=o.effects||o.music?800:0;
            ++ticks;
            driver->setRenderTarget(nullptr,true,true,irr::video::SColor(0xfff5f5f7));
            auto screen=driver->getScreenSize();
            int space=std::max(1,(int)screen.Height-70);float scale=std::min(screen.Width/(float)o.width,space/(float)o.height);
            int width=(int)(o.width*scale),height=(int)(o.height*scale),left=((int)screen.Width-width)/2;
            driver->draw2DImage(target,irr::core::recti(left,0,left+width,height),{0,0,(int)o.width,(int)o.height},nullptr,nullptr,true);
            wchar_t text[256];myswprintf(text,L"正在导出  %d%%  ·  视频 %02d:%02d  ·  Esc 取消",(int)(ReplayMode::cur_replay.Progress()*100),(int)(ticks/3600),(int)(ticks/60%60));
            guiFont->drawUstring(text,{12,(int)screen.Height-60,(int)screen.Width-12,(int)screen.Height-12},irr::video::SColor(0xff1d1d1f),true,true);
            device->setWindowCaption(text);driver->endScene();
            if(ready) videoClock.Tick();
        }
        videoClock.Cancel();if(worker.joinable()) worker.join();
        if(videoExportFailed) {std::lock_guard<std::mutex> lock(videoExportErrorMutex);throw std::runtime_error(videoExportError);}
        if(videoExportCancelled) throw std::runtime_error("Export cancelled");
        encoder.Commit();success=true;
    } catch(const std::exception& e) {error=e.what();videoClock.Cancel();ReplayMode::StopReplay(true);actionSignal.Set();if(worker.joinable()) worker.join();}
    soundManager.StopBGM();
    if(target) {driver->setRenderTarget(nullptr);driver->removeTexture(target);}
    if(!o.report.empty()) {
        std::ofstream report(o.report,std::ios::binary);
        report<<"{\n  \"success\": "<<(success?"true":"false")<<",\n  \"cancelled\": "<<(videoExportCancelled?"true":"false")
            <<",\n  \"width\": "<<o.width<<",\n  \"height\": "<<o.height<<",\n  \"fps\": "<<o.fps<<",\n  \"ticks\": "<<ticks
            <<",\n  \"video_frames\": "<<frames<<",\n  \"audio_frames\": "<<audioFrames<<",\n  \"output\": "<<json(o.output.u8string())<<",\n  \"error\": "<<json(error)<<"\n}\n";
    }
    std::cout<<(success?"EXPORT SUCCEEDED: ":"EXPORT FAILED: ")<<(success?o.output.u8string():error)<<std::endl;
#ifdef _WIN32
    if(o.interactive && !videoExportCancelled) {
        if(success) {int result=MessageBoxW(hWnd,L"视频导出完成。\n\n是：打开视频\n否：打开所在文件夹\n取消：关闭",L"YGO-PRO-Training",MB_YESNOCANCEL|MB_ICONINFORMATION);
            if(result==IDYES) ShellExecuteW(nullptr,L"open",o.output.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
            else if(result==IDNO) ShellExecuteW(nullptr,L"open",o.output.parent_path().c_str(),nullptr,nullptr,SW_SHOWNORMAL);
        } else {auto message=BufferIO::DecodeUTF8String(error.c_str());MessageBoxW(hWnd,message.c_str(),L"视频导出失败",MB_OK|MB_ICONERROR);}
    }
#endif
    imageManager.ClearTexture();appearance.reset();device->drop();
    return success?0:videoExportCancelled?2:1;
}
}
