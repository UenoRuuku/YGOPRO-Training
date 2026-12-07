#include "../gframe/resource_manager.h"
#include <IReadFile.h>
#include <sqlite3.h>
#include <iostream>
#include <fstream>
#include <clocale>
#include <cstring>
int run(int argc,char** argv) {
    if(argc<3) return 2;
    ygo::ResourceManager manager(std::filesystem::u8path(argv[1]));
    std::string status;bool ok=false;std::string mode=argv[2];
    if(mode=="save" && argc==4) ok=manager.SaveSource(std::filesystem::u8path(argv[3]),status);
    else if(mode=="check" && argc==4) ok=manager.CheckSource(std::filesystem::u8path(argv[3]),status);
    else if(mode=="active-save" && argc==4) {
        ok=manager.Load(status);auto old=manager.Source();
        if(ok) ok=manager.SaveSource(std::filesystem::u8path(argv[3]),status);
        ok=ok && old==manager.Source();if(ok) std::cout<<"Active source unchanged until restart\n";
    } else if(mode=="cache") {
        ok=manager.Load(status);
        if(ok) {
            auto before=manager.ReadScript("script/c42.lua");
            auto missing=manager.ReadScript("script/c99.lua");
            std::ofstream(manager.Source()/"script/c42.lua")<<"-- changed by the fixture's simulated updater";
            std::ofstream(manager.Source()/"script/c99.lua")<<"-- newly added script";
            auto after=manager.ReadScript("script/c42.lua");
            auto stillMissing=manager.ReadScript("script/c99.lua");
            ygo::ResourceManager fresh(manager.Home());std::string message;
            ok=before && before==after && !missing && !stillMissing && fresh.Load(message);
            auto refreshed=fresh.ReadScript("script/c42.lua");
            ok=ok && refreshed && *refreshed!=*before && bool(fresh.ReadScript("script/c99.lua"));
            if(ok) std::cout<<"Cached script bytes and misses remain stable; restart refreshes them\n";
        }
    } else if(mode=="load") {
        ok=manager.Load(status);
        if(ok) {
            std::cout<<"SOURCE="<<manager.Source().u8string()<<'\n';
            std::cout<<"DATABASE="<<manager.LogicPath("cards.cdb")<<'\n';
            std::cout<<"AUDIO="<<manager.SoundPath("summon.wav").u8string()<<'\n';
            for(auto& file:manager.ExpansionFiles(".cdb")) std::cout<<"DB="<<file<<'\n';
            auto script=manager.ReadScript("script/c42.lua");
            if(script) std::cout<<"SCRIPT="<<std::string(script->begin(),script->end())<<'\n';
            for(bool field:{false,true}) if(auto reader=manager.OpenPicture(42,field)) {
                char data[64]{};auto n=reader->read(data,sizeof data);reader->drop();
                std::cout<<(field?"FIELD=":"PICTURE=")<<std::string(data,n)<<'\n';
            }
            ok=manager.VisitArchiveFiles(".cdb",[](irr::io::IReadFile* reader,const std::string& name) {
                sqlite3* db=nullptr;sqlite3_open(":memory:",&db);
                auto size=reader->getSize();auto bytes=(unsigned char*)sqlite3_malloc64(size);
                bool valid=bytes && reader->read(bytes,size)==(size_t)size;
                if(valid) valid=sqlite3_deserialize(db,nullptr,bytes,size,size,SQLITE_DESERIALIZE_FREEONCLOSE|SQLITE_DESERIALIZE_READONLY)==SQLITE_OK;
                else sqlite3_free(bytes);
                sqlite3_stmt* statement=nullptr;
                if(valid) valid=sqlite3_prepare_v2(db,"SELECT id FROM datas",-1,&statement,nullptr)==SQLITE_OK;
                if(valid) std::cout<<"ARCHIVEDB="<<name<<'\n';
                sqlite3_finalize(statement);sqlite3_close(db);return valid;
            },status);
        }
    }
    std::cout<<(ok?"OK: ":"ERROR: ")<<status<<'\n';return ok?0:1;
}
#ifdef _WIN32
int wmain(int argc,wchar_t** argv) {
    std::setlocale(LC_CTYPE,".UTF-8");std::vector<std::string> storage;
    for(int i=0;i<argc;++i) storage.push_back(std::filesystem::path(argv[i]).u8string());
    std::vector<char*> args;for(auto& text:storage) args.push_back(text.data());return run(argc,args.data());
}
#else
int main(int argc,char** argv) { return run(argc,argv); }
#endif
