#include "resource_manager.h"
#include <IFileSystem.h>
#include <IFileArchive.h>
#include <sqlite3.h>
#include <fstream>
#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <cctype>
#ifdef _WIN32
#include <windows.h>
#endif
namespace irr { namespace io { IFileSystem* createFileSystem(); } }
namespace ygo {
namespace fs = std::filesystem;
namespace {
struct Drop { template<class T> void operator()(T* p) const { if(p) p->drop(); } };
using ReaderPtr = std::unique_ptr<irr::io::IReadFile, Drop>;
std::string lower(std::string s) {
    std::transform(s.begin(),s.end(),s.begin(),[](unsigned char c) { return (char)std::tolower(c); });
    return s;
}
void require(bool ok,const std::string& why) { if(!ok) throw std::runtime_error(why); }
std::string exceptionMessage() {
    try { throw; }
    catch(const fs::filesystem_error& e) {
        return "Filesystem operation failed (error " + std::to_string(e.code().value()) + "): " + e.path1().u8string();
    } catch(const std::exception& e) { return e.what(); }
}
bool within(const fs::path& child,const fs::path& parent) {
    auto c=fs::weakly_canonical(child),p=fs::weakly_canonical(parent);
    auto ci=c.begin();
    for(auto pi=p.begin();pi!=p.end();++pi,++ci) {
        if(ci==c.end()) return false;
#ifdef _WIN32
        if(_wcsicmp(ci->c_str(),pi->c_str())) return false;
#else
        if(*ci!=*pi) return false;
#endif
    }
    return true;
}
void checkDB(const fs::path& file) {
    require(!fs::exists(fs::path(file.wstring()+L"-wal")) && !fs::exists(fs::path(file.wstring()+L"-journal")),
        "Close the original client's updater before using a database with an active journal.");
    sqlite3* raw=nullptr;
    int rc=sqlite3_open_v2(file.u8string().c_str(),&raw,SQLITE_OPEN_READONLY,nullptr);
    std::unique_ptr<sqlite3,decltype(&sqlite3_close)> db(raw,sqlite3_close);
    require(rc==SQLITE_OK,"Cannot open card database: "+file.u8string());
    sqlite3_stmt* stmt=nullptr;
    rc=sqlite3_prepare_v2(raw,"SELECT datas.id,datas.ot,datas.alias,datas.setcode,datas.type,datas.atk,datas.def,datas.level,datas.race,datas.attribute,datas.category,texts.name,texts.desc,texts.str1,texts.str2,texts.str3,texts.str4,texts.str5,texts.str6,texts.str7,texts.str8,texts.str9,texts.str10,texts.str11,texts.str12,texts.str13,texts.str14,texts.str15,texts.str16 FROM datas JOIN texts ON datas.id=texts.id LIMIT 1",-1,&stmt,nullptr);
    std::unique_ptr<sqlite3_stmt,decltype(&sqlite3_finalize)> schema(stmt,sqlite3_finalize);
    require(rc==SQLITE_OK,"Incompatible or corrupt YGOPRO database: "+file.u8string());
    rc=sqlite3_step(stmt);
    require(rc==SQLITE_ROW || rc==SQLITE_DONE,"Cannot read card database: "+file.u8string());
}
fs::path relativePath(std::string name) {
    std::replace(name.begin(),name.end(),'\\','/');
    auto path=fs::u8path(name);
    require(!path.empty() && !path.is_absolute() && !path.has_root_name(),"Invalid resource path.");
    for(auto& part:path) require(part!=".." && part.u8string().find(':')==std::string::npos,"Invalid resource path.");
    return path.lexically_normal();
}
std::vector<fs::path> expansionFiles(const fs::path& source,const std::string& extension) {
    std::vector<fs::path> files;
    auto folder=source/"expansions";
    if(fs::is_directory(folder)) for(auto& entry:fs::directory_iterator(folder))
        if(entry.is_regular_file() && lower(entry.path().extension().u8string())==extension) files.push_back(entry.path());
    std::sort(files.begin(),files.end());
    return files;
}
ResourceManager::Script readFile(const fs::path& path) {
    std::ifstream in(path,std::ios::binary|std::ios::ate);
    if(!in) return {};
    auto size=in.tellg();
    if(size<0 || size>=0x100000) return {};
    auto bytes=std::make_shared<std::vector<unsigned char>>((size_t)size);
    in.seekg(0);
    if(size>0 && !in.read((char*)bytes->data(),size)) return {};
    return bytes;
}
ResourceManager::Script readArchiveScript(irr::io::IFileSystem* files,const std::string& name) {
    if(!files) return {};
    for(irr::u32 i=0;i<files->getFileArchiveCount();++i) {
        ReaderPtr reader(files->getFileArchive(i)->createAndOpenFile(name.c_str()));
        if(!reader || reader->getSize()<0 || reader->getSize()>=0x100000) continue;
        auto bytes=std::make_shared<std::vector<unsigned char>>((size_t)reader->getSize());
        if(reader->read(bytes->data(),bytes->size())!=bytes->size()) continue;
        return bytes;
    }
    return {};
}
void replaceConfig(const fs::path& from,const fs::path& to) {
#ifdef _WIN32
    require(MoveFileExW(from.c_str(),to.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0,
        "Cannot save resource path. Check write permission on the training folder.");
#else
    fs::rename(from,to);
#endif
}
}
ResourceManager resources;
ResourceManager::ResourceManager(fs::path home) {
#ifdef _WIN32
    if(home.empty()) { wchar_t exe[32768]{}; GetModuleFileNameW(nullptr,exe,32768); home=fs::path(exe).parent_path(); }
#endif
    home_=fs::weakly_canonical(home.empty()?fs::current_path():home);
}
ResourceManager::~ResourceManager() { if(external_) external_->drop(); }
bool ResourceManager::CheckSource(const fs::path& given,std::string& status) const {
    try {
        require(fs::is_directory(given),"Original YGOPRO directory is unavailable: "+given.u8string());
        auto source=fs::canonical(given);
        require(!within(source,home_) && !within(home_,source),"Choose a separate original YGOPRO installation.");
        checkDB(source/"cards.cdb");
        for(auto name:{"strings.conf","script/constant.lua","script/utility.lua","script/procedure.lua"}) {
            std::ifstream in(source/name,std::ios::binary);
            require(in.good(),std::string("Required resource is missing or unreadable: ")+name);
        }
        // No recursive scan, full-file hashing or snapshot creation.
        status="Resource path is valid. Card data, scripts, pictures and audio are read directly. Restart after updating the original client to refresh loaded data.";
        return true;
    } catch(const std::exception&) { status=exceptionMessage(); return false; }
}
bool ResourceManager::SaveSource(const fs::path& given,std::string& status) {
    fs::path temporary;
    try {
        require(CheckSource(given,status),status);
        auto source=fs::canonical(given);
        temporary=home_/("resources.conf."+std::to_string(std::chrono::high_resolution_clock::now().time_since_epoch().count())+".tmp");
        std::ofstream out(temporary,std::ios::binary);
        out << "YGOPRO-Training resources 2\n" << source.u8string() << '\n';
        out.close(); require(out.good(),"Cannot write resource path configuration.");
        replaceConfig(temporary,home_/"resources.conf");
        status="Resource path saved. No card data was copied. Restart to use the selected directory.";
        return true;
    } catch(const std::exception&) {
        if(!temporary.empty()) { std::error_code ec; fs::remove(temporary,ec); }
        status=exceptionMessage(); return false;
    }
}
bool ResourceManager::Load(std::string& status) {
    try {
        std::ifstream in(home_/"resources.conf",std::ios::binary);
        std::string version,source;
        bool read = bool(std::getline(in,version)) && bool(std::getline(in,source));
        if(!version.empty() && version.back()=='\r') version.pop_back();
        if(!source.empty() && source.back()=='\r') source.pop_back();
        require(read && (version=="YGOPRO-Training resources 2" || version=="YGOPRO-Training resources 1"),
            "Select your original YGOPRO directory to get started.");
        auto path=fs::u8path(source);
        require(CheckSource(path,status),status);
        std::lock_guard<std::mutex> lock(ioMutex_);
        if(external_) { external_->drop(); external_=nullptr; }
        scriptCache_.clear(); source_=fs::canonical(path);
        // Version 1 settings also contain a snapshot ID: ignore it and use the saved source path.
        status="Reading original YGOPRO resources directly.";
        return true;
    } catch(const std::exception&) { status=exceptionMessage(); return false; }
}
fs::path ResourceManager::SuggestSource() const {
#ifdef _WIN32
    wchar_t* data=nullptr;size_t length=0;_wdupenv_s(&data,&length,L"APPDATA");
    fs::path base=data?fs::path(data)/L"MyCardLibrary":fs::path();free(data);
    auto guess=base/L"ygopro";
    if(!base.empty() && fs::is_regular_file(guess/"cards.cdb") && fs::is_regular_file(guess/"script/constant.lua")) return guess;
#endif
    return {};
}
std::string ResourceManager::LogicPath(const std::string& name) const { return ((Active()?source_:home_)/fs::u8path(name)).u8string(); }
std::vector<std::string> ResourceManager::ExpansionFiles(const std::string& ext) const {
    std::vector<std::string> result;
    if(Active()) for(auto& path:expansionFiles(source_,ext)) result.push_back(path.u8string());
    return result;
}
void ResourceManager::EnsureArchives() {
    if(external_) return;
    auto files=std::unique_ptr<irr::io::IFileSystem,Drop>(irr::io::createFileSystem());
    auto archives=expansionFiles(source_,".ypk");
    auto zip=expansionFiles(source_,".zip");archives.insert(archives.end(),zip.begin(),zip.end());
    std::sort(archives.begin(),archives.end());
    for(auto& path:archives) require(files->addFileArchive(path.u8string().c_str(),false,false,irr::io::EFAT_ZIP),"Cannot read expansion archive: "+path.u8string());
    external_=files.release();
}
bool ResourceManager::VisitArchiveFiles(const std::string& extension,
    const std::function<bool(irr::io::IReadFile*,const std::string&)>& visitor,std::string& status) {
    if(!Active()) return true;
    try {
        std::lock_guard<std::mutex> lock(ioMutex_);EnsureArchives();
        for(irr::u32 i=0;i<external_->getFileArchiveCount();++i) {
            auto archive=external_->getFileArchive(i);auto list=archive->getFileList();
            for(irr::u32 j=0;j<list->getFileCount();++j) {
                if(list->isDirectory(j)) continue;
                auto name=list->getFullFileName(j);
                if(lower(fs::u8path(name.c_str()).extension().u8string())!=extension) continue;
                ReaderPtr reader(archive->createAndOpenFile(j));
                require(bool(reader),"Cannot read expansion resource: "+std::string(name.c_str()));
                require(visitor(reader.get(),name.c_str()),"Cannot load expansion resource: "+std::string(name.c_str()));
            }
        }
        return true;
    } catch(const std::exception&) { status=exceptionMessage();return false; }
}
ResourceManager::Script ResourceManager::ReadScript(const std::string& relative,bool prefer,irr::io::IFileSystem* local) {
    try {
        auto path=relativePath(relative);
        require(path.begin()->u8string()=="script","Invalid card script path.");
        auto key=path.generic_u8string();
        std::lock_guard<std::mutex> lock(ioMutex_);
        auto cached=scriptCache_.find(key);if(cached!=scriptCache_.end()) return cached->second;
        Script bytes;
        if(prefer) bytes=readFile(home_/"expansions"/path);
        if(!bytes && prefer && Active()) bytes=readFile(source_/"expansions"/path);
        if(!bytes) bytes=readArchiveScript(local,key);
        if(!bytes && Active()) { EnsureArchives();bytes=readArchiveScript(external_,key); }
        if(!bytes) bytes=readFile((Active()?source_:home_)/path);
        if(!bytes && !prefer && Active()) bytes=readFile(source_/"expansions"/path);
        if(!bytes && !prefer) bytes=readFile(home_/"expansions"/path);
        scriptCache_.emplace(key,bytes); // Cache misses too: new files cannot change replay of an existing duel.
        return bytes;
    } catch(const std::exception&) { return {}; }
}
irr::io::IReadFile* ResourceManager::OpenPicture(int code,bool field,irr::io::IFileSystem* local) {
    if(code<=0 || (!local && !Active())) return nullptr;
    try {
        std::lock_guard<std::mutex> lock(ioMutex_);
        auto stem=std::string("pics/")+(field?"field/":"")+std::to_string(code);
        auto extensions=field?std::vector<std::string>{".png",".jpg"}:std::vector<std::string>{".jpg",".png"};
        ReaderPtr reader;
        if(local) for(const auto* prefix:{"expansions/",""}) {
            for(auto& ext:extensions) {
                reader.reset(local->createAndOpenFile((std::string(prefix)+stem+ext).c_str()));
                if(reader) break;
            }
            if(reader) break;
        }
        if(!reader && Active()) EnsureArchives();
        if(!reader && Active()) for(auto& ext:extensions) {
            reader.reset(external_->createAndOpenFile((source_/"expansions"/fs::u8path(stem+ext)).u8string().c_str()));
            if(reader) break;
        }
        if(!reader && Active()) for(irr::u32 i=0;i<external_->getFileArchiveCount() && !reader;++i) for(auto& ext:extensions) {
            reader.reset(external_->getFileArchive(i)->createAndOpenFile((stem+ext).c_str()));if(reader) break;
        }
        if(!reader && Active()) for(auto& ext:extensions) {
            reader.reset(external_->createAndOpenFile((source_/fs::u8path(stem+ext)).u8string().c_str()));if(reader) break;
        }
        if(!reader || reader->getSize()<=0 || reader->getSize()>32*1024*1024) return nullptr;
        // ZIP readers can share a seek cursor. Finish the read under the lock before the image worker decodes it.
        auto size=(size_t)reader->getSize();auto bytes=std::make_unique<char[]>(size);
        if(reader->read(bytes.get(),size)!=size) return nullptr;
        auto result=(local?local:external_)->createMemoryReadFile(bytes.get(),(int)size,reader->getFileName(),true);
        if(result) bytes.release();return result;
    } catch(const std::exception&) { return nullptr; }
}
fs::path ResourceManager::SoundPath(const fs::path& relative) const {
    std::error_code ec;
    if(Active() && fs::exists(source_/"sound"/relative,ec)) return source_/"sound"/relative;
    return home_/"sound"/relative;
}
}
