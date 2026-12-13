#pragma once
#include "../../third_party/json.hpp"
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <vector>
#include <algorithm>
#include <cmath>
namespace fml {
// Dedicated optional cache. Never uses paths from the manifest as file targets.
// Caller chooses a private application-data directory, not an asset directory.
class VisualizerProxyStore {
public:
    std::filesystem::path root;
    uintmax_t budgetBytes=4ull*1024*1024*1024;
    static std::string key(const std::string& fingerprint) {
        uint64_t h=14695981039346656037ull;
        for(unsigned char c:std::string("proxy-960-x264-v1|")+fingerprint){h^=c;h*=1099511628211ull;}
        std::ostringstream out;out<<std::hex<<std::setw(16)<<std::setfill('0')<<h;return out.str();
    }
    static std::string stamp(const std::filesystem::path& path) {
        std::error_code ec;const auto size=std::filesystem::file_size(path,ec);if(ec)return {};
        const auto time=std::filesystem::last_write_time(path,ec);if(ec)return {};
        return std::to_string(size)+"|"+std::to_string(time.time_since_epoch().count());
    }
    std::filesystem::path find(const std::string& fingerprint,int& w,int& h,double& duration) const {
        if(root.empty())return {};
        const auto id=key(fingerprint);const auto file=root/(id+".mp4"),meta=root/(id+".json");
        if(!ownedPair(meta))return {};
        try {
            std::ifstream in(meta);const auto j=nlohmann::json::parse(in,nullptr,false);
            if(!j.is_object() || j.value("fingerprint",std::string{})!=fingerprint ||
               j.value("stamp",std::string{})!=stamp(file))return {};
            w=j.at("width").get<int>();h=j.at("height").get<int>();duration=j.at("duration").get<double>();
            if(w<=0 || h<=0 || !std::isfinite(duration) || duration<=0)return {};
            return file;
        }catch(...){return {};}
    }
    std::filesystem::path publish(const std::filesystem::path& temp,const std::string& fingerprint,int w,int h,double duration) {
        if(root.empty())return {};
        std::error_code ec;std::filesystem::create_directories(root,ec);if(ec)return {};
        const auto size=std::filesystem::file_size(temp,ec);if(ec || size>budgetBytes)return {};
        const auto id=key(fingerprint);const auto file=root/(id+".mp4"),meta=root/(id+".json");
        // Never replace a cache file another process might be decoding.
        if(std::filesystem::exists(file,ec) || std::filesystem::exists(meta,ec))return {};
        prune(size);
        if(bytes()+size>budgetBytes)return {};
        if(!std::filesystem::copy_file(temp,file,std::filesystem::copy_options::none,ec))return {};
        const auto pending=root/(id+".pending");
        {std::ofstream out(pending,std::ios::trunc);out<<nlohmann::json{{"profile",1},{"fingerprint",fingerprint},{"stamp",stamp(file)},
            {"width",w},{"height",h},{"duration",duration}}.dump();out.close();if(!out){std::filesystem::remove(file,ec);std::filesystem::remove(pending,ec);return {};}}
        std::filesystem::rename(pending,meta,ec);
        if(ec){std::filesystem::remove(file,ec);std::filesystem::remove(pending,ec);return {};}
        return file;
    }
    uintmax_t bytes() const {
        uintmax_t total=0;for(const auto& p:entries()){std::error_code ec;const auto n=std::filesystem::file_size(p,ec);if(!ec)total+=n;}return total;
    }
    size_t prune(uintmax_t incoming=0,bool all=false) {
        auto files=entries();std::error_code ec;
        std::sort(files.begin(),files.end(),[](const auto& a,const auto& b){std::error_code x,y;return std::filesystem::last_write_time(a,x)<std::filesystem::last_write_time(b,y);});
        uintmax_t used=bytes();size_t removed=0;
        for(const auto& file:files){
            if(!all && used+incoming<=budgetBytes)break;
            const auto n=std::filesystem::file_size(file,ec);if(ec)continue;
            if(std::filesystem::remove(file,ec)){auto meta=file;meta.replace_extension(".json");std::filesystem::remove(meta,ec);used-=std::min(used,n);++removed;}
        }
        return removed;
    }
private:
    bool ownedPair(const std::filesystem::path& meta) const {
        std::error_code ec;
        const auto name=meta.stem().u8string();
        if(meta.extension()!=".json" || name.size()!=16 || name.find_first_not_of("0123456789abcdef")!=std::string::npos ||
           std::filesystem::is_symlink(meta,ec) || !std::filesystem::is_regular_file(meta,ec))return false;
        auto file=meta;file.replace_extension(".mp4");
        if(std::filesystem::is_symlink(file,ec) || !std::filesystem::is_regular_file(file,ec))return false;
        const auto n=std::filesystem::file_size(meta,ec);if(ec || n>65536)return false;
        try {std::ifstream in(meta);const auto j=nlohmann::json::parse(in,nullptr,false);
            return j.is_object() && j.value("profile",0)==1 && key(j.at("fingerprint").get<std::string>())==name;
        }catch(...){return false;}
    }
    std::vector<std::filesystem::path> entries() const {
        std::vector<std::filesystem::path> out;if(root.empty())return out;std::error_code ec;
        for(std::filesystem::directory_iterator i(root,ec),end;i!=end && !ec;i.increment(ec))if(ownedPair(i->path())){
            auto file=i->path();file.replace_extension(".mp4");out.push_back(file);
        }
        return out;
    }
};
}
