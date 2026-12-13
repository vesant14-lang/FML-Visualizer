#pragma once
#include "../fml_core/VisualBakePlan.hpp"
#include <array>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace fml::viz {
namespace bake_detail {
inline bool plain(const std::filesystem::path& path,bool directory) {
    std::error_code ec;const auto s=std::filesystem::symlink_status(path,ec);
    if(ec || std::filesystem::is_symlink(s) ||
       (directory ? !std::filesystem::is_directory(s) : !std::filesystem::is_regular_file(s)))return false;
#ifdef _WIN32
    const DWORD a=GetFileAttributesW(path.c_str());
    if(a==INVALID_FILE_ATTRIBUTES || (a&FILE_ATTRIBUTE_REPARSE_POINT))return false;
#endif
    return true;
}
inline bool safeRoot(const std::filesystem::path& root) {
    if(!root.is_absolute())return false;
    for(auto p=root;!p.empty();p=p.parent_path()) {
        if(!plain(p,true))return false;
        if(p==p.parent_path())break;
    }
    return true;
}
inline bool safeId(const std::string& id) {
    return !id.empty() && id.size()<=64 && id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-")==std::string::npos;
}
inline void put(std::string& into,std::uint64_t value,int bytes) {
    for(int i=0;i<bytes;++i)into.push_back(char((value>>(8*i))&255));
}
inline std::string header(const BakePlan& p,const std::string& fingerprint) {
    std::string h="FMLBAKE1";put(h,1,4);put(h,p.spec.width,4);put(h,p.spec.height,4);
    put(h,p.spec.fpsNum,4);put(h,p.spec.fpsDen,4);put(h,p.spec.fromUs,8);put(h,p.spec.toUs,8);
    put(h,p.frames,8);put(h,fingerprint.size(),4);h+=fingerprint;return h;
}
inline std::uint32_t crc32(const unsigned char* bytes,std::size_t size) {
    static const auto table=[] {
        std::array<std::uint32_t,256> a{};
        for(std::uint32_t i=0;i<256;++i) {
            auto v=i;for(int bit=0;bit<8;++bit)v=(v>>1)^((v&1)?0xedb88320u:0u);a[i]=v;
        }
        return a;
    }();
    std::uint32_t c=0xffffffffu;
    for(std::size_t i=0;i<size;++i)c=table[(c^bytes[i])&255]^(c>>8);
    return c^0xffffffffu;
}
}

// One owner-thread transaction, one frame per append. A caller-supplied private,
// existing cache root is required. No pruning, recursive deletion or replacement.
// Cooperative writers reserve the same .partial directory exclusively. Publication
// is a same-volume directory rename after close; not a power-loss durability promise.
class BakeWriter {
    std::filesystem::path partial,ready;
    std::ofstream output;
    BakePlan layout{};
    std::uint64_t written=0;
    bool owns=false,active=false;
    std::string problem;
    bool fail(const char* message){problem=message;cancel();return false;}
public:
    BakeWriter()=default;
    BakeWriter(const BakeWriter&)=delete;
    BakeWriter& operator=(const BakeWriter&)=delete;
    ~BakeWriter(){cancel();}
    const std::string& error()const{return problem;}
    std::uint64_t writtenFrames()const{return written;}
    void cancel() {
        if(output.is_open())output.close();active=false;
        if(owns && bake_detail::plain(partial,true)) {
            std::error_code ec;const auto data=partial/"frames.rgba";
            if(bake_detail::plain(data,false))std::filesystem::remove(data,ec);
            // remove(directory) only succeeds when empty. Unknown files survive.
            std::filesystem::remove(partial,ec);
        }
        owns=false;
    }
    bool begin(const std::filesystem::path& root,const std::string& id,const BakeSpec& spec,
               const std::string& fingerprint,std::uint64_t budgetBytes=8ull*1024*1024*1024) {
        cancel();problem.clear();written=0;
        const auto plan=planBake(spec,fingerprint.size(),budgetBytes);
        if(!plan)return fail("Invalid bake range, frame size, fingerprint or storage budget.");
        if(!bake_detail::safeRoot(root) || !bake_detail::safeId(id))return fail("Invalid or linked bake cache location.");
        layout=*plan;partial=root/(id+".partial");ready=root/(id+".bake");
        std::error_code ec;
        if(std::filesystem::exists(ready,ec) || ec)return fail("A completed bake already uses this name.");
        const auto space=std::filesystem::space(root,ec);
        if(ec || space.available<layout.totalBytes+1024*1024)return fail("Not enough disk space for this bake.");
        if(!std::filesystem::create_directory(partial,ec))return fail("Another bake or unfinished cache uses this name.");
        owns=true;output.clear();output.open(partial/"frames.rgba",std::ios::binary|std::ios::trunc);
        if(!output)return fail("Could not open the bake frame file.");
        const auto h=bake_detail::header(layout,fingerprint);output.write(h.data(),std::streamsize(h.size()));
        if(!output)return fail("Could not write the bake header.");
        active=true;return true;
    }
    bool append(std::uint64_t frame,const std::vector<unsigned char>& rgba) {
        if(!active)return false;
        if(frame!=written || frame>=layout.frames || rgba.size()!=layout.frameBytes)
            return fail("Bake frames must be complete and written exactly once in order.");
        std::string crc;bake_detail::put(crc,bake_detail::crc32(rgba.data(),rgba.size()),4);
        output.write(crc.data(),4);output.write(reinterpret_cast<const char*>(rgba.data()),std::streamsize(rgba.size()));
        if(!output)return fail("Could not write the bake frame.");
        ++written;return true;
    }
    bool publish() {
        if(!active)return false;
        if(written!=layout.frames)return fail("Incomplete bakes cannot be published.");
        output.flush();output.close();if(!output)return fail("Could not finish the bake frame file.");
        std::error_code ec;
        if(!bake_detail::plain(partial,true) || !bake_detail::plain(partial/"frames.rgba",false) ||
           std::filesystem::file_size(partial/"frames.rgba",ec)!=layout.totalBytes || ec)
            return fail("The bake frame file changed before publication.");
        if(std::filesystem::exists(ready,ec) || ec)return fail("A completed bake already uses this name.");
        std::filesystem::rename(partial,ready,ec);if(ec)return fail("Could not publish the completed bake.");
        active=false;owns=false;return true;
    }
};

class BakeReader {
    std::ifstream input;
    std::filesystem::path source;
    std::filesystem::file_time_type stamp{};
    BakePlan layout{};
    std::string problem;
    bool fail(const char* message){problem=message;close();return false;}
public:
    const std::string& error()const{return problem;}
    void close(){if(input.is_open())input.close();input.clear();layout={};source.clear();}
    bool open(const std::filesystem::path& root,const std::string& id,const BakeSpec& spec,
              const std::string& fingerprint,std::uint64_t budgetBytes=8ull*1024*1024*1024) {
        close();problem.clear();const auto plan=planBake(spec,fingerprint.size(),budgetBytes);
        if(!plan || !bake_detail::safeRoot(root) || !bake_detail::safeId(id))return fail("Invalid bake request.");
        const auto folder=root/(id+".bake"),file=folder/"frames.rgba";
        std::error_code ec;
        if(!bake_detail::plain(folder,true) || !bake_detail::plain(file,false) ||
           std::filesystem::file_size(file,ec)!=plan->totalBytes || ec)return fail("Missing or incomplete bake.");
        stamp=std::filesystem::last_write_time(file,ec);if(ec)return fail("Could not inspect the completed bake.");
        // Avoid serving a buffered copy if a completed cache is altered externally.
        input.rdbuf()->pubsetbuf(nullptr,0);
        input.open(file,std::ios::binary);if(!input)return fail("Could not open the completed bake.");
        // Never trust dimensions, counts, paths or allocations from disk. Compare
        // the entire bounded header against the expected render/dependency identity.
        const auto expected=bake_detail::header(*plan,fingerprint);
        std::string actual(expected.size(),'\0');input.read(actual.data(),std::streamsize(actual.size()));
        if(!input || actual!=expected)return fail("Bake profile, range or source identity no longer matches.");
        source=file;layout=*plan;return true;
    }
    bool read(std::uint64_t frame,std::vector<unsigned char>& rgba) {
        rgba.clear();
        if(!input.is_open() || frame>=layout.frames){problem="Bake frame is outside the available range.";return false;}
        std::error_code ec;
        if(!bake_detail::plain(source,false) || std::filesystem::file_size(source,ec)!=layout.totalBytes || ec ||
           std::filesystem::last_write_time(source,ec)!=stamp || ec)return fail("Completed bake changed while reading.");
        input.clear();input.seekg(std::streamoff(layout.headerBytes+frame*(layout.frameBytes+4)));
        unsigned char crc[4]{};input.read(reinterpret_cast<char*>(crc),4);
        try{rgba.resize(std::size_t(layout.frameBytes));}catch(...){return fail("Could not allocate the bake frame.");}
        input.read(reinterpret_cast<char*>(rgba.data()),std::streamsize(rgba.size()));
        const auto expected=std::uint32_t(crc[0])|(std::uint32_t(crc[1])<<8)|(std::uint32_t(crc[2])<<16)|(std::uint32_t(crc[3])<<24);
        if(!input || bake_detail::crc32(rgba.data(),rgba.size())!=expected) {
            rgba.clear();return fail("Bake frame is incomplete or damaged.");
        }
        problem.clear();return true;
    }
};
} // namespace fml::viz
