#include "../gframe/card_image_loader.h"
#include "../gframe/image_manager.h"
#include <irrlicht.h>
#include <filesystem>
namespace ygo { class Game; Game* mainGame=nullptr; }
#include "../irrlicht/source/Irrlicht/CImage.h"
#include "../irrlicht/source/Irrlicht/CNullDriver.h"
#include <atomic>
#include <chrono>
#include <future>
#include <iostream>
#include <stdexcept>
using namespace ygo;
using namespace std::chrono_literals;
void Check(bool value,const char* reason) { if(!value) throw std::runtime_error(reason); }
struct TrackedImage:irr::video::CImage {
    std::atomic<int>& disposed;
    TrackedImage(std::atomic<int>& count):CImage(irr::video::ECF_A8R8G8B8,{16,16}),disposed(count) {}
    ~TrackedImage() override { ++disposed; }
};
class UploadDriver:public irr::video::CNullDriver {
public:
    std::thread::id renderThread=std::this_thread::get_id();
    irr::core::dimension2du lastSize;int uploads=0;
    explicit UploadDriver(irr::io::IFileSystem* files):CNullDriver(files,{1024,640}) {}
    irr::video::ITexture* addTexture(const irr::io::path& name,irr::video::IImage* image) override {
        Check(std::this_thread::get_id()==renderThread,"Texture upload used background thread");
        lastSize=image->getDimension();++uploads;return CNullDriver::addTexture(name,image);
    }
};
int main(int argc,char** argv) {
    try {
        std::atomic<int> decoded{0},disposed{0};
        const auto renderThread=std::this_thread::get_id();
        std::promise<void> entered,release;
        auto gate=release.get_future().share();
        CardImageLoader loader([&](const CardImageLoader::Request& request) {
            Check(std::this_thread::get_id()!=renderThread,"Decode ran on render thread");
            ++decoded;
            if(request.code==1) { entered.set_value();gate.wait(); }
            if(request.code==404) return CardImageLoader::Image{};
            return CardImageLoader::Image(new TrackedImage(disposed));
        });
        loader.Enqueue({1,0,177,254});entered.get_future().wait();
        // A decoder deliberately blocked on IO must not block requests or render-thread polling.
        auto render=std::async(std::launch::async,[&] {
            for(int i=0;i<1000;++i) loader.Enqueue({1,0,177,254});
            loader.Enqueue({2,1,177,254});loader.Enqueue({404,2,44,64});
            CardImageLoader::Result result;return !loader.Take(result);
        });
        auto state=render.wait_for(1s);
        release.set_value();
        Check(state==std::future_status::ready && render.get(),"Render requests waited for blocked decoder");
        int results=0,misses=0;
        const auto deadline=std::chrono::steady_clock::now()+3s;
        while(results<3 && std::chrono::steady_clock::now()<deadline) {
            CardImageLoader::Result result;
            if(loader.Take(result)) {++results;if(!result.image) ++misses;}
            else std::this_thread::yield();
        }
        Check(results==3 && decoded==3 && misses==1 && disposed==2,"Deduplication, missing image or ownership failed");
        // Reset joins an active decode and drops every completed/in-flight image before returning.
        std::promise<void> decoding,finish;
        auto finishGate=finish.get_future().share();
        CardImageLoader active([&](const auto&) {decoding.set_value();finishGate.wait();return CardImageLoader::Image(new TrackedImage(disposed));});
        active.Enqueue({9,0,177,254});decoding.get_future().wait();
        auto reset=std::async(std::launch::async,[&]{active.Reset();});finish.set_value();reset.get();
        CardImageLoader::Result stale;
        Check(!active.Take(stale) && disposed==3,"Reset retained stale images");
        // An oversized queue can be cancelled while its decoded-image buffer is full.
        for(int code=10;code<100;++code) loader.Enqueue({code,0,177,254});
        auto cancel=std::async(std::launch::async,[&]{loader.Reset();});
        Check(cancel.wait_for(3s)==std::future_status::ready,"Full queue could not stop");cancel.get();
        Check(disposed==decoded-1+1,"Cancellation leaked decoded images");
        auto count=decoded.load();loader.Enqueue({2,1,300,400});
        const auto restartDeadline=std::chrono::steady_clock::now()+3s;
        bool restarted=false;
        while(std::chrono::steady_clock::now()<restartDeadline) {
            CardImageLoader::Result result;if(loader.Take(result)) {restarted=result.image && result.request.width==300;break;}
            std::this_thread::yield();
        }
        Check(restarted && decoded==count+1,"Loader could not restart after resize");loader.Reset();
        Check(disposed==decoded,"Not all CPU images were released");
        // Exercise the production cache, real JPEG decode/resize and render-thread upload pump.
        Check(argc==2,"Pass a JPEG fixture path");
        auto device=irr::createDevice(irr::video::EDT_NULL);
        Check(device!=nullptr,"Null device creation failed");
        imageManager.SetDevice(device);
        auto driver=new UploadDriver(device->getFileSystem());imageManager.driver=driver;
        std::filesystem::create_directory("pics");
        std::filesystem::copy_file(argv[1],"pics/900000001.jpg");
        Check(imageManager.GetTexture(900000001)==nullptr,"First request decoded synchronously");
        Check(imageManager.tMap[0].empty(),"GPU cache changed before upload pump");
        const auto uploadDeadline=std::chrono::steady_clock::now()+3s;
        while(!imageManager.GetTexture(900000001) && std::chrono::steady_clock::now()<uploadDeadline) {
            imageManager.UpdateTextures();std::this_thread::yield();
        }
        auto texture=imageManager.GetTexture(900000001);
        Check(texture && driver->lastSize==irr::core::dimension2du(177,254),"Real image did not reach texture cache");
        Check(imageManager.GetTexture(900000001)==texture,"Texture cache was not reused");
        imageManager.GetTexture(900000002);imageManager.ClearTexture();
        Check(imageManager.tMap[0].empty(),"Clear retained textures");
        driver->drop();device->drop();
        std::cout<<"PASS real JPEG background decode/resize, deferred upload, texture cache and device shutdown\n";
        std::cout<<"PASS blocked decoder leaves render thread free; request deduplication, cache miss, cancellation, restart and image ownership\n";
        return 0;
    } catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;}
}
