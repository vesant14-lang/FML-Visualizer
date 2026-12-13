#pragma once
#include <filesystem>
#include <fstream>
#include <streambuf>
#include <ostream>
#include <regex>
#include <vector>
#include <algorithm>
#include <windows.h>

namespace fml {
// Logs only: generated names and a marker distinguish these from user files.
class SessionLogBuffer : public std::streambuf {
    std::filesystem::path path;
    std::ofstream file;
    size_t written=0;
    static constexpr size_t limit=10u*1024*1024;
    static constexpr const char* marker="FML Visualizer session log v1\n";
    void open() {file.open(path,std::ios::binary|std::ios::trunc);file<<marker;written=std::char_traits<char>::length(marker);}
    void rotate() {
        file.close();std::error_code ec;
        auto slot=[&](int n){auto p=path;p+=L"."+std::to_wstring(n);return p;};
        std::filesystem::remove(slot(4),ec);
        for(int n=3;n>=1;--n)if(std::filesystem::is_regular_file(slot(n),ec))std::filesystem::rename(slot(n),slot(n+1),ec);
        std::filesystem::rename(path,slot(1),ec);open();
    }
protected:
    std::streamsize xsputn(const char* text,std::streamsize count) override {
        const auto original=count;
        while(count>0 && file) {
            if(written>=limit)rotate();
            const auto n=(std::min)(size_t(count),limit-written);
            file.write(text,std::streamsize(n));written+=n;text+=n;count-=std::streamsize(n);
        }
        return original-count;
    }
    int overflow(int ch) override {
        if(ch==traits_type::eof())return traits_type::not_eof(ch);
        const char c=char(ch);return xsputn(&c,1)==1?ch:traits_type::eof();
    }
    int sync() override {file.flush();return file?0:-1;}
public:
    explicit SessionLogBuffer(const std::filesystem::path& folder) {
        std::error_code ec;std::filesystem::create_directories(folder,ec);
        std::vector<std::filesystem::directory_entry> old;
        const std::regex owned(R"(^session-([0-9]+)-[0-9]+\.log(?:\.[1-4])?$)");
        for(const auto& entry:std::filesystem::directory_iterator(folder,ec)) {
            if(entry.is_symlink(ec)||!entry.is_regular_file(ec))continue;
            std::smatch match;const auto name=entry.path().filename().u8string();
            if(!std::regex_match(name,match,owned))continue;
            unsigned long pid=0;
            try{pid=std::stoul(match[1].str());}catch(...){continue;}
            HANDLE process=OpenProcess(SYNCHRONIZE,FALSE,DWORD(pid));
            const bool alive=process && WaitForSingleObject(process,0)==WAIT_TIMEOUT;
            if(process)CloseHandle(process);if(alive)continue;
            std::ifstream input(entry.path());std::string first;std::getline(input,first);
            if(first=="FML Visualizer session log v1")old.push_back(entry);
        }
        std::sort(old.begin(),old.end(),[](const auto& a,const auto& b){std::error_code ec;return a.last_write_time(ec)>b.last_write_time(ec);});
        for(size_t n=4;n<old.size();++n)std::filesystem::remove(old[n].path(),ec);
        path=folder/("session-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64())+".log");open();
    }
};
class SessionLog : private SessionLogBuffer, public std::ostream {
public:
    explicit SessionLog(const std::filesystem::path& folder):SessionLogBuffer(folder),std::ostream(static_cast<SessionLogBuffer*>(this)){}
};
} // namespace fml
