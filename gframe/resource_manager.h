#ifndef YGO_RESOURCE_MANAGER_H
#define YGO_RESOURCE_MANAGER_H
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
namespace irr { namespace io { class IFileSystem; class IReadFile; } }
namespace ygo {
// Source files are only read. Configuration stores a directory, never a copied card library.
class ResourceManager {
public:
    using Script = std::shared_ptr<const std::vector<unsigned char>>;
    explicit ResourceManager(std::filesystem::path home = {});
    ~ResourceManager();
    bool Load(std::string& status);
    bool CheckSource(const std::filesystem::path& source, std::string& status) const;
    bool SaveSource(const std::filesystem::path& source, std::string& status);
    std::filesystem::path SuggestSource() const;
    const std::filesystem::path& Source() const { return source_; }
    bool Active() const { return !source_.empty(); }
    std::string LogicPath(const std::string& name) const;
    std::vector<std::string> ExpansionFiles(const std::string& extension) const;
    // Callback borrows its reader; grab it before passing it to a consuming API.
    bool VisitArchiveFiles(const std::string& extension,
        const std::function<bool(irr::io::IReadFile*, const std::string&)>& visitor,
        std::string& status);
    Script ReadScript(const std::string& relative, bool preferExpansion = false,
        irr::io::IFileSystem* localArchives = nullptr);
    irr::io::IReadFile* OpenPicture(int code, bool field = false, irr::io::IFileSystem* localArchives = nullptr);
    std::filesystem::path SoundPath(const std::filesystem::path& relative) const;
    std::filesystem::path Home() const { return home_; }
private:
    void EnsureArchives(); // Caller holds ioMutex_. Only mounts original archives in our private filesystem.
    std::filesystem::path home_, source_;
    irr::io::IFileSystem* external_ = nullptr;
    std::mutex ioMutex_;
    std::unordered_map<std::string, Script> scriptCache_; // Includes misses; pinned until restart.
};
extern ResourceManager resources;
bool ShowResourceSettings(bool firstLaunch, bool minimal=false);
}
#endif
