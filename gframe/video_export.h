#ifndef YGO_VIDEO_EXPORT_H
#define YGO_VIDEO_EXPORT_H
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
namespace ygo {
constexpr int BUTTON_EXPORT_VIDEO=19100,BUTTON_EXPORT_VIDEO_START=19101,BUTTON_EXPORT_VIDEO_CANCEL=19102;
struct VideoExportOptions {
    std::filesystem::path replay, output, report, poster;
    unsigned width=1920,height=1080,fps=60;
    bool effects=true,music=true,overwrite=false,interactive=false,quiet=false;
    uint64_t cancelAfterTicks=0; // CLI automation; zero means no limit.
    bool Valid(std::string& error) const;
};
// Worker publishes a wait before the renderer can advance time. No wall-clock sleeps drive the movie.
class ReplayExportClock {
    std::mutex mutex_;std::condition_variable cv_;
    int remaining_=0;bool finished_=false,cancelled_=false;
public:
    bool WaitFrames(int frames) {
        std::unique_lock<std::mutex> lock(mutex_);
        if(cancelled_) return false;
        remaining_=std::max(1,frames);cv_.notify_all();
        cv_.wait(lock,[&]{return remaining_==0 || cancelled_;});
        return !cancelled_;
    }
    bool Ready() {std::lock_guard<std::mutex> l(mutex_);return remaining_>0 && !cancelled_;}
    bool Finished() {std::lock_guard<std::mutex> l(mutex_);return finished_;}
    void Tick() {std::lock_guard<std::mutex> l(mutex_);if(remaining_>0 && --remaining_==0) cv_.notify_all();}
    void Finish() {std::lock_guard<std::mutex> l(mutex_);finished_=true;cv_.notify_all();}
    void Cancel() {std::lock_guard<std::mutex> l(mutex_);cancelled_=true;cv_.notify_all();}
};
// Synchronous writer: one frame plus codec buffers, so slow encoders exert backpressure.
class VideoEncoder {
    struct Impl;std::unique_ptr<Impl> impl_;
public:
    VideoEncoder();~VideoEncoder();
    VideoEncoder(const VideoEncoder&)=delete;VideoEncoder& operator=(const VideoEncoder&)=delete;
    void Open(const VideoExportOptions& options);
    void Video(const uint8_t* bgra,unsigned pitch);
    void Audio(const int16_t* stereo,unsigned frames);
    void Commit();
    uint64_t VideoFrames() const;
    uint64_t AudioFrames() const;
};
void BgraToNv12(const uint8_t* bgra,unsigned pitch,unsigned width,unsigned height,std::vector<uint8_t>& nv12);
// The native picker owns a dedicated STA thread. Poll only from the UI thread;
// never wait for a modal shell dialog inside an Irrlicht event callback.
class VideoExportLauncher {
    struct Impl;std::unique_ptr<Impl> impl_;
public:
    VideoExportLauncher();~VideoExportLauncher();
    VideoExportLauncher(const VideoExportLauncher&)=delete;
    VideoExportLauncher& operator=(const VideoExportLauncher&)=delete;
    bool Start(const VideoExportOptions& options,void* owner,std::wstring& error);
    bool Poll(bool& launched,std::wstring& error);
    void Cancel();
    void Shutdown();
};
}
#endif
