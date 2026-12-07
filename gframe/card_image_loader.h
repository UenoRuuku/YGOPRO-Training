#ifndef YGO_CARD_IMAGE_LOADER_H
#define YGO_CARD_IMAGE_LOADER_H
#include <IImage.h>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <tuple>
namespace ygo {
// Only CPU images cross threads. The render thread alone owns texture caches and GPU uploads.
class CardImageLoader {
public:
    struct Request {
        int code=0, slot=0, width=0, height=0;
        auto Key() const { return std::make_tuple(code,slot,width,height); }
    };
    struct DropImage { void operator()(irr::video::IImage* image) const { if(image) image->drop(); } };
    using Image=std::unique_ptr<irr::video::IImage,DropImage>;
    struct Result { Request request; Image image; };
    using Decode=std::function<Image(const Request&)>;
    explicit CardImageLoader(Decode decode):decode_(std::move(decode)) {}
    ~CardImageLoader() { Reset(); }
    CardImageLoader(const CardImageLoader&)=delete;
    CardImageLoader& operator=(const CardImageLoader&)=delete;
    void Enqueue(Request request) {
        std::lock_guard<std::mutex> lock(mutex_);
        if(!pending_.insert(request.Key()).second) return;
        requests_.push_back(request);
        if(!worker_.joinable()) { stopping_=false;worker_=std::thread([this]{ Run(); }); }
        wake_.notify_one();
    }
    bool Take(Result& result) {
        std::lock_guard<std::mutex> lock(mutex_);
        if(ready_.empty()) return false;
        result=std::move(ready_.front());ready_.pop_front();
        pending_.erase(result.request.Key());wake_.notify_one();return true;
    }
    // Called before resize, resource teardown and device destruction. No stale results survive.
    void Reset() {
        {std::lock_guard<std::mutex> lock(mutex_);stopping_=true;requests_.clear();wake_.notify_one();}
        if(worker_.joinable()) worker_.join();
        std::lock_guard<std::mutex> lock(mutex_);ready_.clear();pending_.clear();
    }
private:
    void Run() {
        for(;;) {
            Request request;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                wake_.wait(lock,[this]{return stopping_ || (!requests_.empty() && ready_.size()<16);});
                if(stopping_) return;
                request=requests_.front();requests_.pop_front();
            }
            Image image;
            try { image=decode_(request); } catch(const std::exception&) { /* cache as missing */ }
            std::lock_guard<std::mutex> lock(mutex_);
            if(stopping_) return;
            ready_.push_back({request,std::move(image)});
        }
    }
    Decode decode_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<Request> requests_;
    std::deque<Result> ready_;
    std::set<std::tuple<int,int,int,int>> pending_;
    bool stopping_=false;
    std::thread worker_;
};
}
#endif
